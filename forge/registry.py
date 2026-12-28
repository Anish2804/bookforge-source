"""The complete raw layout space, its constraints, code identity and memory model.

3 x 4 x 2 x 3 x 2 x 2 x 3 = 864 raw combinations. Two kinds of rejection exist and stay separate:
  structural  the combination cannot be correct for any workload
  contextual  the combination cannot serve one declared session profile within one memory budget
"""

from __future__ import annotations

import itertools
from dataclasses import dataclass
from typing import Any

AXES: dict[str, tuple[str, ...]] = {
    "ids": ("direct", "open", "paged"),
    "prices": ("dense", "sorted", "bitmap", "centred"),
    "best": ("scan", "tree"),
    "queue": ("totals", "linked", "chunked"),
    "records": ("joined", "split"),
    "pages": ("ordinary", "huge"),
    "prefetch": ("none", "next", "window"),
}
CPP = {
    "ids": {"direct": "DirectIds", "open": "OpenIds", "paged": "PagedIds"},
    "queue": {"totals": "TotalsOnly", "linked": "LinkedQueue", "chunked": "ChunkedQueue"},
    "records": {"joined": "JoinedRecords", "split": "SplitRecords"},
    # A dense level array with a hierarchical best index is the same code as a bitmap ladder with one.
    "prices": {("dense", "scan"): "DenseScan", ("dense", "tree"): "BitmapTree", ("sorted", "scan"): "SortedPrices",
               ("bitmap", "scan"): "BitmapScan", ("bitmap", "tree"): "BitmapTree",
               ("centred", "scan"): "CentredScan", ("centred", "tree"): "CentredTree"},
}
IMPOSSIBLE = 1 << 60
WINDOW = 4096


@dataclass(frozen=True)
class Layout:
    id: str
    policy: dict[str, str]

    @property
    def league(self) -> str:
        return "aggregate" if self.policy["queue"] == "totals" else "level3"

    @property
    def rejection(self) -> dict[str, str] | None:
        if self.policy["prices"] == "sorted" and self.policy["best"] == "tree":
            return {"code": "NO_PRICE_TO_BIT_MAPPING",
                    "reason": "positions in a sorted vector shift on every insert, so no stable price-to-bit mapping exists"}
        return None

    @property
    def cpp(self) -> tuple[str, str, str, str]:
        p = self.policy
        return CPP["ids"][p["ids"]], CPP["prices"][p["prices"], p["best"]], CPP["queue"][p["queue"]], CPP["records"][p["records"]]

    @property
    def code_key(self) -> str:
        """Binary identity. Page policy and prefetch distance are chosen at run time in one binary."""
        return "cand_" + "_".join(self.cpp)

    @property
    def browser_rejection(self) -> dict[str, str] | None:
        """Why the WebAssembly build cannot run this layout as specified; None when it can."""
        if self.rejection:
            return self.rejection
        if self.policy["pages"] == "huge":
            return {"code": "NO_PAGE_CONTROL", "reason": "a browser does not let a page choose the page size of its memory"}
        if self.policy["prefetch"] != "none":
            return {"code": "NO_PREFETCH", "reason": "WebAssembly has no prefetch instruction, so this would run as the layout without prefetching"}
        return None

    def bytes(self, c: dict[str, int]) -> int:
        return book_bytes(self.cpp, c, self.policy["pages"])

    def eligibility(self, c: dict[str, int], budget: int) -> dict[str, str] | None:
        """None when eligible. The budget covers two books, because recovery rebuilds beside the live one."""
        if self.rejection:
            return self.rejection
        need = self.bytes(c)
        if need >= IMPOSSIBLE:
            return {"code": "UNBOUNDED_ID_WINDOW", "reason": "the declared id span cannot be mapped directly"}
        if 2 * need > budget:
            return {"code": "MEMORY_BUDGET", "reason": f"two books need {2 * need} bytes, budget is {budget}"}
        return None


def enumerate_all() -> list[Layout]:
    combos = itertools.product(*AXES.values())
    return [Layout(f"L{i:03d}", dict(zip(AXES, combo))) for i, combo in enumerate(combos, 1)]


def initial_eight(layouts: list[Layout]) -> list[Layout]:
    """Two id, two price and two record policies; everything else is held constant."""
    fixed = {"best": "scan", "queue": "linked", "pages": "ordinary", "prefetch": "none"}
    return [x for x in layouts if all(x.policy[k] == v for k, v in fixed.items())
            and x.policy["ids"] in ("paged", "open") and x.policy["prices"] in ("sorted", "bitmap")]


# ---- Memory model: mirrors each component's bytes(); forge verify compares it with the binaries ----

def _array(n: int, size: int) -> int:
    return (n * size + 63) // 64 * 64


def _ceil_pow2(n: int) -> int:
    return 1 << (n - 1).bit_length()


def _tree(span: int) -> int:
    total, n = 0, span
    while n > 1 or total == 0:
        n = (n + 63) // 64
        total += _array(n, 8)
    return total


def component_bytes(cpp: tuple[str, str, str, str], c: dict[str, int]) -> dict[str, int]:
    ids, prices, queue, records = cpp
    orders, span, id_span = c["max_orders"], c["price_span"], c["id_span"]
    levels = min(orders, span)
    directory = (id_span - 1 >> 6) + 1
    pool = min(orders, directory)
    sorted_bytes = 2 * (3 * _array(levels, 4) + _array(levels, 24))
    id_bytes = {"DirectIds": _array(id_span, 4) if id_span <= 1 << 40 else IMPOSSIBLE,
                "OpenIds": _array(_ceil_pow2(2 * orders), 16),
                "PagedIds": _array(directory, 4) + _array(pool, 256) + 2 * _array(pool, 4) if directory < 1 << 40 else IMPOSSIBLE}[ids]
    occupancy = lambda n: {"Scan": 0, "Flat": _array((n + 63) // 64, 8), "Tree": _tree(n)}
    ladder = lambda n, kind: 2 * (_array(n, 24) + occupancy(n)[kind])
    centred = lambda kind: ladder(WINDOW, kind) + sorted_bytes + _array(2 * WINDOW, 32)
    price_bytes = {"DenseScan": lambda: ladder(span, "Scan"), "BitmapScan": lambda: ladder(span, "Flat"), "BitmapTree": lambda: ladder(span, "Tree"),
                   "SortedPrices": lambda: sorted_bytes, "CentredScan": lambda: centred("Flat"), "CentredTree": lambda: centred("Tree")}[prices]()
    return {"ids": id_bytes, "prices": price_bytes, "queue": _array(orders, 64) if queue == "ChunkedQueue" else 0,
            "slots": _array(orders, 64) if records == "JoinedRecords" else _array(orders, 16) + _array(orders, 32)}


def book_bytes(cpp: tuple[str, str, str, str], c: dict[str, int], pages: str) -> int:
    raw = sum(component_bytes(cpp, c).values())
    page = 2 << 20 if pages == "huge" else 4096
    return (raw + page - 1) // page * page


def summary(layouts: list[Layout]) -> dict[str, Any]:
    rejected: dict[str, int] = {}
    for x in layouts:
        if x.rejection:
            rejected[x.rejection["code"]] = rejected.get(x.rejection["code"], 0) + 1
    valid = [x for x in layouts if not x.rejection]
    return {"raw": len(layouts), "structurally_rejected": rejected, "valid": len(valid),
            "valid_by_league": {k: sum(x.league == k for x in valid) for k in ("level3", "aggregate")},
            "distinct_binaries": {k: len({x.code_key for x in valid if x.league == k}) for k in ("level3", "aggregate")}}
