"""Workload regimes drawn by hash, so that nobody picks the ones a selector is tested on."""

from __future__ import annotations

import hashlib
import json
import math

from bflib.common import ROOT, BfError

from . import registry

PROTOCOL = ROOT / "configs/protocols/generalization-v1.json"
DIRECTORY = "generalization"


def groups(protocol: dict) -> dict[str, list[str]]:
    d = protocol["draw"]
    return {"development": [f"dev{i:02d}" for i in range(1, d["development"] + 1)], "within": [f"in{i:02d}" for i in range(1, d["within"] + 1)],
            "beyond": [f"{kind}{i}" for kind in d["beyond_ranges"] for i in range(1, d["beyond"] + 1)]}


def _budget_mib(max_orders: int, span: int, factor: int) -> int:
    unbounded = {"max_orders": max_orders, "price_span": span, "id_span": 1 << 62}  # leaves the id tables that work for any span
    smallest = min(x.bytes(unbounded) for x in registry.enumerate_all() if not x.rejection and x.league == "level3")
    mib = 16
    while mib << 20 < 2 * smallest:
        mib *= 2
    return min(512, mib * factor)


def regime(name: str, seed: int, ranges: dict) -> dict:
    def share(what: str) -> float:
        return int.from_bytes(hashlib.sha256(f"{seed}/{name}/{what}".encode()).digest()[:6]) / (1 << 48)

    between = lambda what, lo, hi: lo + int(share(what) * (hi - lo + 1))
    log_between = lambda what, lo, hi: min(hi, int(lo * ((hi + 1) / lo) ** share(what)))
    one_of = lambda what: ranges[what][int(share(what) * len(ranges[what]))]
    live = log_between("live", *ranges["live"])
    capacity = 1 << (math.ceil(live * 1.02) + 8 - 1).bit_length()
    max_orders = capacity * one_of("spare_capacity")
    price_hi = 1 << between("price_bits", *ranges["price_bits"])
    lo, hi = ranges["half_width"]
    far = share("far_share") < ranges["far_share"]
    replace, reduce = (between(k, *ranges[k]) for k in ("replace", "reduce"))
    if (replace + reduce) % 2:
        reduce += 1  # orders arrive as often as they leave
    add = (1000 - replace - reduce) // 2
    execute = between("execute_full", *ranges["execute_full"])
    lo_share, hi_share = ranges["delete_share"]
    delete = round((add - execute) * (lo_share + share("delete_share") * (hi_share - lo_share)))
    return {"live": live, "max_orders": max_orders, "half_width": log_between("half_width", lo, min(hi, price_hi // 4)), "price_model": "near" if share("near") < 0.5 else "uniform",
            "far_permille": between("far_permille", *ranges["far_permille"]) if far else 0, "far_ticks": price_hi // 4 if far else 0,
            "id_stride": 1 << between("stride_bits", *ranges["stride_bits"]) if share("sparse_share") < ranges["sparse_share"] else 1, "price_lo": 1, "price_hi": price_hi,
            "mix": {"add": add, "delete": delete, "execute_full": execute, "cancel_full": add - execute - delete, "reduce": reduce, "replace": replace},
            "mean_gap_ns": 1000, "burst_every": 0, "burst_length": 0, "memory_budget_mib": _budget_mib(max_orders, price_hi, one_of("budget_factor"))}


def regimes(protocol: dict) -> dict[str, dict]:
    d, out = protocol["draw"], {}
    for group, names in groups(protocol).items():
        for name in names:
            changed = d["beyond_ranges"][name.rstrip("0123456789")] if group == "beyond" else {}
            out[name] = regime(name, d["seed"], d["ranges"] | changed)
    return out


def write() -> None:
    """Writes each regime once. A file that no longer matches its draw is an error, not something to replace."""
    protocol = json.loads(PROTOCOL.read_text())
    target = ROOT / "configs" / DIRECTORY
    target.mkdir(exist_ok=True)
    for name, spec in regimes(protocol).items():
        path = target / f"{name}.json"
        if path.exists() and json.loads(path.read_text()) != spec:
            raise BfError(f"{path.relative_to(ROOT)} differs from its draw; a changed distribution needs a new protocol")
        path.write_text(json.dumps(spec, indent=2) + "\n")
    print("draw: " + ", ".join(f"{len(names)} {group}" for group, names in groups(protocol).items()))
