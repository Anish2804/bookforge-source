"""P05 gates: registry accounting, memory-model agreement and differential validation."""

from __future__ import annotations

import json
import time
from concurrent.futures import ThreadPoolExecutor

from bflib.common import ROOT, BfError, evidence, jobs, run, write_json
from bflib.bench import machine
from bflib.data import generate

from . import registry
from .builder import BASELINES, binary, build

WORKLOADS = tuple(sorted(p.stem for p in (ROOT / "configs/workloads").glob("*.json")))


def enumerate_registry() -> dict:
    started = time.time()
    layouts = registry.enumerate_all()
    policies = {tuple(x.policy.values()) for x in layouts}
    if len(layouts) != 864 or len(policies) != 864 or len({x.id for x in layouts}) != 864:
        raise BfError("the registry must hold exactly 864 unique combinations")
    s = registry.summary(layouts)
    if s["valid"] + sum(s["structurally_rejected"].values()) != 864:
        raise BfError("registry accounting does not reconcile")
    shared: dict[str, list[str]] = {}
    for x in layouts:
        if not x.rejection:
            shared.setdefault(x.code_key, []).append(x.id)
    write_json(ROOT / "evidence/P05/registry.json", {
        "schema": "bf.registry.v1", "axes": registry.AXES, "summary": s,
        "layouts": [{"id": x.id, **x.policy, "league": x.league, "code": None if x.rejection else x.code_key,
                     "rejection": x.rejection["code"] if x.rejection else None} for x in layouts],
        "rejection_reasons": {x.rejection["code"]: x.rejection["reason"] for x in layouts if x.rejection},
        "configurations_per_binary": {k: len(v) for k, v in shared.items()}})
    evidence("P05", "enumerate", s, started)
    print(f"enumerate: {s}")
    return s


def _check(job: tuple[str, registry.Layout | None, str]) -> dict:
    name, layout, workload = job
    trace, _ = generate(workload, 73, 10_000)
    exe = binary(name)
    info = json.loads(run([exe, "describe", trace], capture=True).stdout)
    if layout:
        profile = {"max_orders": info["max_orders"], "price_span": info["price_span"], "id_span": int(info["id_span"])}
        model = sum(registry.component_bytes(layout.cpp, profile).values())
        actual = info["required_bytes"]
        if model != actual and not (model >= registry.IMPOSSIBLE and actual >= registry.IMPOSSIBLE):
            raise BfError(f"{name} on {workload}: memory model says {model}, binary says {actual}")
        if actual > 1 << 30:  # a correct outcome of the constraint solver, not a skipped check
            return {"name": name, "workload": workload, "verdict": "INSUFFICIENT_RESOURCES", "bytes": actual}
    done = run([exe, "verify", trace, "--checkpoint", "1000"], capture=True, check=False, timeout=300)
    result = json.loads(done.stdout) if done.stdout.strip() else {"verdict": "CRASHED", "stderr": done.stderr[-300:]}
    return {"name": name, "workload": workload, "bytes": info["required_bytes"], **result}


def _allocations(name: str) -> int:
    trace, _ = generate("balanced", 73, 10_000)
    out = json.loads(run([binary(name), "run", trace, "--mode", "throughput", "--reps", "1"], capture=True).stdout)
    return out["reps"][0]["allocations"]


def verify(which: str) -> dict:
    started = time.time()
    layouts = registry.enumerate_all()
    chosen = registry.initial_eight(layouts) if which == "initial-eight" else [x for x in layouts if not x.rejection]
    if which == "initial-eight" and len(chosen) != 8:
        raise BfError(f"expected eight controlled layouts, found {len(chosen)}")
    build(chosen)
    binaries: dict[str, registry.Layout | None] = {b: None for b in BASELINES} | {x.code_key: x for x in chosen}
    with machine(exclusive=False), ThreadPoolExecutor(jobs()) as pool:
        for w in WORKLOADS:  # generate each trace once before the checks share it
            generate(w, 73, 10_000)
        results = list(pool.map(_check, [(n, x, w) for n, x in binaries.items() for w in WORKLOADS]))
        allocations = dict(zip(binaries, pool.map(_allocations, binaries)))
    bad = [r for r in results if r["verdict"] not in ("MATCH", "INSUFFICIENT_RESOURCES")]
    allocating = [n for n, a in allocations.items() if a and n != "B0"]
    if bad or allocating:
        raise BfError(f"CORRECTNESS_FAILED {bad[:3]} allocating={allocating}")
    counts: dict[str, int] = {}
    for r in results:
        counts[r["verdict"]] = counts.get(r["verdict"], 0) + 1
    report = {"set": which, "layouts": [x.id for x in chosen] if which == "initial-eight" else len(chosen), "binaries": len(binaries),
              "workloads": list(WORKLOADS), "checks": counts, "events_compared": sum(r.get("events", 0) for r in results),
              "allocation_checked_binaries": len(allocations),
              "hot_loop_allocations": {n: a for n, a in allocations.items() if a or which == "initial-eight"},
              "insufficient_resources": sorted({(r["name"], r["workload"]) for r in results if r["verdict"] == "INSUFFICIENT_RESOURCES"}),
              "bytes_on_balanced": {r["name"]: r["bytes"] for r in results if r["workload"] == "balanced"}}
    evidence("P05", f"verify-{which}", report, started)
    print(f"forge verify {which}: {report['binaries']} binaries, {counts}, {report['events_compared']} events compared")
    return report
