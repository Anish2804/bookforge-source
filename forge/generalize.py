"""Choosing a layout for a kind of session nobody has measured, under generalization-v1."""

from __future__ import annotations

import hashlib
import json
import math
import random
import statistics
import time
from typing import Callable

from bflib.bench import environment, machine, paired_ratio
from bflib.common import ROOT, BfError, evidence, git, run, source_identity, write_json
from bflib.data import DATA, generate

from . import draw, registry
from .builder import build
from .search import LAYOUTS, Racer, _prepare, budget, profile, session, splits, time_of, valid_layouts
from .select import BASELINE_RUNS, METRICS, _choose, baselines_within, digest_of, geomean
from .select import FROZEN as PREVIOUS

TIMES = ROOT / "evidence/P07/development-times.json"
FROZEN = ROOT / "evidence/P07/generalization-rule.json"
RESULT = ROOT / "evidence/P07/generalization.json"
STOCK = "B2"
GROWING = ("direct", "paged")  # id tables sized by the id span; a hash table is sized by the order capacity
REACH = 512 << 20  # development measures what two books of this size allow, beyond the budget of the regime itself


def protocol() -> dict:
    return json.loads(draw.PROTOCOL.read_text())


def development_sessions(p: dict) -> dict[str, dict]:
    """Every regime that tuning may see: where it is defined, the two seeds to time."""
    d, old = p["development"], splits()
    out = {r: {"directory": draw.DIRECTORY, "seeds": d["seeds"]} for r in draw.groups(p)["development"]}
    return out | {r: {"directory": "workloads", "seeds": old["validation"]["seeds"]} for r in old["train"]["regimes"]}


def develop(only: str | None = None) -> dict:
    """Times every layout that fits the machine on every development regime. The race's rules for drift apply."""
    started, p = time.time(), protocol()
    events, layouts = p["selector_input"]["observation_events"], valid_layouts("level3")
    build(layouts)
    racer, out = Racer("development"), {}
    todo = {r: s for r, s in development_sessions(p).items() if only in (None, r)}
    _prepare([(r, seed, events, s["directory"]) for r, s in todo.items() for seed in s["seeds"]])
    for regime, s in todo.items():
        t0, times = time.time(), {o: {} for o in METRICS}
        limits = [session(profile(regime, seed, events, s["directory"])) for seed in s["seeds"]]
        fit = [x for x in layouts if all(x.eligibility(c, REACH) is None for c in limits)]
        for k, seed in enumerate(s["seeds"]):
            data, stage = (regime, seed, events, s["directory"]), f"develop/{k}"

            def measure(offset: int) -> dict:
                rng = random.Random(f"{p['measurement']['order_seed']}/{regime}/{k}/{offset}")
                got = racer.round(fit, data, 2, offset, stage, rng)
                for label, (code, variant) in BASELINE_RUNS.items():
                    got[label] = racer.screen(code, [variant], data, 2, offset, stage)[variant]
                return got

            with machine(exclusive=True):
                for i, v in racer.settled(stage, regime, measure).items():
                    for objective, metric in METRICS.items():
                        times[objective].setdefault(i, []).append(round(metric(v), 2))
        out[regime] = {"declared": max(limits, key=lambda c: c["id_span"]), "budget": budget(regime, s["directory"]),
                       "times": times}
        print(f"develop {regime}: {len(fit)} layouts in {time.time() - t0:.0f} s", flush=True)
    if only is None:
        TIMES.write_text(json.dumps({"protocol": p["name"], "regimes": {r: {"declared": e["declared"], "budget": e["budget"], "times": e["times"]} for r, e in out.items()}}, separators=(",", ":")) + "\n")
        evidence("P07", "development", {"regimes": len(out), "drift": racer.drift_report(15), "runs": {"executed": racer.journal.runs, "reused": racer.journal.hits}}, started)
    return out


def rank(regimes: dict[str, dict]) -> dict:
    """The rule. It needs no more than a session's declared limits.

    Layouts are ordered by their mean time against the stock B2, which every regime has, so a layout is not
    punished for the regimes it did not fit. An id table that grows with the id span is trusted only up to the
    largest size at which its best layout still beat B2 in every smaller case too: past the last-level cache the
    advantage turns around, and nothing beyond the largest table tried is known at all.
    """
    log_ratio: dict[str, dict[str, float]] = {}
    for r, e in regimes.items():
        stock = geomean(e[STOCK])
        for i, v in e.items():
            if i in LAYOUTS:
                log_ratio.setdefault(i, {})[r] = math.log(geomean(v) / stock)
    order, reach = [], {}
    for kind in registry.AXES["ids"]:
        members = {i: v for i, v in log_ratio.items() if LAYOUTS[i].policy["ids"] == kind}
        if not members:
            continue
        often = 0.75 * max(map(len, members.values()))  # a mean over a few regimes says little
        means = sorted((statistics.fmean(v.values()), i) for i, v in members.items() if len(v) >= often)
        order += means
        if kind in GROWING:
            reach[kind] = means[0][1]
    return {"order": [[i, round(math.exp(m), 4)] for m, i in sorted(order)], "reach": reach, "log_ratio": log_ratio}


def fit(development: dict) -> dict:
    rules = {}
    for objective in METRICS:
        found = rank({r: e["times"][objective] for r, e in development.items()})
        limits = {}
        for kind, best in found["reach"].items():
            limits[kind] = 0
            for size, value in sorted((id_table(best, development[r]["declared"]), v) for r, v in found["log_ratio"][best].items()):
                if value > 0:
                    break
                limits[kind] = size
        rules[objective] = {"order": found["order"], "largest_id_table": limits}
    return rules


def id_table(layout: str, declared: dict) -> int:
    return registry.component_bytes(LAYOUTS[layout].cpp, declared)["ids"]


def answer(rule: dict, sessions: list[dict], limit: int, b2_fits: bool) -> str | None:
    """The first trusted layout that fits, or the hand-written book when none is expected to beat it."""
    for i, expected in rule["order"]:
        most = rule["largest_id_table"].get(LAYOUTS[i].policy["ids"], math.inf)
        if all(LAYOUTS[i].eligibility(c, limit) is None and id_table(i, c) <= most for c in sessions):
            return STOCK if expected > 1 and b2_fits else i
    return STOCK if b2_fits else None


def freeze() -> dict:
    p, development = protocol(), json.loads(TIMES.read_text())["regimes"]
    rules = fit(development)
    record = {"protocol": p["name"], "rules": rules, "rules_sha256": digest_of(rules), "development_sha256": hashlib.sha256(TIMES.read_bytes()).hexdigest()}
    if FROZEN.exists():
        old = json.loads(FROZEN.read_text())
        same = old["rules_sha256"] == record["rules_sha256"]
        if same or RESULT.exists():
            print(f"freeze: rule {old['rules_sha256'][:12]} " + ("confirmed" if same else f"is already evaluated and stands; the current timings would give {record['rules_sha256'][:12]}"))
            return old
    touched = sorted(f.name for r, s, _ in holdout_sessions(p) for f in DATA.glob(f"{r}-s{s}-*"))
    if touched:
        raise BfError(f"holdout sessions exist before the freeze: {touched[:3]}")
    record |= {"frozen_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()), "source": source_identity(), "holdout_sessions_present": 0}
    write_json(FROZEN, record)
    print(f"freeze: rule {record['rules_sha256'][:12]} written. Commit it before evaluating.")
    return record


def holdout_sessions(p: dict) -> list[tuple[str, int, str]]:
    h, of = p["holdout"], draw.groups(p)
    named = [(r, draw.DIRECTORY) for g in ("within", "beyond") for r in of[g]] + [(r, "workloads") for r in h["known"]]
    return [(r, seed, d) for r, d in named for seed in (*h["seeds"], h["observation_seed"])]


def evaluate() -> dict:
    p = protocol()
    frozen = json.loads(FROZEN.read_text()) if FROZEN.exists() else None
    if frozen is None or digest_of(frozen["rules"]) != frozen["rules_sha256"]:
        raise BfError("no intact frozen rule")
    if RESULT.exists() and (done := json.loads(RESULT.read_text()))["rules_sha256"] == frozen["rules_sha256"]:
        print(f"evaluate: rule {frozen['rules_sha256'][:12]} was already evaluated; result stands\n{_table(done)}")
        return done
    committed = run(["git", "show", f"HEAD:{FROZEN.relative_to(ROOT)}"], capture=True, check=False)
    if committed.returncode != 0 or json.loads(committed.stdout)["rules_sha256"] != frozen["rules_sha256"]:
        raise BfError("commit the frozen rule first, so history shows it predates the evaluation")

    started, m, seeds = time.time(), p["measurement"], p["holdout"]["seeds"]
    layouts = valid_layouts("level3")
    build(layouts)
    before = json.loads(PREVIOUS.read_text())["selection"]["objectives"]
    group_of = {r: g for g in ("within", "beyond") for r in draw.groups(p)[g]} | {r: "known" for r in p["holdout"]["known"]}
    where = {r: d for r, _, d in holdout_sessions(p)}
    screened = p["selector_input"]["observation_events"]
    _prepare([(r, s, m["events"], d) for r, d in where.items() for s in seeds] + [(r, seeds[0], screened, d) for r, d in where.items()])
    racer, regimes = Racer("generalization"), {}
    for regime, group in group_of.items():
        t0, d = time.time(), where[regime]
        limit, sessions = budget(regime, d), [session(profile(regime, s, m["events"], d)) for s in seeds]
        fits = [b for b in baselines_within(generate(regime, seeds[0], m["events"], d)[0], limit)]
        picks = {o: answer(frozen["rules"][o], sessions, limit, STOCK in fits) for o in METRICS}
        earlier = {o: _choose({"by_regime": {}, "fallback": before[o]["fallback"]}, sessions, limit) for o in METRICS}
        rng = lambda stage: random.Random(f"{m['order_seed']}/{regime}/{stage}")
        eligible = [x for x in layouts if all(x.eligibility(c, limit) is None for c in sessions)]
        with machine(exclusive=True):
            look = racer.settled("screen", regime, lambda t: racer.round(eligible, (regime, seeds[0], screened, d), 1, t, "screen", rng(f"screen/{t}"))) if eligible else {}
            best = {o: min(look, key=lambda i: (metric(look[i]), i)) if look else None for o, metric in METRICS.items()}
            chosen = sorted({i for i in (*picks.values(), *earlier.values(), *best.values()) if i in LAYOUTS})
            trials: dict[str, list[dict]] = {s: [] for s in (*BASELINE_RUNS, *chosen)}
            for seed in seeds:
                stage = f"trials/{seed}"
                for s, v in racer.settled(stage, regime, lambda t: _trials(racer, list(trials), (regime, seed, m["events"], d), m["blocks_per_seed"], t, stage, rng)).items():
                    trials[s] += v
        regimes[regime] = {"group": group, "budget_mib": limit >> 20, "eligible_layouts": len(eligible), "baselines_that_fit": fits,
                           "objectives": {o: _judge({s: [metric(v) for v in vs] for s, vs in trials.items()}, fits, picks[o], earlier[o], best[o]) for o, metric in METRICS.items()}}
        print(f"holdout {regime} ({time.time() - t0:.0f} s): " + "; ".join(f"{o} {e['answer']} {e['vs_strongest']['ratio'] if e['answer'] else '-'}" for o, e in regimes[regime]["objectives"].items()), flush=True)
    report = {"rules_sha256": frozen["rules_sha256"], "frozen_utc": frozen["frozen_utc"], "frozen_commit": git("log", "-1", "--format=%H", "--", str(FROZEN)), "protocol": p,
              "regimes": regimes, "targets": {o: verdicts({r: e | e["objectives"][o] for r, e in regimes.items()}) for o in METRICS}, "drift": racer.drift_report(15), "environment": environment(),
              "runs": {"executed": racer.journal.runs, "reused": racer.journal.hits}}
    evidence("P07", "generalization", report, started)
    print(_table(report))
    return report


def _trials(racer: Racer, subjects: list[str], data: tuple, blocks: int, offset: int, stage: str, rng: Callable[[str], random.Random]) -> dict[str, list[dict]]:
    out: dict[str, list[dict]] = {s: [] for s in subjects}
    for block in range(blocks):
        for s in rng(f"{stage}/{offset}/{block}").sample(subjects, len(subjects)):
            code, variant = BASELINE_RUNS[s] if s in BASELINE_RUNS else (LAYOUTS[s].code_key, f"{LAYOUTS[s].policy['pages']}:{LAYOUTS[s].policy['prefetch']}")
            v = racer.screen(code, [variant], data, 1, offset + block, stage)[variant]
            out[s].append(v)
            if s == STOCK:
                racer.drift.setdefault(f"{stage}/{data[0]}", []).append(time_of(v))
    return out


def _judge(series: dict[str, list[float]], fits: list[str], pick: str | None, earlier: str | None, best: str | None) -> dict:
    strongest = min(fits, key=lambda b: geomean(series[b])) if fits else None
    against = lambda other: paired_ratio(series[pick], series[other]) if pick and other else None
    reference = STOCK if STOCK in fits else strongest
    return {"answer": pick, "strongest_baseline": strongest, "vs_strongest": against(strongest), "reference": reference, "vs_reference": against(reference),
            "earlier_answer": earlier, "vs_earlier": against(earlier), "hindsight_best": best, "vs_best": against(best),
            "median_ns": {s: round(statistics.median(v), 1) for s, v in series.items()}}


def verdicts(regimes: dict[str, dict]) -> dict:
    """The four targets of the protocol for one objective. A regime without an answer fails the first."""
    ratios = lambda key, groups: [e[key]["ratio"] for e in regimes.values() if e["group"] in groups and e[key]]
    over = lambda values: paired_ratio(values, [1.0] * len(values))
    unsafe = sorted(r for r, e in regimes.items() if e["answer"] is None or (e["vs_reference"] and e["vs_reference"]["ci95"][0] > 1.05))
    useful, better = over(ratios("vs_strongest", ("within",))), over(ratios("vs_earlier", ("beyond", "known")))
    regret = [100 * (x - 1) for x in ratios("vs_best", ("within", "beyond", "known"))]
    met = lambda ok: "MET" if ok else "MISSED"
    return {"safe": {"unsafe_regimes": unsafe, "verdict": met(not unsafe)}, "useful": useful | {"verdict": met(useful["ci95"][1] < 1)},
            "better_than_before": better | {"without_an_earlier_answer": sorted(r for r, e in regimes.items() if e["group"] != "within" and e["earlier_answer"] is None), "verdict": met(better["ci95"][1] < 1)},
            "regret": {"median_percent": round(statistics.median(regret), 2), "max_percent": round(max(regret), 2), "verdict": met(statistics.median(regret) <= 5)}}


def _table(report: dict) -> str:
    ci = lambda r: f"{r['ratio']:.3f} ({r['ci95'][0]:.3f}–{r['ci95'][1]:.3f})" if r else ""
    lines = ["| Regime | Group | Objective | Answer | Against the strongest baseline | Against the earlier answer | Against the hindsight best |", "|---|---|---|---|---|---|---|"]
    lines += [f"| {r} | {e['group']} | {o} | {x['answer']} | {ci(x['vs_strongest'])} {x['strongest_baseline']} | {ci(x['vs_earlier'])} {x['earlier_answer']} | {ci(x['vs_best'])} {x['hindsight_best']} |"
              for r, e in report["regimes"].items() for o, x in e["objectives"].items()]
    return "\n".join([*lines, "", json.dumps(report["targets"], indent=1)])
