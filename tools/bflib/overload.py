"""Load beyond capacity and traces longer than memory, each under a frozen protocol."""

from __future__ import annotations

import json
import random
import statistics

from .bench import QUANTILES, Campaign, machine, on_mains, quantile, read_histogram
from .common import ROOT, BfError, evidence, redact, run
from .matrix import TOOL, _ns, _speed
from .testing import build


class _Runs:
    """Runs of the engine benchmark inside one campaign, each kept as an outcome."""

    def __init__(self, campaign: Campaign):
        self.c, self.rows = campaign, []

    def __call__(self, subject: str, block: int, trace: object, *argv: object, timeout: float = 180) -> dict:
        command = [TOOL, trace, *argv, "--cpus", self.c.before["pinned_cpu"]]
        r = json.loads(run(command, capture=True, timeout=timeout).stdout)
        self.c.commands.append(redact(" ".join(map(str, command))))
        self.rows.append({"subject": subject, "block": block, "result": json.dumps(r)})
        return r


def shape(capacity: float, base: float, factor: float, duration_ms: float, spare: float) -> dict:
    """The schedule of one burst size and what a queue served at `capacity` should do with it."""
    seconds = duration_ms / 1e3
    messages = round(factor * capacity * seconds)
    drain = (factor - 1) * seconds / (1 - base)
    return {"messages": messages, "every": round(messages + (1 + spare) * base * capacity * drain), "rate": round(base * capacity), "burst_rate": round(factor * capacity),
            "expected_backlog": round((factor - 1) * capacity * seconds), "expected_drain_ms": round(drain * 1e3, 2)}


def required_capacity(burst: int, duration_ms: float, base_rate: float, drain_ms: float) -> float:
    """Messages/s that empty the queue `drain_ms` after the last message of the burst."""
    return (burst + base_rate * drain_ms / 1e3) / ((duration_ms + drain_ms) / 1e3)


def digest(bursts: list[dict], s: dict) -> dict:
    drains = [b["drain_ns"] for b in bursts]
    known = [d / 1e6 for d in drains if d is not None]
    return {"bursts": len(bursts), "undrained": len(drains) - len(known), "peak_backlog": [round(statistics.median(b["peak_backlog"] for b in bursts)), max(b["peak_backlog"] for b in bursts)],
            "drain_ms": [round(statistics.median(known), 2), round(max(known), 2)] if known else None,
            "longest_wait_ms": round(max(b["longest_wait_ns"] for b in bursts) / 1e6, 2), "expected_backlog": s["expected_backlog"], "expected_drain_ms": s["expected_drain_ms"]}


def bench_overload() -> dict:
    from .data import generate

    p = json.loads((ROOT / "configs/protocols/overload-v1.json").read_text())
    build("release")
    trace, meta = generate(p["workload"], p["seed"], p["events"])
    rng = random.Random(p["order_seed"])
    options = lambda s: ("--rate", s["rate"], "--burst-rate", s["burst_rate"], "--burst-messages", s["messages"], "--burst-every", s["every"])
    with machine(exclusive=True):
        c = Campaign("P15", "overload", p)
        c.cli = ("bench", "overload")
        once = _Runs(c)
        capacity = statistics.median(_speed(once("closed loop", b, trace, "load")) for b in range(p["blocks"]))
        plan = {f: shape(capacity, p["base_load"], f, p["bursts"]["duration_ms"], p["spare"]) for f in p["bursts"]["factors"]}
        offered: dict = {f: [] for f in plan}
        simulated: dict = {f: [] for f in plan}
        for block in range(p["blocks"]):
            for f, virtual in rng.sample([(f, v) for f in plan for v in (0, 1)], 2 * len(plan)):
                r = once(f"{f}x {'simulated' if virtual else 'offered'}", block, trace, "burst", *options(plan[f]), "--virtual", virtual, "--reps", 1 if virtual else p["bursts"]["repeats"])
                (simulated if virtual else offered)[f] += r["bursts"]
        x = p["simulated"]["extreme"]
        extreme = shape(capacity, p["base_load"], x["factor"], x["duration_ms"], 0)
        extreme["every"] = p["events"]  # one burst per pass
        far = [b for block in range(p["blocks"]) for b in once(f"{x['factor']}x simulated", block, trace, "burst", *options(extreme), "--virtual", 1)["bursts"]]
        if not on_mains():
            raise BfError("mains power was lost during the campaign, so it is discarded")

    summary = {"capacity_per_s": round(capacity), "base_per_s": round(capacity * p["base_load"]), "offered": {f"{f}x": digest(offered[f], plan[f]) for f in plan}, "simulated": {f"{f}x": digest(simulated[f], plan[f]) for f in plan}}
    apart = {f: round(100 * abs(summary["simulated"][f]["drain_ms"][0] / v["drain_ms"][0] - 1), 1) for f, v in summary["offered"].items() if v["drain_ms"] and summary["simulated"][f]["drain_ms"]}
    trusted = len(apart) == len(plan) and max(apart.values()) <= p["simulated"]["agreement_percent"]
    summary["model_differs_percent"] = apart
    summary["projection"] = {"factor": x["factor"], "messages": extreme["messages"], "trusted": trusted, "kind": "arithmetic over measured service times, not processed at this rate",
                             **digest(far, extreme), "required_capacity_per_s": {f"drain in {t} ms": round(required_capacity(extreme["messages"], x["duration_ms"], extreme["rate"], t)) for t in p["required_capacity_for_drain_ms"]}}
    summary["verdict"] = "MET" if all(v["undrained"] == 0 for v in summary["offered"].values()) else "MISSED"
    return _publish(c, once, meta, summary, _overload_report(c, p, summary), "overload")


def _publish(c: Campaign, once: _Runs, dataset: object, summary: dict, report: str, name: str, histograms: dict | None = None) -> dict:
    public = c.finish({"dataset": dataset, "class": "synthetic"}, once.rows, histograms or {}, {"final_state_checked_in_every_run": True, "runs": len(once.rows)}, summary, report)
    evidence("P15", name, {"campaign": c.id, "report": f"{public.relative_to(ROOT)}/summary.md", **summary}, c.started)
    print((public / "summary.md").read_text())
    return summary


def _overload_report(c: Campaign, p: dict, s: dict) -> str:
    row = lambda k, v: f"| {k} | {v['bursts']} | {v['undrained']} | {v['peak_backlog'][0]:,} / {v['peak_backlog'][1]:,} | {v['expected_backlog']:,} | " + (f"{v['drain_ms'][0]} / {v['drain_ms'][1]}" if v["drain_ms"] else "none") + f" | {v['expected_drain_ms']} | {v['longest_wait_ms']} |"
    q = s["projection"]
    return "\n".join([f"# {c.id}", "", f"One engine on CPU {c.before['pinned_cpu']} of a {c.before['cpu_model']}, governor {c.before['governor']}, mains power. Capacity {s['capacity_per_s'] / 1e6:.2f} M messages/s; "
                      f"between bursts {s['base_per_s'] / 1e6:.2f} M/s arrive. Bursts last {p['bursts']['duration_ms']} ms. Every burst drained: {s['verdict']}.", "",
                      "| Arrival rate against capacity | Bursts | Never drained | Peak backlog, median / worst | Expected | Drain ms, median / worst | Expected | Longest wait ms |", "|---|---:|---:|---:|---:|---:|---:|---:|",
                      *(row(f"{k}, offered", v) for k, v in s["offered"].items()), *(row(f"{k}, simulated", v) for k, v in s["simulated"].items()), row(f"{q['factor']}x, simulated", q), "",
                      f"Simulated rows queue measured service times against the schedule by arithmetic; no message arrived at that rate. Median drain times differ from the offered ones by {s['model_differs_percent']} percent, so the {q['factor']}x row is {'usable' if q['trusted'] else 'not to be trusted'}.", "",
                      f"To empty the queue after {q['messages']:,} messages at {q['factor']}x, the engine would need " + ", ".join(f"{v / 1e6:,.1f} M/s for a {k}" for k, v in q["required_capacity_per_s"].items()) + ".", "", f"Not covered: {p['not_covered']}.", ""])


def bench_stream() -> dict:
    from .data import generate

    p = json.loads((ROOT / "configs/protocols/stream-v1.json").read_text())
    build("release")
    made = [generate(p["workload"], seed, p["events"]) for seed in p["seeds"]]
    traces = ",".join(str(t) for t, _ in made)
    with machine(exclusive=True):
        c = Campaign("P15", "stream", p)
        c.cli = ("bench", "stream")
        once = _Runs(c)
        w3 = [once("W3", i, traces, "stream", "--laps", p["W3"]["laps"], timeout=300) for i in range(p["W3"]["repetitions"])]
        rate = round(p["latency"]["load"] * statistics.median(r["messages"] / r["ns"] for r in w3) * 1e9)
        part = c.dir / "stream-latency.csv"
        pooled: dict[int, int] = {}
        for i in range(p["latency"]["repetitions"]):
            r = once("W3 latency", i, traces, "stream", "--rate", rate, "--histogram", part, timeout=300)
            for tick, n in read_histogram(part).items():
                pooled[tick] = pooled.get(tick, 0) + n
        part.unlink()  # one repetition; the campaign keeps the pooled histogram
        w4 = once("W4", 0, traces, "stream", "--laps", p["W4"]["laps"], timeout=900)
        if not on_mains():
            raise BfError("mains power was lost during the campaign, so it is discarded")
    per_message = lambda rows: sum(x["ns"] for x in rows) / sum(x["messages"] for x in rows)
    laps = [per_message(w4["segments"][i:i + len(made)]) for i in range(0, len(w4["segments"]), len(made))]
    change = [x["change_ns"] for r in (*w3, w4) for x in r["segments"]]
    drift = round(100 * (laps[-1] / laps[0] - 1), 2)
    summary = {"W3": {"messages": w3[0]["messages"], "repetitions": len(w3), "messages_per_s": [round(r["messages"] / r["ns"] * 1e9) for r in w3]},
               "W4": {"messages": w4["messages"], "messages_per_s": round(w4["messages"] / w4["ns"] * 1e9), "ns_per_message_by_lap": [round(x, 2) for x in laps], "last_against_first_percent": drift, "verdict": "MET" if drift <= p["stable_percent"] else "MISSED"},
               "allocations": sum(r["allocations"] for r in (*w3, w4)), "opening_orders": w4["segments"][0]["opening_orders"],
               "change_ms": {"median": round(statistics.median(change) / 1e6, 2), "max": round(max(change) / 1e6, 2), "share_of_time_percent": round(100 * sum(x["change_ns"] for x in w4["segments"]) / (w4["ns"] + sum(x["change_ns"] for x in w4["segments"])), 2)},
               "latency": {"rate": rate, "observations": sum(pooled.values()), "ns": {k: round(quantile(pooled, q) * r["ns_per_tick"]) for k, q in QUANTILES.items()} | {"max": round(max(pooled) * r["ns_per_tick"])}, "beyond_p99.99": sum(pooled.values()) // 10_000}}
    return _publish(c, once, [m for _, m in made], summary, _stream_report(c, summary), "stream", {"latency": pooled})


def _stream_report(c: Campaign, s: dict) -> str:
    a, b, t, q = s["W3"], s["W4"], s["change_ms"], s["latency"]
    return "\n".join([f"# {c.id}", "", f"One engine on CPU {c.before['pinned_cpu']} of a {c.before['cpu_model']}, governor {c.before['governor']}, mains power. Synthetic traces of 1M messages, one in memory at a time, every final book equal to the reference.", "",
                      f"- W3, {a['messages']:,} messages per repetition: " + ", ".join(f"{x / 1e6:.2f}" for x in a["messages_per_s"]) + " M messages/s.",
                      f"- W4, {b['messages']:,} messages: {b['messages_per_s'] / 1e6:.2f} M messages/s. The last lap took {b['last_against_first_percent']:+}% against the first, {b['verdict']}. Per lap, ns per message: {b['ns_per_message_by_lap']}.",
                      f"- Changing session, with {s['opening_orders']:,} opening orders: median {t['median']} ms, longest {t['max']} ms, {t['share_of_time_percent']}% of W4. Not included in the rates.", f"- Allocations while messages were timed: {s['allocations']}.", "",
                      f"At {q['rate'] / 1e6:.2f} M messages/s, half of the W3 rate, from scheduled arrival to published view, {q['observations']:,} observations, {q['beyond_p99.99']:,} beyond p99.99:", "",
                      "| ns | " + " | ".join(q["ns"]) + " |", "|---|" + "---:|" * len(q["ns"]), "| latency | " + " | ".join(f"{v:,}" for v in q["ns"].values()) + " |", ""])
