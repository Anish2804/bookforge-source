"""P04: calibration, baseline comparison and open-loop load curves on native hardware."""

from __future__ import annotations

import contextlib
import csv
import fcntl
import hashlib
import json
import math
import os
import random
import re
import shutil
import statistics
import time
from pathlib import Path

from .common import ARTIFACTS, ROOT, BfError, evidence, guard, redact, run, source_identity, write_json

QUANTILES = {"p50": 50_000, "p95": 95_000, "p99": 99_000, "p99.9": 99_900, "p99.99": 99_990}
T975 = [0, 12.706, 4.303, 3.182, 2.776, 2.571, 2.447, 2.365, 2.306, 2.262, 2.228, 2.201, 2.179, 2.160, 2.145, 2.131, 2.120, 2.110, 2.101, 2.093]


def on_mains() -> bool:
    supplies = [p for p in Path("/sys/class/power_supply").glob("*") if (p / "type").read_text().strip() == "Mains"]
    return not supplies or any((p / "online").read_text().strip() == "1" for p in supplies)


@contextlib.contextmanager
def machine(exclusive: bool):
    """Timing takes the machine exclusively; builds and correctness sweeps share it."""
    if exclusive and not on_mains():
        raise BfError("running on battery: the CPU is power-limited, so nothing is timed. Connect mains power and run this again")
    ARTIFACTS.mkdir(parents=True, exist_ok=True)
    with open(ARTIFACTS / ".machine.lock", "w") as f:
        fcntl.flock(f, fcntl.LOCK_EX if exclusive else fcntl.LOCK_SH)
        yield


_core: dict = {}


def quietest_cpu() -> tuple[int, list[dict]]:
    """The physical core that loses least time to other work right now, and what every core lost."""
    firsts = sorted({int(re.split(r"[,-]", p.read_text())[0]) for p in Path("/sys/devices/system/cpu").glob("cpu[0-9]*/topology/thread_siblings_list")})
    scan = json.loads(run([ROOT / "build/forge/bf_corescan", "400", *map(str, firsts)], capture=True).stdout)
    return min(scan, key=lambda c: c["stolen_us"])["cpu"], scan


def bench_cpu() -> int:
    """Quietest physical core for this process's campaign, or BF_BENCH_CPU when set."""
    if "cpu" not in _core:
        if value := os.environ.get("BF_BENCH_CPU"):
            _core.update(cpu=int(value), rule="BF_BENCH_CPU", scan=None)
        else:
            cpu, scan = quietest_cpu()
            _core.update(cpu=cpu, rule="least stolen time in an idle spin scan", scan=scan)
    return _core["cpu"]


def environment() -> dict:
    read = lambda p: Path(p).read_text().strip() if Path(p).exists() else None
    cpu = bench_cpu()
    base = f"/sys/devices/system/cpu/cpu{cpu}"
    temps = {}
    for zone in Path("/sys/class/thermal").glob("thermal_zone*"):
        with contextlib.suppress(OSError, ValueError):
            temps[read(zone / "type")] = int(read(zone / "temp")) / 1000
    info = Path("/proc/cpuinfo").read_text()
    return {"cpu_model": re.search(r"model name\s*:\s*(.+)", info)[1], "microcode": re.search(r"microcode\s*:\s*(.+)", info)[1],
            "pinned_cpu": cpu, "core_selection": dict(_core), "smt_siblings": read(f"{base}/topology/thread_siblings_list"),
            "caches": {f"L{read(c / 'level')}{(read(c / 'type') or '')[:1]}": read(c / "size") for c in sorted(Path(f"{base}/cache").glob("index*"))},
            "governor": read(f"{base}/cpufreq/scaling_governor"), "energy_preference": read(f"{base}/cpufreq/energy_performance_preference"),
            "turbo_disabled": read("/sys/devices/system/cpu/intel_pstate/no_turbo"), "kernel": os.uname().release,
            "on_ac_power": next((read(p) for p in Path("/sys/class/power_supply").glob("A*/online")), None),
            "transparent_hugepage": read("/sys/kernel/mm/transparent_hugepage/enabled"), "temperatures_c": temps,
            "loadavg": os.getloadavg(), "hardware_counters": "BLOCKED (perf_event_paranoid=" + str(read("/proc/sys/kernel/perf_event_paranoid")) + ")"}


def execute(exe: Path, trace: Path, mode: str, *extra: object, hist: Path | None = None) -> dict:
    argv = [exe, "run", trace, "--mode", mode, "--cpu", str(bench_cpu()), *map(str, extra)]
    if hist:
        argv += ["--histogram", hist]
    out = json.loads(run(argv, capture=True, timeout=300).stdout)
    out["ns_per_event"] = [r["ns"] / out["events"] for r in out["reps"]]
    return out


def read_histogram(path: Path) -> dict[int, int]:
    with path.open() as f:
        return {int(r["upper_tick"]): int(r["count"]) for r in csv.DictReader(f)}


def quantile(hist: dict[int, int], per_100k: int) -> int:
    """Independent nearest-rank implementation; must agree with the C++ histogram."""
    rank = max(1, math.ceil(sum(hist.values()) * per_100k / 100_000))
    seen = 0
    for value in sorted(hist):
        seen += hist[value]
        if seen >= rank:
            return value
    raise BfError("empty histogram")


def paired_ratio(a: list[float], b: list[float]) -> dict:
    """Geometric mean of a/b with a 95% t interval over paired blocks."""
    logs = [math.log(x / y) for x, y in zip(a, b, strict=True)]
    n, mean = len(logs), statistics.fmean(logs)
    half = T975[min(n - 1, len(T975) - 1)] * statistics.stdev(logs) / math.sqrt(n) if n > 1 else math.inf
    return {"ratio": round(math.exp(mean), 4), "ci95": [round(math.exp(mean - half), 4), round(math.exp(mean + half), 4)], "n": n}


def calibrate() -> dict:
    from forge.builder import binary, build
    from .data import generate

    started = time.time()
    build([])
    trace, _ = generate("balanced", 73, 10_000)
    with machine(exclusive=True):
        rows = [execute(binary("B2"), trace, "latency") for _ in range(5)]
    scale = [r["ns_per_tick"] for r in rows]
    drift = (max(scale) - min(scale)) / statistics.fmean(scale) * 1e6
    ok = drift < 200 and all(r["calibration_spread_ppm"] < 200 for r in rows)
    report = {"usable": ok, "processes": len(rows), "ns_per_tick": scale, "between_process_drift_ppm": round(drift, 3),
              "within_process_spread_ppm": [r["calibration_spread_ppm"] for r in rows],
              "empty_bracket_ns": {q: [round(r["empty_bracket_ticks"][q] * r["ns_per_tick"], 1) for r in rows] for q in ("p50", "p99", "max")},
              "environment": environment()}
    evidence("P04", "calibration", report, started)
    if not ok:
        raise BfError(f"timer calibration is unstable: {drift:.0f} ppm between processes")
    print(f"calibrate: {statistics.fmean(scale):.6f} ns/tick, drift {drift:.2f} ppm, empty bracket p50 {report['empty_bracket_ns']['p50'][0]} ns")
    return report


class Campaign:
    """One immutable run directory holding everything needed to audit or repeat its claims."""

    def __init__(self, phase: str, name: str, protocol: dict):
        guard(need_disk=1 << 30)
        stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
        self.phase, self.started = phase, time.time()
        self.id = f"{name}-{stamp}"
        self.dir = ARTIFACTS / name / stamp
        self.dir.mkdir(parents=True)
        self.commands: list[str] = []
        write_json(self.dir / "protocol.json", protocol)
        self.before = environment()

    def execute(self, name: str, exe: Path, trace: Path, mode: str, *extra: object, hist: str | None = None) -> dict:
        self.commands.append(redact(" ".join(map(str, [exe, "run", trace, "--mode", mode, "--cpu", bench_cpu(), *extra]))))
        out = execute(exe, trace, mode, *extra, hist=self.dir / hist if hist else None)
        return {"subject": name, **out}

    def finish(self, inputs: dict, outcomes: list[dict], histograms: dict[str, dict[int, int]], correctness: dict, summary: dict, markdown: str) -> Path:
        from forge.builder import load_manifests

        d = self.dir
        write_json(d / "manifest.json", {"schema": "bf.run.v1", "campaign": self.id, "source": source_identity(), "builds": load_manifests(),
                                         "started_unix": int(self.started), "elapsed_s": round(time.time() - self.started, 1), "summary": summary})
        write_json(d / "environment.redacted.json", {"before": self.before, "after": environment()})
        write_json(d / "inputs.json", inputs)
        write_json(d / "correctness.json", correctness)
        write_json(d / "counters.json", self.counters or {"hardware": None, "reason": self.before["hardware_counters"],
                                         "software": "allocations, page faults and context switches per trial are in outcomes.csv"})
        (d / "commands.txt").write_text("\n".join(self.commands) + "\n")
        with (d / "outcomes.csv").open("w", newline="") as f:
            w = csv.DictWriter(f, fieldnames=list(outcomes[0]), lineterminator="\n")
            w.writeheader()
            w.writerows(outcomes)
        with (d / "histogram.csv").open("w", newline="") as f:
            w = csv.writer(f, lineterminator="\n")
            w.writerow(["subject", "upper_tick", "count"])
            w.writerows((s, k, v) for s, h in histograms.items() for k, v in sorted(h.items()))
        (d / "summary.md").write_text(redact(markdown))
        (d / "reproduce.sh").write_text("#!/bin/sh\n# Repeats this campaign as a new run; timings vary with hardware and conditions.\nset -eu\n"
                                        f"git checkout {source_identity()['commit']}\nexec tools/bf {' '.join(self.cli)}\n")
        for partial in d.glob("*.part.csv"):
            partial.unlink()
        files = sorted(p for p in d.iterdir() if p.name != "checksums.sha256")
        (d / "checksums.sha256").write_text("".join(f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n" for p in files))
        public = ROOT / "evidence" / self.phase / d.parent.name
        if public.exists():
            shutil.rmtree(public)  # the committed copy is always the latest run; every run stays in artifacts/
        shutil.copytree(d, public)
        return public

    cli: tuple[str, ...] = ()
    counters: dict | None = None


def outcome_row(block: int, position: int, r: dict) -> dict:
    rep = r["reps"][0]
    q = {k: round(v * r["ns_per_tick"], 1) for k, v in r.get("quantiles_ticks", {}).items()}
    return {"block": block, "position": position, "subject": r["subject"], "mode": r["mode"], "events": r["events"],
            "ns_per_event": round(r["ns_per_event"][0], 3), **{f"{k}_ns": q.get(k) for k in [*QUANTILES, "max"]},
            "allocations": rep["allocations"], "page_faults": rep["page_faults"], "context_switches": rep["context_switches"],
            "book_bytes": r["book_bytes"], "huge_backed_bytes": r["huge_backed_bytes"], "recentres": r["recentres"]}


def compare(c: Campaign, subjects: dict[str, tuple[Path, list[str]]], trace: Path, blocks: int, order_seed: int, reference: str) -> dict:
    """Randomized paired blocks. Returns rows, pooled histograms and per-subject statistics."""
    rng, rows, pooled, scale, brackets = random.Random(order_seed), [], {}, {}, []
    for block in range(blocks):
        order = list(subjects)
        rng.shuffle(order)
        for position, name in enumerate(order):
            exe, extra = subjects[name]
            for mode in ("throughput", "latency"):
                part = f"{name}-{block}.part.csv" if mode == "latency" else None
                r = c.execute(name, exe, trace, mode, *extra, hist=part)
                rows.append(outcome_row(block, position, r))
                brackets.append(r["empty_bracket_ticks"]["p50"] * r["ns_per_tick"])
                if part:
                    hist = read_histogram(c.dir / part)
                    for label, q in QUANTILES.items():
                        if quantile(hist, q) != r["quantiles_ticks"][label]:
                            raise BfError(f"{name} {label}: independent quantile disagrees with the kernel")
                    pool = pooled.setdefault(name, {})
                    for k, v in hist.items():
                        pool[k] = pool.get(k, 0) + v
                    scale.setdefault(name, []).append(r["ns_per_tick"])
    series = lambda name, mode, field: [r[field] for r in rows if r["subject"] == name and r["mode"] == mode]
    stats = {}
    for name in subjects:
        tick = statistics.fmean(scale[name])
        n = sum(pooled[name].values())
        speed = series(name, "throughput", "ns_per_event")
        stats[name] = {
            "throughput_ns_per_event": {"median": round(statistics.median(speed), 2), "min": min(speed), "max": max(speed)},
            "throughput_m_per_s": round(1000 / statistics.median(speed), 2),
            "latency_ns": {k: round(quantile(pooled[name], q) * tick, 1) for k, q in QUANTILES.items()} | {"max": round(max(pooled[name]) * tick, 1)},
            "latency_samples": n, "samples_beyond_p99.99": n - math.ceil(n * 0.9999),
            "book_bytes": series(name, "throughput", "book_bytes")[0], "allocations": max(series(name, "throughput", "allocations")),
            "vs_" + reference: {"throughput_time": paired_ratio(speed, series(reference, "throughput", "ns_per_event")),
                                "p99": paired_ratio(series(name, "latency", "p99_ns"), series(reference, "latency", "p99_ns"))}}
    return {"rows": rows, "histograms": pooled, "stats": stats, "timer_bracket_ns": round(statistics.median(brackets), 1)}


def table(stats: dict, reference: str) -> str:
    lines = ["| Subject | M events/s | ns/event | p50 | p95 | p99 | p99.9 | p99.99 | max | Book MiB | Time vs " + reference + " (95% CI) |", "|---|" + "---:|" * 10]
    for name, s in stats.items():
        q, r = s["latency_ns"], s["vs_" + reference]["throughput_time"]
        lines.append(f"| {name} | {s['throughput_m_per_s']} | {s['throughput_ns_per_event']['median']} | " + " | ".join(f"{q[k]:.0f}" for k in [*QUANTILES, "max"])
                     + f" | {s['book_bytes'] / 2**20:.1f} | {r['ratio']:.2f} ({r['ci95'][0]:.2f}–{r['ci95'][1]:.2f}) |")
    return "\n".join(lines)


def load_curve(c: Campaign, name: str, exe: Path, trace: Path, points: list[int], repeats: int) -> tuple[list[dict], dict]:
    """Open loop: arrivals never wait for completions, so queueing delay is included. Quantiles pool
    all repeats; stolen time is the share of the run in which the pinned thread was not executing."""
    saturated = [c.execute(name, exe, trace, "openloop", "--rate", 1_000_000_000)["ns_per_event"][0] for _ in range(repeats)]
    capacity = 1e9 / statistics.median(saturated)
    curve = []
    for percent in points:
        rate = int(capacity * percent / 100)
        r = c.execute(name, exe, trace, "openloop", "--rate", rate, "--reps", repeats)
        spent = sum(x["ns"] for x in r["reps"])
        offered = r["events"] * repeats
        if r["samples"] != offered:
            raise BfError("open-loop reconciliation failed: offered != processed")
        curve.append({"load_percent": percent, "offered_per_s": rate, "completed_per_s": int(offered / spent * 1e9), "offered": offered,
                      "processed": r["samples"], "backlog_stable": spent / offered <= 1e9 / rate * 1.01,
                      "stolen_percent": round(100 * sum(x["stalled_ns"] for x in r["reps"]) / spent, 3),
                      "longest_stall_us": round(max(x["longest_stall_ns"] for x in r["reps"]) / 1000, 1),
                      "latency_from_intended_arrival_ns": {k: round(v * r["ns_per_tick"]) for k, v in r["quantiles_ticks"].items()}})
    stable = [p["load_percent"] for p in curve if p["backlog_stable"]]
    return curve, {"instrumented_capacity_per_s": int(capacity), "highest_stable_load_percent": max(stable, default=0)}


def baseline(workload: str) -> dict:
    from forge.builder import BASELINES, binary, build
    from .data import generate

    if workload != "W2":
        raise BfError("the frozen baseline protocol covers W2; use a new protocol file for others", 2)
    protocol = json.loads((ROOT / "configs/protocols/baseline-v2.json").read_text())
    build([])
    trace, meta = generate(protocol["workload"], protocol["seed"], protocol["events"])
    for b in BASELINES:
        run([binary(b), "verify", trace, "--checkpoint", "100000"], capture=True)
    c = Campaign("P04", "baseline-w2", protocol)
    c.cli = ("bench", "baseline", "--workload", "W2")
    with machine(exclusive=True):
        result = compare(c, {b: (binary(b), []) for b in BASELINES}, trace, protocol["blocks"], protocol["order_seed"], "B2")
        curve, load = load_curve(c, "B2", binary("B2"), trace, protocol["load_points_percent"], protocol["load_repeats"])
    stats = result["stats"]
    text = "\n".join([f"# {c.id}", "", f"Synthetic workload `{protocol['workload']}`, seed {protocol['seed']}, {protocol['events']:,} timed events after a "
                      f"{meta['prefill']:,}-order opening state, {protocol['blocks']} randomized paired blocks. {c.before['cpu_model']}, "
                      f"pinned to CPU {c.before['pinned_cpu']} (quietest core in an idle scan), governor {c.before['governor']}. Latency is nanoseconds per L3 mutation on decoded input, including the "
                      f"{result['timer_bracket_ns']} ns median empty timer bracket. Parsing, publication and networking are excluded.", "", table(stats, "B2"), "",
                      "## Open-loop load, B2", "", f"Capacity with per-event timing enabled: {load['instrumented_capacity_per_s'] / 1e6:.1f} M/s. "
                      f"Latency runs from intended arrival, {protocol['load_repeats']} repeats pooled. Stolen time is when interrupts or preemption kept "
                      "the pinned thread off its core; it is included in every latency.", "", "| Load | Stable | p50 | p99 | p99.9 | max | Stolen | Longest stall |", "|---:|---|---:|---:|---:|---:|---:|---:|",
                      *(f"| {p['load_percent']}% | {'yes' if p['backlog_stable'] else 'no'} | " + " | ".join(
                          f"{p['latency_from_intended_arrival_ns'][k]:,}" for k in ("p50", "p99", "p99.9", "max")) + f" | {p['stolen_percent']}% | {p['longest_stall_us']} µs |" for p in curve), ""])
    public = c.finish({"dataset": meta, "class": "synthetic"}, result["rows"], result["histograms"],
                      {"final_state_checked_in_every_trial": True, "trials": len(result["rows"]), "differential": "all baselines MATCH on this trace"},
                      {"stats": stats, "timer_bracket_ns": result["timer_bracket_ns"], "load": load, "load_curve": curve}, text)
    evidence("P04", "baseline", {"campaign": c.id, "report": str(public / "summary.md"), "stats": stats, "load": load}, c.started)
    print(text)
    return stats
