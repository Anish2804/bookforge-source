"""P16: what link-time and profile-guided optimization change, judged against a plain build."""

from __future__ import annotations

import json
import random
import shutil
import statistics
import time

from .bench import Campaign, bench_cpu, machine, on_mains, paired_ratio
from .common import BUILD, ROOT, BfError, evidence, redact, run
from .testing import build, ctest

ENGINE = "bf_enginebench"


def _train(p: dict) -> None:
    """A profile recorded for other sources would mislead the compiler without an error, so it always starts empty."""
    from .data import generate

    shutil.rmtree(BUILD / "pgo-profile", ignore_errors=True)
    build("pgo-train")
    for w in p["workloads"]:
        for seed in p["seeds"]:
            run([BUILD / "pgo-train" / ENGINE, generate(w, seed, p["events"])[0], "load", "--cpus", bench_cpu()], capture=True, timeout=120)


def _clean_build(preset: str) -> float:
    build(preset)
    run(["cmake", "--build", "--preset", preset, "--target", "clean"], capture=True)
    started = time.monotonic()
    build(preset)
    return round(time.monotonic() - started, 1)


def bench_builds() -> dict:
    from .data import generate

    p = json.loads((ROOT / "configs/protocols/build-variants-v2.json").read_text())
    traces = {w: generate(w, p["judged_on"]["seed"], p["judged_on"]["events"]) for w in p["judged_on"]["workloads"]}
    _train(p["training"])
    seconds = {v: _clean_build(v) for v in p["variants"]}
    tests = {v: ctest(v, "^unit_") for v in p["variants"]}
    rng, rows = random.Random(p["order_seed"]), []
    times: dict = {w: {v: [] for v in p["variants"]} for w in traces}
    with machine(exclusive=True):
        c = Campaign("P16", "builds", p)
        c.cli = ("bench", "builds")
        for block in range(p["blocks"]):
            for w, v in rng.sample([(w, v) for w in traces for v in p["variants"]], len(traces) * len(p["variants"])):
                command = [BUILD / v / ENGINE, traces[w][0], "load", "--cpus", c.before["pinned_cpu"]]
                r = json.loads(run(command, capture=True, timeout=120).stdout)
                c.commands.append(redact(" ".join(map(str, command))))
                times[w][v].append(r["reps"][0]["ns"] / r["messages"])
                rows.append({"subject": f"{v}, {w}", "block": block, "result": json.dumps(r["reps"][0])})
        if not on_mains():
            raise BfError("mains power was lost during the campaign, so it is discarded")
    judged = {v: {w: paired_ratio(times[w][v], times[w][p["reference"]]) for w in traces} for v in p["variants"] if v != p["reference"]}
    summary = {"ns_per_message": {w: {v: round(statistics.median(x), 2) for v, x in t.items()} for w, t in times.items()}, "reference": p["reference"], "against_reference": judged,
               "faster": {v: all(r["ci95"][1] < 1 for r in by.values()) for v, by in judged.items()},
               "engine_text_bytes": {v: int(run(["size", BUILD / v / ENGINE], capture=True).stdout.splitlines()[1].split()[0]) for v in p["variants"]}, "clean_build_s": seconds, "unit_tests": tests}
    table = [f"| {v} | " + " | ".join(f"{summary['ns_per_message'][w][v]}" + ("" if v == p["reference"] else f", {judged[v][w]['ratio']} ({judged[v][w]['ci95'][0]}–{judged[v][w]['ci95'][1]})") for w in traces)
             + f" | {summary['engine_text_bytes'][v]:,} | {seconds[v]} |" for v in p["variants"]]
    report = "\n".join([f"# {c.id}", "", f"Engine on CPU {c.before['pinned_cpu']} of a {c.before['cpu_model']}, governor {c.before['governor']}, mains power. Time per message in ns, and its paired ratio to the {p['reference']} build with a 95% interval over {p['blocks']} blocks.", "",
                        "| Build | " + " | ".join(traces) + " | Code bytes | Clean build s |", "|---|" + "---:|" * (len(traces) + 2), *table, "", "Trained on the train split, judged on the validation split. Every variant passes the unit tests. Instruction cache pressure is not measured: hardware counters are blocked.", ""])
    public = c.finish({"datasets": {w: m for w, (_, m) in traces.items()}, "class": "synthetic"}, rows, {}, {"final_state_checked_in_every_run": True, "runs": len(rows)}, summary, report)
    evidence("P16", "builds", {"campaign": c.id, "report": f"{public.relative_to(ROOT)}/summary.md", **summary}, c.started)
    print(report)
    return summary
