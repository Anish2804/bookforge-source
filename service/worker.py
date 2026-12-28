"""Runs one job in its own process and leaves a verified manifest behind.

    python -m service.worker JOB_DIRECTORY

job.json was written by the supervisor from a validated request. Progress goes to stdout as JSON
lines. Results count only once manifest.json exists, and it is written last.
"""

from __future__ import annotations

import ctypes
import json
import os
import random
import signal
import sys
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parents[1] / "tools"), str(Path(__file__).resolve().parents[1])]

from bflib.bench import bench_cpu, machine  # noqa: E402
from bflib.common import BUILD, ROOT, BfError, guard, run, source_identity  # noqa: E402
from bflib.data import generate  # noqa: E402

from service.catalog import BASELINES, ENGINE_LAYOUT, MANIFEST, dataset_specs, file_digest  # noqa: E402
from service.store import new_id, now  # noqa: E402

EVENT_ROWS = 1000  # per Parquet row group, so a page of events reads one or two groups
PR_SET_PDEATHSIG = 1


def progress(done: int, total: int, note: str) -> None:
    print(json.dumps({"done": done, "total": total, "note": note}), flush=True)


def metric(stage: str, name: str, unit: str, value: float | None, source_class: str, **more: object) -> dict:
    return {"stage": stage, "name": name, "unit": unit, "value": value, "source_class": source_class, **more}


def screen(job: dict, directory: Path) -> list[dict]:
    """Randomized repetitions of every candidate on one dataset. Each repetition is a process of its own."""
    from forge import registry
    from forge.builder import binary, load_manifests

    q, spec = job["request"], dataset_specs()[job["request"]["dataset_id"]]
    trace, _ = generate(spec["workload"], spec["seed"], spec["events"])
    layouts = {x.id: x for x in registry.enumerate_all()}
    manifests, subjects = load_manifests(), {}
    for id_ in q["candidate_ids"]:
        code, config = (id_, "ordinary:none") if id_ in BASELINES else (layouts[id_].code_key, f"{layouts[id_].policy['pages']}:{layouts[id_].policy['prefetch']}")
        if not binary(code).is_file() or manifests.get(code, {}).get("binary_sha256") != file_digest(binary(code)):
            raise BfError(f"{id_}: its binary is missing or stale; run `tools/bf forge verify`")
        subjects[id_] = (binary(code), config)
    scale = json.loads((ROOT / "evidence/P04/calibration.json").read_text())["ns_per_tick"][0]
    rng, runs, total = random.Random(q["seed"]), [], q["repetitions"] * len(subjects)
    with machine(exclusive=True):
        cpu = bench_cpu()
        for repetition in range(q["repetitions"]):
            order = sorted(subjects)
            rng.shuffle(order)
            for position, id_ in enumerate(order):
                exe, config = subjects[id_]
                started = now()
                out = json.loads(run([exe, "screen", trace, "--configs", config, "--reps", "1", "--cpu", cpu, "--ns-per-tick", repr(scale)], capture=True, timeout=120).stdout)
                v, events = out["variants"][0], out["events"]
                metrics = [metric("mutation", "time_per_event", "ns", v["ns_per_event"][0], "measured", sample_count=events, uncertainty="one pass; compare repetitions"),
                           metric("memory", "book_bytes", "bytes", v["book_bytes"], "counted"), metric("mutation", "allocations", "count", v["allocations"], "counted"),
                           metric("mutation", "cycles_per_event", "cycles", None, "measured", missing_reason="hardware counters are blocked on this machine")]
                if q["trace"] == "sampled":
                    metrics += [metric("mutation", p, "ns", v[p], "measured", sample_count=events, quantile_method="nearest rank", uncertainty="includes the timer bracket")
                                for p in ("p50", "p95", "p99", "p99.9")]
                runs.append({"id": new_id("run"), "candidate_id": id_, "dataset_id": q["dataset_id"], "seed": q["seed"], "repetition": repetition, "started_at": started,
                             "finished_at": now(), "instrumentation": "throughput pass, then per-event timing pass", "parameters": {"config": config, "cpu": cpu, "position_in_block": position},
                             "metrics": metrics, "incidents": [], "artifacts": []})
                progress(len(runs), total, f"{id_}, repetition {repetition + 1}")
    return runs


def recovery(job: dict, directory: Path) -> list[dict]:
    """One fault scenario in virtual time, judged independently and recorded for time travel."""
    import pyarrow as pa
    import pyarrow.parquet as pq

    from bflib.recovery import arguments, traces
    from reference.recovery import judge

    q, started = job["request"], now()
    seed = dataset_specs()[q["dataset_id"]]["seed"]
    options, faults = arguments(q["scenario"], seed)
    journal, log_path = directory / "journal", directory / "lab.jsonl"
    with machine(exclusive=False):
        progress(0, 3, "running the engine")
        result = json.loads(run([BUILD / "release/bf_recoverylab", *traces(seed), *options, "--log", log_path, "--journal", journal], capture=True, timeout=120).stdout)
        progress(1, 3, "judging every decision against the published stream")
        with open(log_path) as log:
            verdict = judge(log)
        if verdict["unsafe_count"] or not all(p["state_matches_truth"] for p in result["partitions"]):
            raise BfError("the engine disagreed with the published truth; the run is kept for inspection and not catalogued")
        checkpoints = json.loads(run([BUILD / "release/bf_timetravel", "checkpoint", journal, "--every", "2000"], capture=True, timeout=120).stdout)
    progress(2, 3, "writing events")
    kinds = {"e": "decision", "d": "datagram", "g": "gateway", "q": "request", "r": "retransmit"}
    ordinal, writer, rows = 0, None, []
    schema = pa.schema([("ordinal", pa.int64()), ("at_ns", pa.int64()), ("kind", pa.string()), ("partition", pa.int8()), ("payload", pa.string())])
    with open(log_path) as log, pq.ParquetWriter(directory / "events.parquet", schema, compression="zstd") as writer:
        for line in log:
            x = json.loads(line)
            if (kind := kinds.get(x.pop("k"))) is None:
                continue  # generator truth: never shown as something the engine observed
            rows.append({"ordinal": ordinal, "at_ns": x.pop("t"), "kind": kind, "partition": x.pop("p", None), "payload": json.dumps(x)})
            ordinal += 1
            if len(rows) == EVENT_ROWS:
                writer.write_table(pa.Table.from_pylist(rows, schema=schema), row_group_size=EVENT_ROWS)
                rows = []
        if rows:
            writer.write_table(pa.Table.from_pylist(rows, schema=schema), row_group_size=EVENT_ROWS)
    log_path.unlink()
    incidents, metrics = [], []
    for i, p in enumerate(result["partitions"]):
        for t in p["transitions"]:
            incidents.append({"id": new_id("inc"), "event_ordinal": t["generation"], "at_ns": t["at_ns"], "session": p["session"], "partition": i, "seq": t["next"], "state_before": t["from"],
                              "state_after": t["to"], "reason": t["cause"], "fixture_ref": f"{q['scenario']}/s{seed}"})
        for name in ("applied", "peak_behind", "conflicts", "obsolete_replies", "retransmits_requested", "snapshots_requested", "snapshots_applied"):
            metrics.append(metric(f"partition-{i}", name, "count", p[name], "simulated"))
    metrics += [metric("strategies", "unsafe_decisions", "count", verdict["unsafe_count"], "simulated", sample_count=verdict["evaluations"]),
                metric("journal", "inputs", "count", checkpoints["inputs"], "counted")]
    parameters = {"scenario": q["scenario"], "faults": faults, "inputs": checkpoints["inputs"], "events": ordinal, "end_ns": max(t["at_ns"] for p in result["partitions"] for t in p["transitions"])}
    artifacts = [{"id": new_id("art"), "file": "events.parquet", "type": "events", "media_type": "application/vnd.apache.parquet", "schema": "bf.events.v1"}]
    artifacts += [{"id": new_id("art"), "file": f"journal/{f.name}", "type": "journal", "media_type": "application/octet-stream", "schema": "bf.journal.v1"} for f in sorted(journal.iterdir())]
    progress(3, 3, "done")
    return [{"id": new_id("run"), "candidate_id": ENGINE_LAYOUT, "dataset_id": q["dataset_id"], "seed": seed, "repetition": 0, "started_at": started, "finished_at": now(),
             "instrumentation": "virtual time; no native timing", "parameters": parameters, "metrics": metrics, "incidents": incidents, "artifacts": artifacts}]


def execute(directory: Path) -> None:
    job = json.loads((directory / "job.json").read_text())
    guard(need_disk=100 << 20)
    started = now()
    runs = {"screen": screen, "recovery": recovery}[job["job"]["request"]["mode"]](job["job"], directory)
    names = sorted({a["file"] for r in runs for a in r["artifacts"]})
    files = {}
    for name in names:
        with open(directory / name, "rb") as f:
            os.fsync(f.fileno())
        files[name] = {"bytes": (directory / name).stat().st_size, "sha256": file_digest(directory / name)}
    manifest = {"schema": MANIFEST, **job, "source": source_identity(), "started_at": started, "finished_at": now(), "runs": runs, "files": files}
    partial = directory / "manifest.partial"
    with open(partial, "w") as f:
        json.dump(manifest, f)
        f.flush()
        os.fsync(f.fileno())
    partial.replace(directory / "manifest.json")


def main() -> int:
    # Children share this process group, so one signal ends all of them. The kernel sends it if the
    # supervisor dies without saying so.
    def stop(*_: object) -> None:
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
        os.killpg(0, signal.SIGTERM)
        os._exit(143)

    signal.signal(signal.SIGTERM, stop)
    ctypes.CDLL(None, use_errno=True).prctl(PR_SET_PDEATHSIG, signal.SIGTERM)
    if os.getppid() != int(os.environ["BF_SUPERVISOR"]):
        return 143
    directory = Path(sys.argv[1])
    try:
        execute(directory)
    except BfError as e:
        print(str(e), file=sys.stderr)
        return 10 if "battery" in str(e) else 11 if e.code == 4 else 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
