"""P11: the integrated engine under a frozen protocol, and its concurrency tests."""

from __future__ import annotations

import hashlib
import json
import random
import shutil
import statistics
import tempfile
import time
from pathlib import Path

from .bench import QUANTILES, Campaign, machine, on_mains, paired_ratio, quantile, read_histogram
from .common import ARTIFACTS, BUILD, ROOT, BfError, evidence, redact, run, write_json
from .testing import build, ctest

TOOL = BUILD / "release/bf_enginebench"


def concurrency() -> None:
    """The threaded and ISA tests, natively and under ThreadSanitizer."""
    started = time.time()
    native = ctest("release", "^unit_(concurrency|background_journal)$")
    build("tsan")
    # This kernel's address randomization exceeds what GCC 13's runtime can map, so it is off for this process only.
    watched = {}
    for name in ("unit_concurrency", "unit_background_journal"):
        done = run(["setarch", "-R", BUILD / "tsan/tests" / name], capture=True, check=False, timeout=300)
        if done.returncode != 0 or "ThreadSanitizer" in done.stderr:
            raise BfError(f"ThreadSanitizer, {name}:\n{done.stderr[:4000]}")
        watched[name] = json.loads(done.stdout.split("BFTEST ", 1)[1])
    evidence("P11", "concurrency", {"native": native, "thread_sanitizer": watched}, started)
    print(f"tsan {' and '.join(watched)}: no reports")


def physical_cpus() -> list[int]:
    siblings = {p.read_text().strip() for p in Path("/sys/devices/system/cpu").glob("cpu[0-9]*/topology/thread_siblings_list")}
    return sorted(int(s.replace("-", ",").split(",")[0]) for s in siblings)


def verdict(ratio: dict, limit_percent: float) -> str:
    low, high = ratio["ci95"]
    limit = 1 + limit_percent / 100
    return "MET" if high <= limit else "MISSED" if low > limit else "INCONCLUSIVE"


class Matrix:
    def __init__(self, protocol: dict, trace: Path, cells: Path, cpus: list[int]):
        self.protocol, self.trace, self.cells, self.cpus = protocol, trace, cells, cpus
        self.rows: list[dict] = []
        self.resumed: list[str] = []

    def once(self, group: str, subject: str, block: int, *argv: object) -> dict:
        command = [TOOL, self.trace, *argv, "--cpus", ",".join(map(str, self.cpus[:4]))] if "--cpus" not in argv else [TOOL, self.trace, *argv]
        r = json.loads(run(command, capture=True, timeout=120).stdout)
        return r | {"group": group, "subject": subject, "block": block, "command": redact(" ".join(map(str, command)))}

    def group(self, name: str, measure) -> list[dict]:
        """One indivisible set of comparable runs, reused whole when an interrupted campaign resumes."""
        path = self.cells / f"{name}.json"
        if path.is_file():
            self.resumed.append(name)
            rows = json.loads(path.read_text())
        else:
            started = time.time()
            rows = measure()
            if not on_mains():
                raise BfError(f"{name}: mains power was lost during the group, so it is discarded")
            write_json(path, rows)
            print(f"{name}: {len(rows)} runs in {time.time() - started:.0f} s", flush=True)
        self.rows += rows
        return rows

    def paired(self, name: str, subjects: dict[str, list], blocks: int) -> dict[str, list[dict]]:
        def measure() -> list[dict]:
            rng, rows = random.Random(f"{self.protocol['order_seed']}/{name}"), []
            for block in range(blocks):
                order = list(subjects)
                rng.shuffle(order)
                rows += [self.once(name, s, block, *subjects[s]) for s in order]
            return rows

        rows = self.group(name, measure)
        return {s: sorted((r for r in rows if r["subject"] == s), key=lambda r: r["block"]) for s in subjects}


def _speed(r: dict) -> float:
    return r["messages"] * len(r["reps"]) / sum(x["ns"] for x in r["reps"]) * 1e9


def _ns(r: dict, label: str, field: str = "latency") -> float:
    return r[field]["ticks"][label] * r["ns_per_tick"]


def _median(rows: list[dict], label: str) -> int:
    return round(statistics.median(_ns(r, label) for r in rows))


def bench_matrix(profile: str, resume: bool) -> dict:
    from .data import generate
    from .phases import source_digest

    if profile != "native":
        raise BfError("only the native profile exists", 2)
    path = ROOT / "configs/protocols/matrix-v2.json"
    p = json.loads(path.read_text())
    build("release")
    build("forge")
    trace, meta = generate(p["workload"], p["seed"], p["events"])
    isa_traces = {w: generate(w, p["seed"], p["events"])[0] for w in p["isa"]["workloads"]}
    for t in isa_traces.values():
        for s in p["isa"]["subjects"]:
            run([BUILD / "forge" / s, "verify", t, "--checkpoint", "100000"], capture=True)
    cells = ARTIFACTS / "engine-matrix-cells" / hashlib.sha256((source_digest() + path.read_text()).encode()).hexdigest()[:16]
    if not resume and cells.exists():
        shutil.rmtree(cells)
    cells.mkdir(parents=True, exist_ok=True)

    with machine(exclusive=True):
        c = Campaign("P11", "engine-matrix", p)
        c.cli = ("bench", "matrix", "--profile", "native")
        first = c.before["pinned_cpu"]
        cpus = [first, *(x for x in physical_cpus() if x != first)]
        m = Matrix(p, trace, cells, cpus)
        summary = _measure(m, p, isa_traces)
    c.commands = [r["command"] for r in m.rows]
    keys = ("group", "subject", "block")
    rows = [{"group": r["group"], "subject": r["subject"], "block": r["block"], "result": json.dumps({k: v for k, v in r.items() if k not in (*keys, "command")})} for r in m.rows]
    pooled = {k: {int(t): n for t, n in v.items()} for k, v in summary.pop("histograms").items()}
    summary["resumed_groups"] = m.resumed
    public = c.finish({"dataset": meta, "class": "synthetic"}, rows, pooled,
                      {"final_state_checked_in_every_run": True, "runs": len(rows), "scalar_equivalence": "both scan kernels MATCH the reference on every ISA workload"},
                      summary, _report(c, p, summary))
    evidence("P11", "matrix", {"campaign": c.id, "report": str(public / "summary.md"), **summary}, c.started)
    print((public / "summary.md").read_text())
    return summary


def _measure(m: Matrix, p: dict, isa_traces: dict[str, Path]) -> dict:
    out: dict = {}
    closed = m.paired("capacity", {f"{b}-{n}": ["load", "--book", b, "--batch", n] for b in ("engine", "hand") for n in p["batches"]}, p["blocks"])
    capacity = statistics.median(map(_speed, closed["engine-1"]))
    out["capacity"] = {"messages_per_s": round(capacity), "subjects": {s: {
        "messages_per_s": round(statistics.median(map(_speed, r))), "allocations": max(x["allocations"] for y in r for x in y["reps"])} for s, r in closed.items()},
        "engine_vs_hand_time": {n: paired_ratio([1 / _speed(r) for r in closed[f"engine-{n}"]], [1 / _speed(r) for r in closed[f"hand-{n}"]]) for n in p["batches"]}}

    half = int(capacity * p["half_load_percent"] / 100)
    hist = Path(tempfile.mkdtemp(dir=ARTIFACTS))
    try:
        view = m.paired("half-load", {"off": ["load", "--rate", half], "hand": ["load", "--rate", half, "--book", "hand"], "ring": ["load", "--rate", half, "--path", "ring"],
                                      **{f"batch-{n}": ["load", "--rate", half, "--batch", n] for n in p["batches"] if n != 1}}, p["blocks"])
        labels = [*QUANTILES, "max"]
        out["view"] = {"rate": half, "median_of_blocks_ns": {s: {q: _median(r, q) for q in labels} for s, r in view.items()},
                       "queue_wait_ns": {q: round(statistics.median(_ns(r, q, "queue_wait") for r in view["ring"])) for q in labels},
                       "target": "MET" if all(_median(view["off"], q) <= t for q, t in p["view_target_ns"].items()) else "MISSED"}
        out["observer"], out["observer_attribution"] = {}, {}
        for condition, rate in (("half load", half), ("closed loop", 0)):
            runs = m.paired(f"observer-{condition.replace(' ', '-')}", {o: ["load", "--rate", rate, "--observer", o] for o in ("off", *p["observer"]["subjects"])}, p["observer"]["blocks"])
            against = lambda s, base: {q: (r := paired_ratio([_ns(x, q) for x in runs[s]], [_ns(x, q) for x in runs[base]])) | {"verdict": verdict(r, limit)}
                                       for q, limit in p["observer"]["limits_percent"].items()}
            out["observer"][condition] = {s: against(s, "off")
                                          | {k: sum(x[k] for y in runs[s] for x in y["reps"]) for k in ("samples_dropped", "samples_offered")} for s in p["observer"]["subjects"]}
            out["observer_attribution"][condition] = {f"{s} vs {base}": against(s, base) for base, names in p["observer"]["attribution"].items() for s in names}

        curve = m.group("load-curve", lambda: [m.once("load-curve", f"{n}%", 0, "load", "--rate", int(capacity * n / 100), "--reps", p["load_repeats"]) for n in p["load_points_percent"]])
        points = []
        for n, r in zip(p["load_points_percent"], curve, strict=True):
            scheduled = r["messages"] / r["rate"] * 1e9
            points.append({"load_percent": n, "rate": r["rate"], "stable": all(x["ns"] <= scheduled * 1.01 for x in r["reps"]), "ns": {q: round(_ns(r, q)) for q in labels}})
        out["load_curve"] = points

        sc = p["scaling"]
        scale = m.paired("scaling", {str(n): ["scale", "--batch", sc["batch"], "--cpus", ",".join(map(str, m.cpus[:n]))] for n in sc["workers"]}, p["blocks"])
        rate = {n: [r["reps"][0]["messages_per_s"] for r in rows] for n, rows in scale.items()}
        out["scaling"] = {n: {"messages_per_s": round(statistics.median(rate[n])), "speedup": (s := paired_ratio(rate[n], rate["1"])), "efficiency": round(s["ratio"] / int(n), 3),
                              "worker_skew": round(statistics.median(max(r["reps"][0]["worker_ns"]) / min(r["reps"][0]["worker_ns"]) for r in scale[n]), 3),
                              **({"target": sc["targets"][n], "verdict": "MET" if s["ci95"][0] >= sc["targets"][n] else "MISSED"} if n in sc["targets"] else {})} for n in rate}

        out["udp"] = _udp(m, p["udp"], hist)
        out["journal"] = _journal(m, p["journal"])
        size = {b: m.group(f"memory-{b}", lambda b=b: [m.once("memory", b, 0, "memory", "--book", b)])[0] for b in ("engine", "hand")}
        out["memory"] = {b: {k: r[k] for k in ("live_orders", "max_orders", "id_span", "price_span", "book_bytes", "bytes_per_order_of_capacity", "bytes_per_live_order", "partition_books")}
                         | {"verdict": "MET" if r["bytes_per_live_order"] <= p["memory"]["target_bytes_per_live_order"] else "MISSED"} for b, r in size.items()}
        idle = m.group("idle", lambda: [m.once("idle", "engine", b, "idle") for b in range(3)])
        percent = [100 * r["cpu_ns"] / r["wall_ns"] for r in idle]
        out["idle"] = {"cpu_percent": [round(x, 3) for x in percent], "verdict": "MET" if max(percent) < p["idle"]["target_cpu_percent"] else "MISSED"}
        out["isa"] = _isa(m, p, isa_traces)
        out["histograms"] = {"udp": out["udp"].pop("histogram")}
    finally:
        shutil.rmtree(hist)
    return out


def _udp(m: Matrix, p: dict, scratch: Path) -> dict:
    kept = lambda r: r["ns"] <= r["offered"] / r["rate"] * 1e9 * 1.01

    def ramp() -> list[dict]:
        rows = []
        for rate in p["ramp_per_s"]:
            rows.append(m.once("udp-ramp", str(rate), 0, "udp", "--rate", rate))
            if rows[-1]["lost"] or not kept(rows[-1]):
                break
        return rows

    steps = m.group("udp-ramp", ramp)
    clean = [r["rate"] for r in steps if r["lost"] == 0 and kept(r)]
    if not clean:
        raise BfError("udp: the lowest ramp rate is not sustainable")

    def half() -> list[dict]:
        part = scratch / "udp.csv"
        r = m.once("udp-half", "engine", 0, "udp", "--rate", max(clean) // 2, "--reps", p["repeats"], "--histogram", part)
        counts = read_histogram(part)
        for label, q in QUANTILES.items():
            if quantile(counts, q) != r["latency"]["ticks"][label]:
                raise BfError(f"udp {label}: independent quantile disagrees with the engine benchmark")
        return [r | {"histogram": {str(k): v for k, v in counts.items()}}]

    r = m.group("udp-half", half)[0]
    histogram = r.pop("histogram")
    if any(x["lost"] != x["kernel_drops"] for x in [*steps, r]):
        raise BfError("udp: a loss is not explained by the kernel's drop counter")
    return {"ramp": [{k: x[k] for k in ("rate", "offered", "lost", "kernel_drops")} | {"on_schedule": kept(x)} for x in steps], "sustainable_per_s": max(clean), "rate": r["rate"], "offered": r["offered"], "lost": r["lost"],
            "ns": {q: round(_ns(r, q)) for q in [*QUANTILES, "max"]}, "sender_lateness_ns": {q: round(_ns(r, q, "sender_lateness")) for q in [*QUANTILES, "max"]},
            "verdict": "MET" if _ns(r, "p99") <= p["target_p99_ns"] and r["lost"] == 0 else "MISSED", "histogram": histogram}


def _journal(m: Matrix, p: dict) -> dict:
    def measure() -> list[dict]:
        rows = []
        for block in range(p["repeats"]):
            with tempfile.TemporaryDirectory(dir=ARTIFACTS) as d:
                rows.append(m.once("journal", "engine", block, "journal", "--dir", Path(d) / "journal"))
        return rows

    rows = m.group("journal", measure)
    drained = [r["input_bytes"] / r["ns"] * 1e9 for r in rows]
    configured = p["configured_messages_per_s"] * rows[0]["input_bytes"] / rows[0]["messages"]
    ratio = min(drained) / configured
    return {"input_mb_per_s": [round(x / 1e6, 1) for x in drained], "configured_mb_per_s": round(configured / 1e6, 1), "worst_ratio": round(ratio, 2),
            "journal_bytes_per_message": round(rows[0]["journal_bytes"] / rows[0]["messages"], 1), "commit_max_ms": round(max(_ns(r, "max", "commit") for r in rows) / 1e6, 2),
            "messages_at_risk": rows[0]["commit_every"], "verdict": "MET" if ratio >= p["target_ratio"] else "MISSED"}


def _isa(m: Matrix, p: dict, traces: dict[str, Path]) -> dict:
    out = {}
    for workload, trace in traces.items():
        def measure(trace: Path = trace, workload: str = workload) -> list[dict]:
            rng, rows = random.Random(f"{p['order_seed']}/isa/{workload}"), []
            for block in range(p["blocks"]):
                order = list(p["isa"]["subjects"])
                rng.shuffle(order)
                for s in order:
                    command = [BUILD / "forge" / s, "run", trace, "--mode", "throughput", "--cpu", m.cpus[0]]
                    rows.append(json.loads(run(command, capture=True, timeout=120).stdout) | {"group": f"isa-{workload}", "subject": s, "block": block,
                                                                                                  "command": redact(" ".join(map(str, command)))})
            return rows

        rows = m.group(f"isa-{workload}", measure)
        time_of = {s: [r["reps"][0]["ns"] / r["events"] for r in sorted(rows, key=lambda r: r["block"]) if r["subject"] == s] for s in p["isa"]["subjects"]}
        scalar, vector = (time_of[s] for s in p["isa"]["subjects"])
        out[workload] = {"scalar_ns": round(statistics.median(scalar), 2), "avx2_ns": round(statistics.median(vector), 2), "avx2_vs_scalar_time": paired_ratio(vector, scalar)}
    return out


def _report(c: Campaign, p: dict, s: dict) -> str:
    cap, view, udp, j = s["capacity"], s["view"], s["udp"], s["journal"]
    row = lambda name, q: f"| {name} | " + " | ".join(f"{q[k]:,}" for k in (*QUANTILES, "max")) + " |"
    head = "| p50 | p95 | p99 | p99.9 | p99.99 | max |"
    ci = lambda r: f"{r['ratio']:.3f} ({r['ci95'][0]:.3f}–{r['ci95'][1]:.3f})"
    lines = [f"# {c.id}", "", f"Synthetic workload `{p['workload']}`, seed {p['seed']}, {p['events']:,} timed messages. {c.before['cpu_model']}, engine on CPU {c.before['pinned_cpu']}, "
             f"governor {c.before['governor']}, mains power. Ratios carry paired 95% intervals over {p['blocks']} blocks. Hardware counters: {c.before['hardware_counters']}.", "",
             "## Datagram to published view", "", f"Capacity {cap['messages_per_s'] / 1e6:.2f} M messages/s with one message per datagram and per-datagram timing. "
             f"The table is at {p['half_load_percent']}% of that, in ns from scheduled arrival, medians over blocks. Target {view['target']}.", "",
             f"| Subject {head}", "|---|" + "---:|" * 6, *(row(k, v) for k, v in view["median_of_blocks_ns"].items()), row("ring: wait only", view["queue_wait_ns"]), "",
             "| Closed loop | M messages/s | Allocations |", "|---|---:|---:|", *(f"| {k} | {v['messages_per_s'] / 1e6:.2f} | {v['allocations']} |" for k, v in cap["subjects"].items()), "",
             "Engine book against hand-written book, time per message: " + ", ".join(f"{ci(r)} at {n} per datagram" for n, r in cap["engine_vs_hand_time"].items()) + ".", "",
             "## Load", "", f"| Load | Stable {head}", "|---:|---|" + "---:|" * 6,
             *(f"| {x['load_percent']}% | {'yes' if x['stable'] else 'no'} | " + " | ".join(f"{x['ns'][k]:,}" for k in (*QUANTILES, "max")) + " |" for x in s["load_curve"]), "",
             "## Observers", "", "| Condition | Observer | p99 ratio | | p99.9 ratio | | Samples dropped |", "|---|---|---|---|---|---|---:|",
             *(f"| {w} | {k} | {ci(v['p99'])} | {v['p99']['verdict']} | {ci(v['p99.9'])} | {v['p99.9']['verdict']} | {v['samples_dropped']:,} of {v['samples_offered']:,} |" for w, x in s["observer"].items() for k, v in x.items()), "",
             f"The control is {p['observer']['control']}. Observers against it:", "", "| Condition | Comparison | p99 ratio | | p99.9 ratio | |", "|---|---|---|---|---|---|",
             *(f"| {w} | {k} | {ci(v['p99'])} | {v['p99']['verdict']} | {ci(v['p99.9'])} | {v['p99.9']['verdict']} |" for w, x in s["observer_attribution"].items() for k, v in x.items()), "",
             "## Partitions in parallel", "", "| Workers | M messages/s | Speedup | Efficiency | Slowest / fastest worker | Target |", "|---:|---:|---|---:|---:|---|",
             *(f"| {n} | {v['messages_per_s'] / 1e6:.2f} | {ci(v['speedup'])} | {v['efficiency']:.2f} | {v['worker_skew']:.3f} | {v.get('verdict', '')} |" for n, v in s["scaling"].items()), "",
             "## Loopback UDP", "", f"Lossless up to {udp['sustainable_per_s']:,} datagrams/s in the ramp. At {udp['rate']:,}/s, {udp['lost']} of {udp['offered']:,} lost. Target {udp['verdict']}.", "",
             f"| ns {head}", "|---|" + "---:|" * 6, row("scheduled send to view", udp["ns"]), row("of which sender lateness", udp["sender_lateness_ns"]), "",
             "## Journal, memory, idle", "", f"- Journal drains {min(j['input_mb_per_s'])} to {max(j['input_mb_per_s'])} MB/s of input, worst case {j['worst_ratio']} times the configured {j['configured_mb_per_s']} MB/s. "
             f"{j['journal_bytes_per_message']} bytes per message, longest commit {j['commit_max_ms']} ms. {j['verdict']}.",
             *(f"- Memory, {k} book: {v['bytes_per_live_order']} bytes per live order at {v['live_orders']:,} of {v['max_orders']:,}, {v['bytes_per_order_of_capacity']} per order of capacity. {v['verdict']}." for k, v in s["memory"].items()),
             f"- Idle, no traffic: {max(s['idle']['cpu_percent'])}% of one core. {s['idle']['verdict']}.", "",
             "## AVX2 bitmap scan", "", *(f"- {w}: {v['scalar_ns']} ns scalar, {v['avx2_ns']} ns AVX2, ratio {ci(v['avx2_vs_scalar_time'])}" for w, v in s["isa"].items()), ""]
    return "\n".join(lines)
