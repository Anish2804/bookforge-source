"""Hardware counters for the book mutations, with root for `perf` alone.

The kernel refuses counters to ordinary users here, and that setting stays. The owner runs this command in
a terminal and gives sudo their password. Only /usr/bin/perf then runs as root; it starts the measured
program as the user again.
"""

from __future__ import annotations

import hashlib
import json
import os
import random
import re
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path

from .bench import Campaign, bench_cpu, machine, on_mains, paired_ratio
from .common import ROOT, BfError, build_tree, evidence, jobs, redact, run

PERF, SETPRIV = "/usr/bin/perf", "/usr/bin/setpriv"
AS_ROOT = ("sudo", "-n", PERF)
PROGRAM = ROOT / "build/forge/bf_bookcounters"


def as_user() -> tuple[str, ...]:
    return (SETPRIV, f"--reuid={os.getuid()}", f"--regid={os.getgid()}", "--init-groups", "--no-new-privs")


def parse(text: str, wanted: list[str]) -> dict[str, float | None]:
    """Counts of `perf stat -x,`. None: the processor or the kernel does not offer the event."""
    found: dict[str, float | None] = {}
    for line in text.splitlines():
        f = line.split(",")
        if len(f) < 5 or f[2] not in wanted:
            continue
        if f[0] == "<not supported>":
            found[f[2]] = None
        elif not re.fullmatch(r"\d+(\.\d+)?", f[0]):
            raise BfError(f"perf did not count {f[2]}: {f[0]}")
        elif float(f[4]) < 99.99:
            raise BfError(f"{f[2]} was counted for only {f[4]}% of the time; its number would be an estimate")
        else:
            found[f[2]] = float(f[0])
    if missing := [e for e in wanted if e not in found]:
        raise BfError(f"perf reported nothing for {', '.join(missing)}: {text.strip()[-300:]}")
    return found


def count(book: str, trace: Path, events: list[str], cpu: int, perf: tuple[str, ...] = AS_ROOT, user: tuple[str, ...] | None = None) -> tuple[dict, str]:
    """Events per mutation of one process, and the command that produced them."""
    with tempfile.TemporaryDirectory(prefix="bf-perf-") as tmp:
        control, ack = Path(tmp) / "control", Path(tmp) / "ack"
        os.mkfifo(control, 0o600)
        os.mkfifo(ack, 0o600)
        command = [*perf, "stat", "-x,", "--delay=-1", f"--control=fifo:{control},{ack}", "-e", ",".join(events), "--", *(as_user() if user is None else user),
                   str(PROGRAM), str(trace), "--book", book, "--cpu", str(cpu), "--control", str(control), "--ack", str(ack)]
        done = subprocess.run(command, capture_output=True, text=True, timeout=120, env=os.environ | {"LC_ALL": "C"})
    if done.returncode:
        raise BfError(f"{book}: exit {done.returncode}: {done.stderr.strip()[-400:]}")
    result = json.loads(done.stdout)
    return {e: None if v is None else v / result["events"] for e, v in parse(done.stderr, events).items()} | {"ns": result["ns"] / result["events"]}, redact(" ".join(command)).replace(tmp, "$TMP")


def decide(ratio: dict, target: float) -> str:
    low, high = ratio["ci95"]
    return "MET" if high <= target else "MISSED" if low > target else "INCONCLUSIVE"


def summarize(rows: list[dict], p: dict, chosen: dict[str, str]) -> dict:
    regimes = {}
    for regime in p["regimes"]:
        books = ("B2", chosen[regime])
        of = lambda pass_, book: [r for r in rows if (r["regime"], r["pass"], r["book"]) == (regime, pass_, book)]  # in block order
        medians = {b: {e: None if any(r["per_event"][e] is None for r in of(name, b)) else round(statistics.median(r["per_event"][e] for r in of(name, b)), 4)
                       for name, events in p["passes"].items() for e in events if name == "work" or e != "cycles"} for b in books}
        cycles = paired_ratio([r["per_event"]["cycles"] for r in of("work", books[1])], [r["per_event"]["cycles"] for r in of("work", books[0])])
        regimes[regime] = {"layout": books[1], "per_mutation": medians, "cycles_vs_B2": cycles}
    declared = regimes[p["declared_regime"]]
    return {"regimes": regimes, "declared_regime": p["declared_regime"], "verdict": decide(declared["cycles_vs_B2"], p["target_ratio"])}


def _permission() -> None:
    for tool in (PERF, SETPRIV):
        s = os.stat(os.path.realpath(tool))
        if s.st_uid != 0 or s.st_mode & 0o022:
            raise BfError(f"{tool} is not a system program that only root can change")
    if os.getuid() == 0:
        raise BfError("run this as yourself; it asks sudo for perf alone", 2)
    if not sys.stdin.isatty():
        raise BfError("this needs a terminal, because sudo asks for your password: open one and run tools/bf bench counters", 2)
    print("Counting needs root for /usr/bin/perf only. The measured program runs as you, and no system setting changes.", flush=True)
    if subprocess.run(["sudo", "-v"]).returncode:
        raise BfError("sudo refused; nothing was measured")


def bench_counters() -> dict:
    from forge.builder import build, load_manifests

    from .data import generate

    p = json.loads((ROOT / "configs/protocols/counters-v1.json").read_text())
    chosen = json.loads((ROOT / "evidence/P07/frozen.json").read_text())["selection"]["objectives"]["throughput"]["by_regime"]
    build([])
    with build_tree("forge"):
        run(["cmake", "--build", "--preset", "forge", "-j", str(jobs()), "--target", PROGRAM.name], capture=True, timeout=900)
    traces = {r: generate(r, p["seed"], p["events"]) for r in p["regimes"]}
    _permission()
    rng, rows = random.Random(p["order_seed"]), []
    with machine(exclusive=True):
        c = Campaign("P11", "book-counters", p)
        c.cli = ("bench", "counters")
        cpu = bench_cpu()
        for block in range(p["blocks"]):
            for regime in p["regimes"]:
                for name, events in p["passes"].items():
                    for book in rng.sample(["B2", chosen[regime]], 2):
                        per_event, command = count(book, traces[regime][0], events, cpu)
                        c.commands.append(command)
                        rows.append({"block": block, "regime": regime, "pass": name, "book": book, "per_event": per_event})
            print(f"block {block + 1} of {p['blocks']}", flush=True)
        if not on_mains():
            raise BfError("mains power was lost during the campaign, so it is discarded")
    summary = summarize(rows, p, chosen) | {"program_sha256": hashlib.sha256(PROGRAM.read_bytes()).hexdigest(), "B2_sha256": load_manifests()["B2"]["binary_sha256"]}
    c.counters = {"hardware": summary["regimes"], "how": p["privilege"]}
    public = c.finish({"datasets": {r: m for r, (_, m) in traces.items()}, "class": "synthetic"}, [r | {"per_event": json.dumps(r["per_event"])} for r in rows], {},
                      {"final_state_checked_in_every_run": True, "runs": len(rows)}, summary, _report(c, p, summary))
    evidence("P11", "counters", {"campaign": c.id, "report": f"{public.relative_to(ROOT)}/summary.md", **summary}, c.started)
    print((public / "summary.md").read_text())
    return summary


def _report(c: Campaign, p: dict, s: dict) -> str:
    show = lambda v: "unavailable" if v is None else f"{v:.0f}" if v >= 100 else f"{v:.2f}" if v >= 0.1 or v == 0 else f"{v:.4f}"
    events = [e for name, es in p["passes"].items() for e in es if name == "work" or e != "cycles"]
    lines = [f"# {c.id}", "", f"Events per mutation, medians over {p['blocks']} blocks. CPU {c.before['pinned_cpu']} of a {c.before['cpu_model']}. {p['scope'].capitalize()}.", "",
             f"**{s['declared_regime']}: {s['verdict']}** against a cycle ratio of {p['target_ratio']}.", ""]
    for regime, r in s["regimes"].items():
        x = r["cycles_vs_B2"]
        lines += [f"## {regime}", "", f"Cycles of {r['layout']} over B2: {x['ratio']:.3f} ({x['ci95'][0]:.3f}–{x['ci95'][1]:.3f})", "", f"| Event | B2 | {r['layout']} |", "|---|---:|---:|",
                  *(f"| {e} | {show(r['per_mutation']['B2'][e])} | {show(r['per_mutation'][r['layout']][e])} |" for e in events), ""]
    return "\n".join([*lines, "Counters show what happened together with a difference in time, not its cause. task-clock is in milliseconds.", ""])
