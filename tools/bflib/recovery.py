"""P09: recovery under declared faults, judged independently, and the comparison of pause policies."""

from __future__ import annotations

import json
import random
import tempfile
import time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

from reference.recovery import POLICIES, STRATEGIES, judge

from .common import ARTIFACTS, BUILD, BfError, evidence, jobs, run
from .testing import build, ctest

# {s} is a message sequence drawn from the seed. `causes` must all appear in the faulted partition's
# transitions; `snapshots` is how many restored it.
SCENARIOS: dict[str, dict] = {
    "clean": {"faults": [], "causes": [], "snapshots": 0, "quiet": True},
    "one-line-loss": {"faults": ["lose:0:a:{s}:40"], "causes": ["gap"], "snapshots": 0, "unaided": True},
    "late-other-line": {"faults": ["lose:0:a:{s}:3", "delay:0:b:{s}:3:200000"], "causes": ["gap"], "snapshots": 0, "unaided": True},
    "both-lines-lose": {"faults": ["lose:0:ab:{s}:5"], "causes": ["gap"], "snapshots": 0},
    "two-holes": {"faults": ["lose:0:ab:{s}:2", "lose:0:ab:{s2}:30"], "causes": ["gap"], "snapshots": 0},
    "first-request-lost": {"faults": ["lose:0:ab:{s}:1", "dropreq:0:1"], "causes": ["retransmit_timeout"], "snapshots": 0},
    "server-silent": {"faults": ["lose:0:ab:{s}:1", "dropreq:0:9"], "causes": ["retransmit_timeout", "snapshot_applied"], "snapshots": 1},
    "replies-too-late": {"faults": ["lose:0:ab:{s}:1", "slowreq:0:2500000"], "causes": ["retransmit_timeout", "snapshot_applied"], "snapshots": 1, "obsolete": True},
    "original-after-snapshot": {"faults": ["lose:0:a:{s}:1", "delay:0:b:{s}:1:9000000", "dropreq:0:9"], "causes": ["snapshot_applied"], "snapshots": 1},
    "conflicting-copy": {"faults": ["bogus:0:a:{s}"], "causes": ["book_rejected", "snapshot_applied"], "snapshots": 1},
    "conflict-on-slow-line": {"faults": ["bogus:0:b:{s}"], "causes": ["conflicting_copies", "snapshot_applied"], "snapshots": 1},
    "impossible-message": {"faults": ["bogus:0:ab:{s}"], "causes": ["book_rejected", "snapshot_applied"], "snapshots": 1},
    "both-lines-silent": {"faults": ["mute:0:ab:9000000:16000000"], "causes": ["silence", "gap"], "snapshots": 0},
    "outage-beyond-window": {"faults": ["mute:0:ab:8000000:18000000"], "causes": ["silence", "window_exceeded", "snapshot_applied"], "snapshots": 1},
    "session-restart": {"faults": ["restart:0:{s}"], "causes": ["unknown_session", "session_started"], "snapshots": 0},
    "restart-with-old-packets": {"faults": ["delay:0:b:{old}:20:900000", "restart:0:{s}"], "causes": ["unknown_session", "session_started"], "snapshots": 0, "retired": True},
    "snapshot-damaged": {"faults": ["bogus:0:ab:{s}", "badsnap:0:MODE:1"], "causes": ["book_rejected", "snapshot_timeout", "snapshot_applied"], "snapshots": 1},
    "tail-lost": {"faults": ["lose:0:ab:{tail}:60"], "causes": ["gap"], "snapshots": 0},
    "other-partition": {"faults": ["lose:1:ab:{s}:4"], "causes": ["gap"], "snapshots": 0, "partition": 1},
}
REFUSED = {"crc": "bad_checksum", "stale": "too_old", "session": "wrong_session", "aggregate": "aggregate_only"}
EVENTS = 6000


def traces(seed: int) -> list[Path]:
    from .data import generate

    return [generate("instrument", 100 * seed + i, EVENTS, "lab")[0] for i in range(3)]


def arguments(name: str, seed: int, mode: str = "crc") -> tuple[list[str], str]:
    """Command-line options of a scenario, and its faults as text."""
    rng = random.Random(f"{name}/{seed}")
    s = rng.randrange(3500, 4500)
    total = 2 * (EVENTS + 200) + 4
    faults = [f.format(s=s, s2=s + 200, old=s - 25, tail=total - 40).replace("MODE", mode) for f in SCENARIOS[name]["faults"]]
    return ["--seed", str(seed), *(x for f in faults for x in ("--fault", f))], " ".join(faults)


def _simulate(name: str, seed: int, mode: str = "crc") -> tuple[dict, dict, str]:
    options, faults = arguments(name, seed, mode)
    with tempfile.NamedTemporaryFile("r", suffix=".jsonl", dir=ARTIFACTS) as log:
        out = run([BUILD / "release/bf_recoverylab", *traces(seed), *options, "--log", log.name],
                  capture=True, timeout=60).stdout
        verdict = judge(log)
    return json.loads(out), verdict, faults


def _problems(name: str, r: dict, verdict: dict, mode: str) -> list[str]:
    case, out = SCENARIOS[name], []
    p = r["partitions"][case.get("partition", 0)]
    other = r["partitions"][1 - case.get("partition", 0)]
    expect = lambda ok, what: ok or out.append(what)
    seen = [t["cause"] for t in p["transitions"]]
    expect(verdict["unsafe_count"] == 0, f"unsafe: {verdict['unsafe'][:2]}")
    expect(all(x["state_matches_truth"] for x in r["partitions"]), "a book differs from the published state at its cursor")
    expect(p["state"] == other["state"] == "STOPPED", f"ended {p['state']} and {other['state']}")
    expect(p["next"] == p["published"] + 1, "the session was not applied completely")
    expect(p["snapshots_applied"] == case["snapshots"], f"{p['snapshots_applied']} snapshots applied")
    expect(all(c in seen for c in case["causes"]), f"causes {seen}")
    expect(not case.get("quiet") or seen == ["first_frame", "complete", "session_ended"], f"unexpected transitions {seen}")
    expect([t["cause"] for t in other["transitions"]] == ["first_frame", "complete", "session_ended"], "the healthy partition was disturbed")
    expect(not case.get("unaided") or p["retransmits_requested"] == 0, "asked for help the other line made unnecessary")
    expect(not case.get("obsolete") or p["obsolete_replies"] > 0, "no obsolete reply was refused")
    expect(not case.get("retired") or p["retired_session_frames"] > 0, "no packet of the old session was refused")
    if name == "snapshot-damaged":
        expect(p["snapshots_refused"] == {REFUSED[mode]: 1}, f"refused {p['snapshots_refused']}")
    for x in r["partitions"]:
        generations = [t["generation"] for t in x["transitions"]]
        expect(generations == list(range(1, len(generations) + 1)), "generations are not increasing")
    return out


def _incidents(p: dict, published: dict[str, list[int]]) -> list[dict]:
    """Splits transitions into uncertain periods. Detection counts from the publication of the first missing message."""
    out, open_ = [], None
    session = next(iter(published))
    for t in p["transitions"]:
        if t["cause"] == "session_started":
            session = list(published)[1]
        if t["from"] == "READY" and t["to"] != "STOPPED":
            times = published[session]
            lag = t["at_ns"] - times[t["next"] - 1] if t["cause"] != "unknown_session" and t["next"] <= len(times) else None
            open_ = {"cause": t["cause"], "detected_ns": t["at_ns"], "detection_lag_ns": lag, "steps": []}
        if open_ and t["to"] in ("REPAIRING", "REBUILDING"):
            open_["steps"].append(t["to"].lower())
        if open_ and t["to"] == "READY":
            out.append(open_ | {"uncertain_ns": t["at_ns"] - open_["detected_ns"], "resolved_by": t["cause"]})
            open_ = None
    return out + ([open_ | {"uncertain_ns": None, "resolved_by": None}] if open_ else [])


def _case(job: tuple[str, int, str]) -> dict:
    name, seed, mode = job
    r, verdict, faults = _simulate(name, seed, mode)
    p = r["partitions"][SCENARIOS[name].get("partition", 0)]
    return {"scenario": name, "seed": seed, "mode": mode, "faults": faults, "problems": _problems(name, r, verdict, mode),
            "evaluations": verdict["evaluations"], "allowed": verdict["allowed"], "sent": verdict["sent"], "unsafe": verdict["unsafe_count"],
            "wrong_history": verdict["wrong_history"], "gateway": r["gateway"], "peak_behind": p["peak_behind"],
            "requests": [p["retransmits_requested"], p["snapshots_requested"]], "incidents": _incidents(p, verdict["published"][SCENARIOS[name].get("partition", 0)]),
            "blocked_ns": {policy: {s: x["blocked_ns"] for s, x in per.items()} for policy, per in r["policies"].items()},
            "accounted_ns": r["account_to_ns"] - r["account_from_ns"]}


def _run(names: list[str], seeds: int) -> list[dict]:
    build("release")
    ARTIFACTS.mkdir(parents=True, exist_ok=True)
    for seed in range(1, seeds + 1):
        traces(seed)  # generated once, before the cases share them
    work = [(n, s, m) for n in names for s in range(1, seeds + 1) for m in (REFUSED if n == "snapshot-damaged" else ("crc",))]
    with ProcessPoolExecutor(jobs()) as pool:
        results = list(pool.map(_case, work))
    if bad := [r for r in results if r["problems"]]:
        raise BfError("\n".join(f"{r['scenario']}/{r['mode']}/seed {r['seed']} [{r['faults']}]: {r['problems']}" for r in bad[:8]))
    return results


def _native() -> dict:
    """Time to READY once the last missing bytes are in memory. Server and network waits are not in it."""
    from .bench import bench_cpu, machine
    from .data import generate

    traces = {"gap": generate("balanced", 73, 2_400_000)[0], "snapshot": generate("rebuild", 73, 1000, "lab")[0]}
    with machine(exclusive=True):
        cpu = str(bench_cpu())
        out = {mode: json.loads(run(["taskset", "-c", cpu, BUILD / "release/bf_recoverybench", trace, mode], capture=True).stdout) for mode, trace in traces.items()}
    targets = {"gap": 1_000_000, "snapshot": 500_000_000}
    for mode, r in out.items():
        r |= {"target_p99_ns": targets[mode], "result": "MET" if r["ns"]["p99"] <= targets[mode] else "MISSED"}
        print(f"native {mode}: p50 {r['ns']['p50'] / 1000:.1f} us, p99 {r['ns']['p99'] / 1000:.1f} us, max {r['ns']['max'] / 1000:.1f} us over {r['trials']} trials, target {r['result']}")
    return out


def recovery(seeds: int = 3) -> dict:
    started = time.time()
    unit = ctest("debug", "^unit_(recovery|merger)$")
    results = _run(list(SCENARIOS), seeds)
    native = _native()
    report = {"unit": unit, "scenarios": len(SCENARIOS), "runs": len(results), "evaluations": sum(r["evaluations"] for r in results), "allowed": sum(r["allowed"] for r in results),
              "unsafe_allows": sum(r["unsafe"] for r in results), "native": native, "results": results}
    evidence("P09", "recovery", report, started)
    for name in SCENARIOS:
        rs = [r for r in results if r["scenario"] == name]
        waits = [i["uncertain_ns"] / 1e6 for r in rs for i in r["incidents"] if i["uncertain_ns"] is not None]
        print(f"{name:<26}{len(rs)} runs  uncertain {f'{min(waits):.2f} to {max(waits):.2f} ms' if waits else 'never'}")
    print(f"recovery: {report['runs']} runs, {report['evaluations']} evaluations, {report['allowed']} allowed, {report['unsafe_allows']} unsafe")
    return report


def compare_pause(seeds: int = 5) -> dict:
    """The same faults under every policy. Availability counts only for policies whose answers were right."""
    started = time.time()
    names = ["late-other-line", "both-lines-lose", "server-silent", "other-partition"]
    results = _run(names, seeds)
    table = []
    for name in names:
        rs = [r for r in results if r["scenario"] == name]
        for policy in POLICIES:
            blocked = {s: sum(sum(r["blocked_ns"][policy][s].values()) for r in rs) / len(rs) / 1e6 for s in STRATEGIES}
            table.append({"scenario": name, "policy": policy, "runs": len(rs), "blocked_ms": {s: round(v, 3) for s, v in blocked.items()},
                          "blocked_strategy_ms": round(sum(blocked.values()), 3), "wrong_history_allows": sum(r["wrong_history"][policy] for r in rs)})
    report = {"strategies": STRATEGIES, "window_ms": 2, "table": table, "results": results}
    evidence("P09", "compare-pause", report, started)
    print(f"{'scenario':<18}{'policy':<20}{'strategy-ms blocked':>20}{'allowed on wrong history':>26}")
    for row in table:
        print(f"{row['scenario']:<18}{row['policy']:<20}{row['blocked_strategy_ms']:>20.2f}{row['wrong_history_allows']:>26}")
    return report
