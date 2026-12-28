"""Transparent cost model: predicted ns = sum(coefficient x physically motivated feature).

Each feature is an operation count from the workload profile times a measured memory latency for
the estimated working set. Accesses overlap in reality, so coefficients (all >= 0) are fitted on
training races. The model only orders candidates; it never replaces a measurement.
"""

from __future__ import annotations

import math

import numpy as np

from .registry import Layout, component_bytes

FEATURES = ("fixed", "id_none", "id_next", "id_window", "slot_none", "slot_next", "slot_window", "level", "neighbours", "search_and_shift", "best_scan", "tlb")


def latency(primitives: dict, size: float) -> float:
    """Dependent-load latency, interpolated on log2(bytes) between measured working sets."""
    xs = [math.log2(w["bytes"]) for w in primitives["working_sets"]]
    ys = [w["dependent_ns"] for w in primitives["working_sets"]]
    return float(np.interp(math.log2(max(size, 1024)), xs, ys))


def features(x: Layout, profile: dict, primitives: dict) -> list[float]:
    p, mix = x.policy, profile["mix"]
    lat = lambda size: latency(primitives, size)
    session = {"max_orders": profile["max_orders"], "price_span": profile["price_span"], "id_span": profile["id_span"]}
    parts = component_bytes(x.cpp, session)
    live = profile["live_orders"]["mean"]
    levels = max(1.0, live / max(1.0, profile["orders_per_level"]["mean"]))
    inserts = mix["add"] + mix["replace"]
    removals = mix["reduce_full"] + mix["delete"] + mix["replace"]

    active_ids = {"direct": min(parts["ids"], 4 * profile["ids_observed_span"]), "open": parts["ids"],
                  "paged": min(parts["ids"], (256 + 12) * min(live, profile["ids_observed_span"] / 64))}[p["ids"]]
    lookups = 1 + mix["replace"] + (inserts + removals) * 0.25  # the second touch of an entry is usually cached
    ids = lookups * lat(active_ids) * (1.5 if p["ids"] == "paged" else 1.0)
    slots = lat(live * 64) if p["records"] == "joined" else lat(live * 16) + (inserts + removals) * lat(live * 32)

    distance = profile["distance_from_best"]["mean"]
    density = min(1.0, levels / 2 / max(1.0, 2 * distance + 1))
    away = min(levels / 2, distance * density)  # occupied levels between the event and the touch
    search = 0.0
    if p["prices"] == "sorted":
        level = lat(levels * 24)
        per_op = math.log2(away + 2) * primitives["mispredict_ns"]
        search = (1 + mix["replace"] + profile["levels_removed"]) * per_op + (profile["levels_created"] + profile["levels_removed"]) * away * 8 / 32 * 0.3
    else:
        level = lat(levels * 64) * (1 + mix["replace"])
        if p["prices"] == "centred":
            far = 1.0 if distance > 2048 else 0.05
            search = far * math.log2(levels + 2) * primitives["mispredict_ns"]
    neighbours = {"totals": 0.0, "linked": (removals * 2 + inserts) * lat(live * (64 if p["records"] == "joined" else 16)),
                  "chunked": (removals + inserts) * lat(64 * max(levels, live / 8))}[p["queue"]]
    gap = profile["gap_to_second_level_when_best_empties"]["mean"]
    scan = 0.0
    if p["prices"] != "sorted" and p["best"] == "scan":
        scan = profile["best_removed"] * gap * (1.0 if p["prices"] == "dense" else 1 / 64)
    # The second-level TLB covers about 6 MiB of 4 KiB pages on this CPU.
    footprint = sum(parts.values())
    tlb = (lookups + 2) * max(0.0, 1 - (6 << 20) / footprint) if p["pages"] == "ordinary" else 0.0
    hidden = lambda value, mode: value if p["prefetch"] == mode else 0.0
    return [1.0, *(hidden(ids, m) for m in ("none", "next", "window")), *(hidden(slots, m) for m in ("none", "next", "window")),
            level, neighbours, search, scan, tlb]


def fit(rows: np.ndarray, target: np.ndarray, iterations: int = 20000) -> np.ndarray:
    """Non-negative least squares on relative error, by coordinate descent."""
    a = rows / target[:, None]
    b = np.ones(len(target))
    scale = np.sqrt((a * a).sum(axis=0))
    scale[scale == 0] = 1.0
    a = a / scale
    gram, rhs = a.T @ a, a.T @ b
    c = np.zeros(a.shape[1])
    for _ in range(iterations):
        previous = c.copy()
        for j in range(len(c)):
            if gram[j, j] > 0:
                c[j] = max(0.0, c[j] + (rhs[j] - gram[j] @ c) / gram[j, j])
        if np.abs(c - previous).max() < 1e-10:
            break
    return c / scale


def spearman(a: list[float], b: list[float]) -> float:
    rank = lambda v: np.argsort(np.argsort(np.asarray(v), kind="stable"), kind="stable")
    return float(np.corrcoef(rank(a), rank(b))[0, 1])
