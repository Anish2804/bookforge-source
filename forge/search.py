"""P06: training, resumable screening and racing under a frozen protocol."""

from __future__ import annotations

import hashlib
import json
import math
import os
import random
import statistics
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from typing import Any, Callable, Iterable

import numpy as np

from bflib.bench import bench_cpu, environment, machine, paired_ratio
from bflib.common import ARTIFACTS, BUILD, ROOT, BfError, evidence, jobs, run, write_json
from bflib.data import check_splits, generate

from . import model, registry
from .builder import binary, build, load_manifests
from .registry import Layout

LAYOUTS = {x.id: x for x in registry.enumerate_all()}
WORK = ARTIFACTS / "forge"
B2_VARIANTS = [f"{pages}:{prefetch}" for pages in ("ordinary", "huge") for prefetch in ("none", "next", "window")]


def protocol() -> dict:
    return json.loads((ROOT / "configs/protocols/race-v3.json").read_text())


def splits() -> dict:
    spec = json.loads((ROOT / "configs/splits.json").read_text())
    check_splits(spec)
    return spec["splits"]


def datasets(split: str, events: int, seed_index: int | None = None) -> list[tuple[str, int, int]]:
    s = splits()[split]
    seeds = s["seeds"] if seed_index is None else [s["seeds"][seed_index]]
    return [(regime, seed, events) for regime in s["regimes"] for seed in seeds]


def budget(regime: str, directory: str = "workloads") -> int:
    return json.loads((ROOT / "configs" / directory / f"{regime}.json").read_text())["memory_budget_mib"] << 20


def profile(regime: str, seed: int, events: int, directory: str = "workloads") -> dict:
    trace, meta = generate(regime, seed, events, directory)
    path = WORK / "profiles" / f"{meta['sha256'][:24]}.json"
    if not path.exists():
        write_json(path, json.loads(run([BUILD / "forge/bf_profile", trace], capture=True).stdout))
    return json.loads(path.read_text())


def session(p: dict) -> dict:
    return {"max_orders": p["max_orders"], "price_span": p["price_span"], "id_span": p["id_span"]}


class Journal:
    """Append-only results keyed by everything that could change them.

    A record is reused only under an identical key. The key includes a trial number, so a cached
    result can never be counted as a second trial. A torn final line from a killed run is dropped.
    """

    def __init__(self, path: Path):
        self.path = path
        self.done: dict[str, dict] = {}
        self.hits = self.runs = 0
        path.parent.mkdir(parents=True, exist_ok=True)
        if path.exists():
            raw = path.read_bytes()
            whole = raw[: raw.rfind(b"\n") + 1]
            for line in whole.splitlines():
                record = json.loads(line)
                self.done[record["key"]] = record["result"]
            if len(whole) != len(raw):
                with path.open("r+b") as f:
                    f.truncate(len(whole))

    @staticmethod
    def key(**parts: object) -> str:
        return hashlib.sha256(json.dumps(parts, sort_keys=True).encode()).hexdigest()

    def get(self, key: str, execute: Callable[[], dict]) -> dict:
        if key in self.done:
            self.hits += 1
            return self.done[key]
        result = execute()
        with self.path.open("a") as f:
            f.write(json.dumps({"key": key, "result": result}) + "\n")
            f.flush()
            os.fsync(f.fileno())
        self.done[key] = result
        self.runs += 1
        return result


class Racer:
    def __init__(self, name: str):
        self.manifests = load_manifests()
        self.journal = Journal(WORK / f"{name}.jsonl")
        self.scale = json.loads((ROOT / "evidence/P04/calibration.json").read_text())["ns_per_tick"][0]
        env = environment()
        # Conditions that change timing. The pinned core is recorded but may differ between sessions.
        self.env = {k: env[k] for k in ("cpu_model", "microcode", "kernel", "governor", "transparent_hugepage", "on_ac_power")}
        self.drift: dict[str, list[float]] = {}
        self.unsettled: list[dict] = []

    def screen(self, code: str, variants: list[str], data: tuple, reps: int, trial: int, stage: str) -> dict[str, dict]:
        trace, meta = generate(*data)
        key = Journal.key(stage=stage, trial=trial, binary=self.manifests[code]["binary_sha256"], variants=variants, dataset=meta["sha256"], reps=reps, env=self.env)

        def execute() -> dict:
            out = run([binary(code), "screen", trace, "--configs", ",".join(variants), "--reps", str(reps), "--cpu", str(bench_cpu()),
                       "--ns-per-tick", repr(self.scale)], capture=True, timeout=600)
            return json.loads(out.stdout)

        result = self.journal.get(key, execute)
        return {v["config"]: v for v in result["variants"]}

    def round(self, layouts: Iterable[Layout], data: tuple, reps: int, trial: int, stage: str, rng: random.Random, drift_every: int = 12) -> dict[str, dict]:
        """One randomized pass over the layouts, grouped by binary, with B2 interleaved as a drift check."""
        groups: dict[str, list[Layout]] = {}
        for x in layouts:
            groups.setdefault(x.code_key, []).append(x)
        order = sorted(groups)
        rng.shuffle(order)
        out = {}
        for i, code in enumerate(order):
            if i % drift_every == 0:
                b2 = self.screen("B2", ["ordinary:none"], data, reps, trial * 1000 + i // drift_every, stage + "/drift")["ordinary:none"]
                self.drift.setdefault(f"{stage}/{data[0]}", []).append(min(b2["ns_per_event"]))
            members = sorted(groups[code], key=lambda x: x.id)
            rng.shuffle(members)
            got = self.screen(code, [f"{x.policy['pages']}:{x.policy['prefetch']}" for x in members], data, reps, trial, stage)
            for x in members:
                v = got[f"{x.policy['pages']}:{x.policy['prefetch']}"]
                if v["allocations"]:
                    raise BfError(f"{x.id} allocated inside the timed region")
                if x.policy["pages"] == "huge" and v["huge_backed_bytes"] < v["book_bytes"]:
                    v = v | {"backing": "PARTIAL_HUGE"}  # a request is not proof of backing
                out[x.id] = v
        return out

    def settled(self, stage: str, regime: str, measure: Callable[[int], Any]) -> Any:
        """Repeats a stage while B2 says the machine was not steady. The argument offsets trial numbers.

        A resumed race meets its earlier discarded attempts in the journal. They are discarded again
        and reported, but only new measurements count against the limit.
        """
        rules, where = protocol(), f"{stage}/{regime}"
        attempt = fresh = 0
        while fresh < rules["drift_attempts"]:
            self.drift.pop(where, None)
            runs = self.journal.runs
            result = measure(attempt * 100)
            fresh += self.journal.runs > runs
            seen = self.drift.get(where, [])
            spread = 100 * (max(seen) / min(seen) - 1) if seen else 0.0
            if spread <= rules["drift_limit_percent"]:
                return result
            self.unsettled.append({"stage": where, "attempt": attempt + 1, "b2_spread_percent": round(spread, 1)})
            attempt += 1
            print(f"race {where}: B2 drifted {spread:.1f}%, measuring again", flush=True)
        raise BfError(f"{where}: the machine never settled within {rules['drift_limit_percent']}% drift; rerun when idle")

    def drift_report(self, limit: float) -> dict:
        spread = {k: round(100 * (max(v) / min(v) - 1), 1) for k, v in self.drift.items() if len(v) > 1}
        return {"b2_spread_percent": spread, "limit_percent": limit, "exceeded": sorted(k for k, v in spread.items() if v > limit),
                "discarded_attempts": self.unsettled}


time_of = lambda v: min(v["ns_per_event"])  # interference only ever adds time to a short pass
p99_of = lambda v: v["p99"]


def _prepare(items: list[tuple]) -> None:
    with ThreadPoolExecutor(jobs()) as pool:
        list(pool.map(lambda d: profile(*d), items))


def valid_layouts(league: str) -> list[Layout]:
    return [x for x in LAYOUTS.values() if not x.rejection and x.league == league]


def train(split: str) -> dict:
    if split != "train":
        raise BfError("training may only use the train split", 2)
    started = time.time()
    build(valid_layouts("level3") + valid_layouts("aggregate"))
    spec = protocol()["training_sample"]
    data = datasets("train", spec["events"])
    _prepare(data)
    racer, rng = Racer("train"), random.Random(spec["seed"])
    with machine(exclusive=True):
        primitives = json.loads(run([BUILD / "forge/bf_primitives", str(bench_cpu())], capture=True).stdout)
        rows, target, tags = [], [], []
        eligible = {d: [x for x in valid_layouts("level3") if x.eligibility(session(profile(*d)), budget(d[0])) is None] for d in data}
        for d in data:
            sample = rng.sample(eligible[d], min(spec["layouts"], len(eligible[d])))
            for layout, v in racer.round(sample, d, spec["reps"], 0, "train", rng).items():
                rows.append(model.features(LAYOUTS[layout], profile(*d), primitives))
                target.append(time_of(v))
                tags.append(d[0])
    a, y = np.array(rows), np.array(target)
    coefficients = model.fit(a, y)
    error = lambda predicted, actual: float(np.mean(np.abs(predicted / actual - 1)) * 100)
    # Leave one regime out: how wrong is the model on a kind of workload it never saw?
    held = {}
    for regime in sorted(set(tags)):
        mask = np.array([t == regime for t in tags])
        predicted = a[mask] @ model.fit(a[~mask], y[~mask])
        held[regime] = {"mape_percent": round(error(predicted, y[mask]), 1), "spearman": round(model.spearman(list(predicted), list(y[mask])), 3)}
    report = {"observations": len(y), "features": dict(zip(model.FEATURES, np.round(coefficients, 4).tolist())),
              "fit_mape_percent": round(error(a @ coefficients, y), 1), "leave_one_regime_out": held, "primitives": primitives,
              "profiles": {f"{r}/{s}": profile(r, s, n) for r, s, n in data}, "drift": racer.drift_report(protocol()["drift_limit_percent"]),
              "runs": {"executed": racer.journal.runs, "reused": racer.journal.hits}}
    write_json(WORK / "model.json", {"coefficients": coefficients.tolist(), "primitives": primitives})
    evidence("P06", "train", report, started)
    print(f"train: {len(y)} observations, in-sample error {report['fit_mape_percent']}%, leave-one-regime-out {held}")
    return report


def _promote(results: dict[str, dict], keep: int, challenger: bool = True) -> list[str]:
    """Top layouts by each objective, plus the best one from an unrepresented structural family."""
    chosen: dict[str, None] = {}
    for metric in (time_of, p99_of):
        for layout in sorted(results, key=lambda i: (metric(results[i]), i))[:keep]:
            chosen[layout] = None
    family = lambda i: (LAYOUTS[i].policy["ids"], LAYOUTS[i].policy["prices"])
    if challenger:
        present = {family(i) for i in chosen}
        rest = [i for i in results if family(i) not in present]
        if rest:
            chosen[min(rest, key=lambda i: (time_of(results[i]), i))] = None
    return list(chosen)


def _decide(finals: dict[str, list[dict]], metric: Callable[[dict], float], bytes_of: Callable[[str], int]) -> dict:
    """Leader by geometric mean over paired blocks; statistical ties go to the smaller book."""
    series = {i: [metric(v) for v in vs] for i, vs in finals.items()}
    leader = min(series, key=lambda i: (statistics.fmean(map(math.log, series[i])), i))
    versus = {i: paired_ratio(series[i], series[leader]) for i in series if i != leader}
    tied = [leader] + [i for i, r in versus.items() if r["ci95"][0] <= 1]
    winner = min(tied, key=lambda i: (bytes_of(i), series[i] != series[leader], i))
    return {"winner": winner, "leader": leader, "tied": sorted(tied), "against_leader": versus,
            "geometric_mean_ns": {i: round(math.exp(statistics.fmean(map(math.log, s))), 2) for i, s in series.items()}}


def _final(racer: Racer, finalists: list[str], data: tuple[str, int, int], blocks: int, offset: int, rng: Callable[[str], random.Random]) -> tuple[dict, dict]:
    """Paired blocks of every finalist and every B2 variant."""
    finals: dict[str, list[dict]] = {i: [] for i in finalists}
    b2: dict[str, list[dict]] = {v: [] for v in B2_VARIANTS}
    for block in range(blocks):
        got = racer.round([LAYOUTS[i] for i in finalists], data, 1, offset + block, "final", rng(f"final/{block}"))
        order = rng(f"final/B2/{block}").sample(B2_VARIANTS, len(B2_VARIANTS))
        for variant, result in racer.screen("B2", order, data, 1, offset + block, "final/B2").items():
            b2[variant].append(result)
        for i in finalists:
            finals[i].append(got[i])
    return finals, b2


def _against_b2(winner: list[dict], b2: dict[str, list[dict]], metric: Callable[[dict], float]) -> dict:
    """The winner against stock B2 and against whichever B2 variant did best on this objective."""
    mine = [metric(v) for v in winner]
    tuned = min(b2, key=lambda k: statistics.fmean(math.log(metric(v)) for v in b2[k]))
    return {"vs_B2": paired_ratio(mine, [metric(v) for v in b2["ordinary:none"]]), "tuned_B2": tuned,
            "vs_tuned_B2": paired_ratio(mine, [metric(v) for v in b2[tuned]])}


def race(split: str, resume: bool) -> dict:
    if split != "validation":
        raise BfError("the race may only use the validation split", 2)
    started = time.time()
    spec = protocol()
    layouts = valid_layouts("level3") + valid_layouts("aggregate")
    build(layouts)
    if not resume and (WORK / "race.jsonl").exists():
        (WORK / "race.jsonl").rename(WORK / f"race-{int(time.time())}.jsonl")  # archived, never deleted
    screen_data = datasets("validation", spec["screen"]["events"], spec["screen"]["seed_index"])
    semi_data = datasets("validation", spec["semifinal"]["events"], spec["semifinal"]["seed_index"])
    final_data = datasets("validation", spec["final"]["events"], spec["final"]["seed_index"])
    _prepare(screen_data + semi_data + final_data)
    fitted = json.loads((WORK / "model.json").read_text())
    racer, regimes = Racer("race"), {}
    for s_data, m_data, f_data in zip(screen_data, semi_data, final_data):
        regime, prof, t0 = s_data[0], profile(*s_data), time.time()
        # Stage seeds are derived per regime, so an interrupted race resumes with the same order.
        rng = lambda stage: random.Random(f"{spec['order_seed']}/{regime}/{stage}")
        limit = budget(regime)
        # Eligibility must hold on every session of the regime, whose id spans can differ.
        why = {x.id: next((r for d in (s_data, m_data, f_data) if (r := x.eligibility(session(profile(*d)), limit))), None) for x in layouts}
        entry = {"accounting": {}, "screened_out": []}
        for league in spec["leagues"]:
            members = [x for x in layouts if x.league == league]
            fit = [x for x in members if why[x.id] is None]
            rejected: dict[str, int] = {}
            for x in members:
                if why[x.id]:
                    rejected[why[x.id]["code"]] = rejected.get(why[x.id]["code"], 0) + 1
            with machine(exclusive=True):
                stage = "screen/" + league
                results = racer.settled(stage, regime, lambda t: racer.round(fit, s_data, spec["screen"]["reps"], t, stage, rng(stage)))
            entry["accounting"][league] = {"valid": len(members), "eligible": len(fit), "ineligible": rejected, "screened": len(results)}
            if len(results) != len(fit):
                raise BfError(f"{regime}/{league}: {len(fit)} eligible but {len(results)} screened")
            best = min(results, key=lambda i: time_of(results[i]))
            entry.setdefault("screen", {})[league] = {i: [round(time_of(v), 2), v["p99"], v["book_bytes"], v["p99.9"]] for i, v in sorted(results.items())}
            if league == "aggregate":
                entry["aggregate_best"] = {"layout": best, "ns_per_event": time_of(results[best]), "note": "no queue identity; never compared for selection"}
                continue
            predicted = {i: float(np.dot(model.features(LAYOUTS[i], prof, fitted["primitives"]), fitted["coefficients"])) for i in results}
            entry["predicted_ns"] = {i: round(x, 2) for i, x in sorted(predicted.items())}
            entry["model"] = _model_quality(predicted, {i: time_of(v) for i, v in results.items()}, rng("random"))
            keep = math.ceil(len(results) * spec["screen"]["promote_fraction_per_objective"])
            semis = _promote(results, keep)
        with machine(exclusive=True):
            semi = racer.settled("semifinal", regime, lambda t: racer.round([LAYOUTS[i] for i in semis], m_data, spec["semifinal"]["reps"], t, "semifinal", rng("semifinal")))
            finalists = _promote(semi, spec["semifinal"]["finalists_per_objective"])
            finals, b2 = racer.settled("final", regime, lambda t: _final(racer, finalists, f_data, spec["final"]["blocks"], t, rng))
        size = lambda i: semi[i]["book_bytes"]
        entry["accounting"]["level3"] |= {"semifinalists": len(semis), "finalists": len(finalists)}
        entry["semifinalists"], entry["finalists"] = sorted(semis), {i: LAYOUTS[i].policy | {"book_bytes": size(i)} for i in finalists}
        entry["selected"] = {"throughput": _decide(finals, time_of, size), "p99": _decide(finals, p99_of, size)}
        for objective, metric in (("throughput", time_of), ("p99", p99_of)):
            entry["selected"][objective] |= _against_b2(finals[entry["selected"][objective]["winner"]], b2, metric)
        entry["wall_s"] = round(time.time() - t0, 1)
        regimes[regime] = entry
        s = entry["selected"]
        print(f"race {regime}: {entry['accounting']['level3']['screened']} screened, {len(semis)} semifinal, {len(finalists)} final -> "
              f"throughput {s['throughput']['winner']} ({s['throughput']['vs_B2']['ratio']}x B2, {s['throughput']['vs_tuned_B2']['ratio']}x tuned B2), p99 {s['p99']['winner']} "
              f"({s['p99']['vs_B2']['ratio']}x B2, {s['p99']['vs_tuned_B2']['ratio']}x tuned B2) in {entry['wall_s']}s", flush=True)
    report = {"protocol": spec, "regimes": regimes, "drift": racer.drift_report(spec["drift_limit_percent"]),
              "runs": {"executed": racer.journal.runs, "reused": racer.journal.hits}, "search_wall_s": round(time.time() - started, 1), "environment": environment()}
    write_json(WORK / "race.json", report)
    evidence("P06", "race", report, started)
    return report


def _model_quality(predicted: dict[str, float], actual: dict[str, float], rng: random.Random) -> dict:
    """Is the model better than picking at random? The whole space was measured, so this is exact."""
    by_model = sorted(predicted, key=lambda i: (predicted[i], i))
    truth = sorted(actual, key=lambda i: (actual[i], i))
    best = actual[truth[0]]
    regret = lambda picks: round(100 * (min(actual[i] for i in picks) / best - 1), 1)
    pool = sorted(actual)
    draws = [regret(rng.sample(pool, min(10, len(pool)))) for _ in range(500)]
    return {"spearman": round(model.spearman([predicted[i] for i in pool], [actual[i] for i in pool]), 3),
            "mape_percent": round(100 * statistics.fmean(abs(predicted[i] / actual[i] - 1) for i in pool), 1),
            "top10_recall_in_model_top50": round(len(set(truth[:10]) & set(by_model[:50])) / min(10, len(truth)), 2),
            "regret_percent_model_top1": regret(by_model[:1]), "regret_percent_model_top10": regret(by_model[:10]),
            "regret_percent_random10_median": statistics.median(draws)}
