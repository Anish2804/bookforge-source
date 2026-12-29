"""P07: freeze a selection from validation evidence, then evaluate it once on held-out sessions."""

from __future__ import annotations

import hashlib
import json
import math
import random
import statistics
import time
from pathlib import Path

from bflib.bench import environment, machine, paired_ratio
from bflib.common import ROOT, BfError, evidence, git, run, source_identity, write_json
from bflib.data import generate

from . import registry
from .builder import BASELINES, binary, build
from .search import B2_VARIANTS, LAYOUTS, WORK, Racer, _prepare, budget, p99_of, profile, session, splits, time_of

FROZEN = ROOT / "evidence/P07/frozen.json"
RESULT = ROOT / "evidence/P07/holdout.json"
# Label -> (binary, run-time variant). B2 gets every option the candidates get.
BASELINE_RUNS = {"B0": ("B0", "ordinary:none"), "B1": ("B1", "ordinary:none"), "B2": ("B2", "ordinary:none")} | {
    f"B2/{v}": ("B2", v) for v in B2_VARIANTS if v != "ordinary:none"}
METRICS = {"throughput": time_of, "p99": p99_of}
geomean = lambda v: math.exp(statistics.fmean(map(math.log, v)))


def digest_of(selection: dict) -> str:
    return hashlib.sha256(json.dumps(selection, sort_keys=True).encode()).hexdigest()


def pareto(points: dict[str, list[float]]) -> list[str]:
    """Layouts not beaten or equalled on every axis by another. All axes are minimized."""
    dominated = lambda i: any(all(a <= b for a, b in zip(points[j], points[i])) and points[j] != points[i] for j in points if j != i)
    return sorted((i for i in points if not dominated(i)), key=lambda i: points[i])


def freeze() -> dict:
    """Uses validation evidence only. Re-running on the same race is a no-op; it never retunes."""
    path = WORK / "race.json"
    if not path.exists():
        raise BfError("no completed race to freeze")
    race = json.loads(path.read_text())
    screens = {r: e["screen"]["level3"] for r, e in race["regimes"].items()}
    column = {"throughput": 0, "p99": 1}
    everywhere = set.intersection(*(set(s) for s in screens.values()))
    selection: dict = {"schema": "bf.frozen.v1", "race_sha256": hashlib.sha256(path.read_bytes()).hexdigest(), "objectives": {}, "subset": {}}
    eight = {x.id for x in registry.initial_eight(list(LAYOUTS.values()))}
    for objective, k in column.items():
        # Relative to each regime's best, so no single slow regime dominates the fallback order.
        score = {i: geomean([screens[r][i][k] / min(v[k] for v in screens[r].values()) for r in screens]) for i in everywhere}
        order = sorted(score, key=lambda i: (score[i], i))
        selection["objectives"][objective] = {"by_regime": {r: e["selected"][objective]["winner"] for r, e in race["regimes"].items()},
                                              "fallback": order[:40], "fallback_mean_slowdown": {i: round(score[i], 3) for i in order[:5]}}
        among = lambda s: sorted((i for i in s if i in eight), key=lambda i: (s[i][k], i))
        selection["subset"][objective] = {"by_regime": {r: among(s)[0] for r, s in screens.items()},
                                          "fallback": [i for i in order if i in eight] + sorted(eight - everywhere)}
    record = {"selection": selection, "selection_sha256": digest_of(selection)}
    if FROZEN.exists():
        old = json.loads(FROZEN.read_text())
        if old["selection_sha256"] == record["selection_sha256"]:
            print(f"freeze: identity confirmed, selection {old['selection_sha256'][:12]} unchanged")
            return old
        if RESULT.exists():
            # Replacing it would be tuning on the holdout. A new selection needs fresh holdout seeds.
            print(f"freeze: selection {old['selection_sha256'][:12]} is already evaluated and stands; "
                  f"the current race would pick {record['selection_sha256'][:12]}")
            return old
    record |= {"frozen_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()), "source": source_identity(),
               "pareto": {r: [{"layout": i, "ns_per_event": s[i][0], "p99_ns": s[i][1], "p99.9_ns": s[i][3], "book_bytes": s[i][2]}
                              for i in pareto({i: [v[0], v[1], v[3], v[2]] for i, v in s.items()})] for r, s in screens.items()},
               "policies": {i: LAYOUTS[i].policy for o in selection["objectives"].values() for i in [*o["by_regime"].values(), o["fallback"][0]]}}
    write_json(FROZEN, record)
    print(f"freeze: {record['selection_sha256'][:12]} written. Commit it before evaluating.")
    return record


def _choose(rule: dict, sessions: list[dict], limit: int, regime: str | None = None) -> str | None:
    if regime in rule["by_regime"]:
        return rule["by_regime"][regime]
    fits = lambda i: all(LAYOUTS[i].eligibility(s, limit) is None for s in sessions)
    return next((i for i in rule["fallback"] if fits(i)), None)


def baselines_within(trace: Path, limit: int) -> list[str]:
    """Baselines of which two fit the memory budget."""
    need = {b: json.loads(run([binary(b), "describe", trace], capture=True).stdout)["required_bytes"] for b in BASELINES}
    page = lambda b: 2 << 20 if BASELINE_RUNS[b][1].startswith("huge") else 4096
    return [b for b in BASELINE_RUNS if 2 * (-(-need[BASELINE_RUNS[b][0]] // page(b)) * page(b)) <= limit]


def evaluate(split: str) -> dict:
    if split != "holdout":
        raise BfError("evaluation runs on the holdout split only", 2)
    record = json.loads(FROZEN.read_text()) if FROZEN.exists() else None
    if record is None or digest_of(record["selection"]) != record["selection_sha256"]:
        raise BfError("no intact frozen selection")
    if RESULT.exists() and (done := json.loads(RESULT.read_text()))["selection_sha256"] == record["selection_sha256"]:
        print(f"evaluate: selection {record['selection_sha256'][:12]} was already evaluated; result stands")
        print(_table(done["regimes"]))
        return done
    committed = run(["git", "show", f"HEAD:{FROZEN.relative_to(ROOT)}"], capture=True, check=False)
    if committed.returncode != 0 or json.loads(committed.stdout)["selection_sha256"] != record["selection_sha256"]:
        raise BfError("commit the frozen selection first, so history shows it predates the evaluation")

    started, rules = time.time(), json.loads((ROOT / "configs/protocols/holdout-v1.json").read_text())
    selection, spec = record["selection"], splits()["holdout"]
    build([x for x in LAYOUTS.values() if not x.rejection])
    _prepare([(r, s, rules["events"]) for r in spec["regimes"] for s in spec["seeds"]])
    racer, regimes = Racer("holdout"), {}
    for regime in spec["regimes"]:
        data = [(regime, seed, rules["events"]) for seed in spec["seeds"]]
        sessions, limit = [session(profile(*d)) for d in data], budget(regime)
        picks = {o: _choose(selection["objectives"][o], sessions, limit, regime) for o in METRICS}
        fallback = {o: _choose({"by_regime": {}, "fallback": selection["objectives"][o]["fallback"]}, sessions, limit) for o in METRICS}
        eligible = baselines_within(generate(*data[0])[0], limit)
        chosen = sorted({i for i in [*picks.values(), *fallback.values()] if i})
        rng, trials = random.Random(f"{rules['order_seed']}/{regime}"), {s: [] for s in [*BASELINE_RUNS, *chosen]}
        with machine(exclusive=True):
            for block in range(rules["blocks_per_seed"]):
                for d in data:
                    subjects = list(trials)
                    rng.shuffle(subjects)
                    for s in subjects:
                        code, variant = BASELINE_RUNS[s] if s in BASELINE_RUNS else (LAYOUTS[s].code_key, f"{LAYOUTS[s].policy['pages']}:{LAYOUTS[s].policy['prefetch']}")
                        trials[s].append(racer.screen(code, [variant], d, 1, block, "holdout")[variant])
            subset = [x for x in registry.initial_eight(list(LAYOUTS.values())) if all(x.eligibility(s, limit) is None for s in sessions)]
            exhaustive: dict[str, list[dict]] = {x.id: [] for x in subset}
            for block in range(rules["subset_blocks_per_seed"]):
                for d in data:
                    for i, v in racer.round(subset, d, 1, block, "subset", rng).items():
                        exhaustive[i].append(v)
        entry = {"seen_in_validation": regime in selection["objectives"]["throughput"]["by_regime"], "trials": len(trials["B0"]),
                 "baseline_eligible": {b: b in eligible for b in BASELINE_RUNS}, "median": {}, "objectives": {}}
        for s, vs in trials.items():
            entry["median"][s] = {"ns_per_event": round(statistics.median(map(time_of, vs)), 2), "p99_ns": round(statistics.median(map(p99_of, vs)), 1),
                                  "p99.9_ns": round(statistics.median(v["p99.9"] for v in vs), 1), "book_bytes": vs[0]["book_bytes"]}
        for objective, metric in METRICS.items():
            pick, series = picks[objective], {s: [metric(v) for v in vs] for s, vs in trials.items()}
            if pick is None:
                entry["objectives"][objective] = {"selected": None, "verdict": "NO_ELIGIBLE_LAYOUT"}
                continue
            strongest = min(eligible, key=lambda b: geomean(series[b]))
            ratio = paired_ratio(series[pick], series[strongest])
            wanted = _choose(selection["subset"][objective], sessions, limit, regime)
            measured = {i: geomean([metric(v) for v in vs]) for i, vs in exhaustive.items()}
            entry["objectives"][objective] = {
                "selected": pick, "policy": LAYOUTS[pick].policy, "strongest_eligible_baseline": strongest, "ratio": ratio,
                "verdict": "FASTER" if ratio["ci95"][1] < 1 else "SLOWER" if ratio["ci95"][0] > 1 else "INCONCLUSIVE",
                "vs_B2_ignoring_budget": paired_ratio(series[pick], series["B2"]),
                "vs_fallback": paired_ratio(series[pick], series[fallback[objective]]) if fallback[objective] else None,
                "subset": {"selected": wanted, "best": min(measured, key=measured.get), "measured": {i: round(v, 2) for i, v in measured.items()},
                           "regret_percent": round(100 * (measured[wanted] / min(measured.values()) - 1), 2)} if wanted in measured else None}
        regimes[regime] = entry
        print(f"holdout {regime}: " + "; ".join(f"{o} {e['selected']} {e.get('ratio', {}).get('ratio')}x {e.get('strongest_eligible_baseline')} {e['verdict']}"
                                                for o, e in entry["objectives"].items()), flush=True)
    p99 = {r: e["objectives"]["p99"] for r, e in regimes.items()}
    regrets = {o: [e["objectives"][o]["subset"]["regret_percent"] for e in regimes.values() if e["objectives"][o].get("subset")] for o in METRICS}
    limit_ratio = 1 + rules["targets"]["within_percent_of_strongest_baseline_p99"] / 100
    special = rules["predeclared_improvement_regime"]
    findings = {
        "p99_within_5_percent_of_strongest_baseline": {r: e.get("ratio", {}).get("ratio", math.inf) <= limit_ratio for r, e in p99.items()},
        "predeclared_regime": {"regime": special, **{o: regimes[special]["objectives"][o].get("ratio") for o in METRICS}},
        "median_subset_regret_percent": {o: round(statistics.median(v), 2) for o, v in regrets.items()},
        "max_subset_regret_percent": {o: max(v) for o, v in regrets.items()}}
    report = {"selection_sha256": record["selection_sha256"], "frozen_utc": record["frozen_utc"], "frozen_commit": git("log", "-1", "--format=%H", "--", str(FROZEN)),
              "protocol": rules, "regimes": regimes, "findings": findings, "environment": environment(),
              "runs": {"executed": racer.journal.runs, "reused": racer.journal.hits}}
    evidence("P07", "holdout", report, started)
    print(_table(regimes))
    print(json.dumps(findings, indent=1))
    return report


def _table(regimes: dict) -> str:
    lines = ["| Held-out regime | Seen | Objective | Selected | Strongest eligible baseline | Time ratio (95% CI) | Verdict | Subset regret |", "|---|---|---|---|---|---|---|---:|"]
    for r, e in regimes.items():
        for o, x in e["objectives"].items():
            if x["selected"] is None:
                lines.append(f"| {r} | {'yes' if e['seen_in_validation'] else 'no'} | {o} | none eligible | | | {x['verdict']} | |")
                continue
            q, regret = x["ratio"], f"{x['subset']['regret_percent']}%" if x["subset"] else "n/a"
            lines.append(f"| {r} | {'yes' if e['seen_in_validation'] else 'no'} | {o} | {x['selected']} | {x['strongest_eligible_baseline']} | "
                         f"{q['ratio']:.3f} ({q['ci95'][0]:.3f}–{q['ci95'][1]:.3f}) | {x['verdict']} | {regret} |")
    return "\n".join(lines)
