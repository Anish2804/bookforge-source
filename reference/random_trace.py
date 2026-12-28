"""Seeded generator of small L3 traces mixing legal events with deliberate violations.

Synthetic by construction. It stays independent of the C++ workload generator so that the
differential gate does not depend on a single source of event shapes.
"""

from __future__ import annotations

import json
import random
from typing import Any


def generate(seed: int, events: int = 400, max_orders: int = 24) -> list[dict[str, Any]]:
    rng = random.Random(seed)
    # Regimes keep queues deep, prices scattered, or the book near empty / near capacity.
    price_span = rng.choice((2, 6, 40, 4000))
    add_bias = rng.choice((0.25, 0.4, 0.6))
    base = rng.choice((-20, 1, 100_000))
    big = rng.random() < 0.2
    active: dict[int, int] = {}
    next_id = rng.choice((0, 1, 1 << 40, (1 << 64) - 1 - events))
    out: list[dict[str, Any]] = []

    def price() -> int:
        return base + rng.randrange(price_span)

    def qty() -> int:
        return rng.choice((1, (1 << 32) - 1)) if big else rng.randint(1, 100)

    for seq in range(1, events + 1):
        roll = rng.random()
        e: dict[str, Any] = {"schema": "bf.event.v1", "partition": "P", "session": f"SEED{seed:06d}",
                             "seq": seq, "event_id": f"P/{seq}", "instrument": "ALFA"}
        existing = rng.choice(list(active)) if active else None
        if rng.random() < 0.06:  # violations: unknown, duplicate, oversized, zero
            target = existing if existing is not None and rng.random() < 0.6 else next_id + 1 + rng.randrange(3)
            target = min(target, (1 << 64) - 1)
            e |= rng.choice((
                {"kind": "add", "order_id": target, "side": "bid", "price": price(), "quantity": rng.choice((0, 5))},
                {"kind": "reduce", "order_id": target, "reason": "execute", "quantity": min(active.get(target, 0) + 1, (1 << 32) - 1)},
                {"kind": "reduce", "order_id": target, "reason": "cancel", "quantity": 0},
                {"kind": "replace", "order_id": target, "new_order_id": existing if existing is not None else 0,
                 "price": price(), "quantity": 5},
                {"kind": "delete", "order_id": (1 << 64) - 1},
            ))
        elif roll < 0.01:
            e |= {"kind": "clear"}
        elif roll < 0.03:
            e |= {"kind": "trade", "price": price(), "quantity": qty()}
        elif existing is None or roll < add_bias:
            e |= {"kind": "add", "order_id": next_id, "side": rng.choice(("bid", "ask")), "price": price(), "quantity": qty()}
            next_id += rng.randint(1, 2) if next_id < (1 << 60) else 1
        else:
            action = rng.random()
            if action < 0.35:
                q = rng.randint(1, active[existing]) if rng.random() < 0.7 else active[existing]
                e |= {"kind": "reduce", "order_id": existing, "reason": rng.choice(("cancel", "execute")), "quantity": q}
            elif action < 0.65:
                e |= {"kind": "delete", "order_id": existing}
            else:
                new = existing if rng.random() < 0.15 else next_id
                next_id += int(new == next_id)
                e |= {"kind": "replace", "order_id": existing, "new_order_id": new, "price": price(), "quantity": qty()}
        _track(active, e, max_orders)
        out.append(e)
    return out


def _track(active: dict[int, int], e: dict[str, Any], max_orders: int) -> None:
    """Tracks live quantity just well enough to keep choosing interesting targets."""
    kind, oid = e["kind"], e.get("order_id")
    if kind == "clear":
        active.clear()
    elif kind == "add" and oid not in active and e["quantity"] and len(active) < max_orders:
        active[oid] = e["quantity"]
    elif kind == "delete":
        active.pop(oid, None)
    elif kind == "reduce" and oid in active and 0 < e["quantity"] <= active[oid]:
        active[oid] -= e["quantity"]
        if active[oid] == 0:
            del active[oid]
    elif kind == "replace" and oid in active and e["quantity"]:
        if e["new_order_id"] == oid or e["new_order_id"] not in active:
            del active[oid]
            active[e["new_order_id"]] = e["quantity"]


def to_jsonl(events: list[dict[str, Any]]) -> str:
    return "".join(json.dumps({k: str(v) for k, v in e.items()}, separators=(",", ":")) + "\n" for e in events)
