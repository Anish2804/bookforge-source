"""P11: the slowest messages at half load over long runs, and what each of them waited for."""

from __future__ import annotations

import json
import random
import statistics

from .bench import QUANTILES, Campaign, machine, on_mains, paired_ratio, quantile, quietest_cpu, read_histogram
from .common import BUILD, ROOT, BfError, evidence, redact, run
from .testing import build

TOOL = BUILD / "release/bf_enginebench"
MORE = {"p50": 50_000, "p75": 75_000, "p90": 90_000, "p95": 95_000, "p99": 99_000, "p99.9": 99_900, "p99.99": 99_990}
CAUSES = ("start", "outside", "inside", "slow")


def judge(blocks: list[dict[str, float]], target: dict[str, float]) -> str:
    """Every message counts. `blocks` holds the quantiles of whole runs."""
    return "MET" if all(statistics.median(b[q] for b in blocks) <= limit for q, limit in target.items()) else "MISSED"


def shares(runs: list[dict]) -> dict:
    """How the late messages of all runs divide among their causes."""
    late = {c: sum(r["late"][c] for r in runs) for c in CAUSES}
    total = sum(late.values())
    return {"late": total, "per_million": round(1e6 * total / sum(r["messages"] for r in runs)), "percent": {c: round(100 * n / total, 1) if total else 0.0 for c, n in late.items()}}


def describe(runs: list[dict], histograms: list[dict[int, int]]) -> dict:
    ns = lambda r, part, q: r[part]["ticks"][q] * r["ns_per_tick"]
    middle = lambda values: statistics.median(list(values))
    seconds = sum(r["ns"] for r in runs) / 1e9
    return {"ns": {q: round(middle(quantile(h, n) * r["ns_per_tick"] for r, h in zip(runs, histograms, strict=True))) for q, n in MORE.items()}
            | {"max": round(middle(ns(r, "latency", "max") for r in runs)), "mean": round(middle(sum(t * n for t, n in h.items()) / sum(h.values()) * r["ns_per_tick"] for r, h in zip(runs, histograms, strict=True)))},
            "p99.9_ns_by_block": [round(ns(r, "latency", "p99.9")) for r in runs],
            **{part: {q: round(middle(ns(r, part, q) for r in runs)) for q in [*QUANTILES, "max"]} for part in ("start", "rest")},
            "causes": shares(runs), "put_aside_us_per_s": round(sum(r["put_aside_us"] for r in runs) / seconds),
            "work_ns": {"mean": round(middle(r["work_ns"]["mean"] for r in runs), 1), "slowest_window": round(max(r["work_ns"]["slowest_window"] for r in runs), 1)},
            "holes_per_s": {k: round(sum(r["holes"][k]["count"] for r in runs) / seconds) for k in ("outside", "inside")},
            "longest_hole_us": {k: round(max(r["holes"][k]["longest_us"] for r in runs), 1) for k in ("outside", "inside")}, "allocations": sum(r["allocations"] for r in runs)}


def bench_tail() -> dict:
    from .data import generate

    p = json.loads((ROOT / "configs/protocols/tail-v1.json").read_text())
    build("release")
    build("forge")
    trace, meta = generate(p["workload"], p["seed"], p["events"])
    rng, rows, scans = random.Random(p["order_seed"]), [], []
    runs: dict[str, list[dict]] = {s: [] for s in p["subjects"]}
    histograms: dict[str, list[dict[int, int]]] = {s: [] for s in p["subjects"]}
    with machine(exclusive=True):
        c = Campaign("P11", "tail", p)
        c.cli = ("bench", "tail")

        def once(subject: str, block: int, *argv: object) -> dict:
            command = [TOOL, trace, *argv]
            r = json.loads(run(command, capture=True, timeout=120).stdout)
            c.commands.append(redact(" ".join(map(str, command))))
            rows.append({"subject": subject, "block": block, "cpu": argv[argv.index("--cpus") + 1], "result": json.dumps(r)})
            return r

        first, _ = quietest_cpu()
        closed = [once("capacity", b, "load", "--cpus", first) for b in range(p["capacity"]["runs"])]
        capacity = statistics.median(r["messages"] / r["reps"][0]["ns"] for r in closed) * 1e9
        rate = round(capacity * p["half_load_percent"] / 100)
        for block in range(p["blocks"]):
            cpu, scan = quietest_cpu()
            scans.append({"cpu": cpu, "stolen_us": {str(x["cpu"]): x["stolen_us"] for x in scan}})
            for s in rng.sample(list(p["subjects"]), len(p["subjects"])):
                part = c.dir / "run.part.csv"
                r = once(s, block, "tail", "--book", s, "--cpus", cpu, "--rate", rate, "--start", p["start_messages"], "--hole-ns", p["hole_ns"], "--limit-ns", p["late_ns"], "--histogram", part)
                h = read_histogram(part)
                if any(quantile(h, q) != r["latency"]["ticks"][label] for label, q in QUANTILES.items()):
                    raise BfError("tail: an independent quantile disagrees with the engine benchmark")
                runs[s].append(r)
                histograms[s].append(h)
            print(f"block {block + 1} of {p['blocks']}", flush=True)
        if not on_mains():
            raise BfError("mains power was lost during the campaign, so it is discarded")
    ns = lambda s, q: [r["latency"]["ticks"][q] * r["ns_per_tick"] for r in runs[s]]
    summary = {"rate": rate, "capacity_per_s": round(capacity), "target": judge([{q: r["latency"]["ticks"][q] * r["ns_per_tick"] for q in QUANTILES} for r in runs["engine"]], p["view_target_ns"]),
               "subjects": {s: describe(runs[s], histograms[s]) for s in runs},
               "engine_against": {s: {q: paired_ratio(ns("engine", q), ns(s, q)) for q in ("p99", "p99.9")} for s in ("hand", "control")}, "processors": scans}
    pooled = {s: _pool(h) for s, h in histograms.items()}
    public = c.finish({"dataset": meta, "class": "synthetic"}, rows, pooled, {"final_state_checked_in_every_engine_run": True, "runs": len(rows)}, summary, _report(c, p, summary))
    evidence("P11", "tail", {"campaign": c.id, "report": f"{public.relative_to(ROOT)}/summary.md", **summary}, c.started)
    print((public / "summary.md").read_text())
    return summary


def _pool(histograms: list[dict[int, int]]) -> dict[int, int]:
    out: dict[int, int] = {}
    for h in histograms:
        for tick, n in h.items():
            out[tick] = out.get(tick, 0) + n
    return out


def _report(c: Campaign, p: dict, s: dict) -> str:
    names = [*MORE, "max", "mean"]
    ci = lambda r: f"{r['ratio']:.2f} ({r['ci95'][0]:.2f}–{r['ci95'][1]:.2f})"
    each = s["subjects"].items()
    return "\n".join([
        f"# {c.id}", "", f"Synthetic workload `{p['workload']}`, seed {p['seed']}, {p['events']:,} messages per run, {p['blocks']} blocks on a {c.before['cpu_model']}, governor {c.before['governor']}, mains power. "
        f"{s['rate'] / 1e6:.2f} M messages/s, {p['half_load_percent']}% of the capacity of {s['capacity_per_s'] / 1e6:.2f} M/s, one message per datagram. The quietest processor was chosen before each block.", "",
        f"**Target {s['target']}**, judged on whole runs. Latency in ns from scheduled arrival to the published view, medians over blocks.", "",
        "| Subject | " + " | ".join(names) + " |", "|---|" + "---:|" * len(names), *(f"| {k} | " + " | ".join(f"{v['ns'][q]:,}" for q in names) + " |" for k, v in each), "",
        f"The control serves the same schedule with plain memory accesses and no engine. Engine against it: p99 {ci(s['engine_against']['control']['p99'])}, p99.9 {ci(s['engine_against']['control']['p99.9'])}. "
        f"Against the hand-written book: p99 {ci(s['engine_against']['hand']['p99'])}, p99.9 {ci(s['engine_against']['hand']['p99.9'])}.", "",
        "p99.9 of each block in µs: " + "; ".join(f"{k} " + ", ".join(f"{x / 1000:.1f}" for x in v["p99.9_ns_by_block"]) for k, v in each) + ".", "",
        f"## The first {p['start_messages']:,} messages and the rest", "", "| | p50 | p95 | p99 | p99.9 | p99.99 | max |", "|---|" + "---:|" * 6,
        *(f"| {k}, {part} | " + " | ".join(f"{v[part][q]:,}" for q in [*QUANTILES, "max"]) + " |" for k, v in each for part in ("start", "rest")), "",
        f"## What messages later than {p['late_ns'] / 1000:.0f} µs waited for", "", "| Subject | Late per million | Start | Hole outside a message | Hole inside a message | Slow |", "|---|" + "---:|" * 5,
        *(f"| {k} | {v['causes']['per_million']:,} | " + " | ".join(f"{v['causes']['percent'][x]}%" for x in CAUSES) + " |" for k, v in each), "",
        f"A hole is at least {p['hole_ns'] / 1000:.0f} µs without progress. Holes inside the control's work cannot come from the engine. Slow means that the holes are too short to account for the wait.", "",
        "| Subject | Holes per s outside | inside | Longest µs outside | inside | Put aside by other tasks, µs per s | Work per message, ns | in the slowest 10,000 |", "|---|" + "---:|" * 7,
        *(f"| {k} | {v['holes_per_s']['outside']} | {v['holes_per_s']['inside']} | {v['longest_hole_us']['outside']} | {v['longest_hole_us']['inside']} | {v['put_aside_us_per_s']} | {v['work_ns']['mean']} | {v['work_ns']['slowest_window']} |" for k, v in each), "",
        "The start, the causes, the hand-written book and the control decide nothing about the target.", ""])
