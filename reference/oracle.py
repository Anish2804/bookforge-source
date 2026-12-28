"""Independent Python order-book oracle.

Written from the prose contract, not from the C++ code: a book here is a flat arrival-ordered list
of orders, and levels, totals and queue order are *derived* on export. It shares no structure with
either C++ implementation, so a common indexing or linking bug cannot hide in all three.
"""

from __future__ import annotations

import json
import sys
from dataclasses import dataclass, field
from typing import Any, Iterable

LEVEL_CREATED, LEVEL_REMOVED, ORDER_REMOVED, BEST_CHANGED = 1, 2, 4, 8
NO_CHANGE_KINDS = {"status", "trade", "heartbeat", "session_change"}


@dataclass(frozen=True)
class Config:
    max_orders: int = 1 << 16
    price_lo: int = -(1 << 30) + 2
    price_hi: int = (1 << 30) - 1
    id_lo: int = 0
    id_hi: int = (1 << 64) - 1


@dataclass
class Order:
    id: int
    side: str
    price: int
    remaining: int


@dataclass
class OracleBook:
    config: Config = field(default_factory=Config)
    orders: list[Order] = field(default_factory=list)  # arrival order == queue priority

    def _find(self, order_id: int) -> Order | None:
        return next((o for o in self.orders if o.id == order_id), None)

    def _prices(self, side: str) -> set[int]:
        return {o.price for o in self.orders if o.side == side}

    def _best(self, side: str) -> int | None:
        prices = self._prices(side)
        return None if not prices else (max(prices) if side == "bid" else min(prices))

    def apply(self, event: dict[str, Any]) -> tuple[str, int]:
        """Returns (outcome, change flags). `event` holds ints for numeric fields."""
        kind = event["kind"]
        if kind in NO_CHANGE_KINDS:
            return "no_book_change", 0
        if kind == "clear":
            flags = LEVEL_REMOVED | ORDER_REMOVED | BEST_CHANGED if self.orders else 0
            self.orders.clear()
            return "applied", flags
        rejection = self._reject(kind, event)
        if rejection:
            return rejection, 0

        if kind == "add":
            order = Order(event["order_id"], event["side"], event["price"], event["quantity"])
            best, flags = self._best(order.side), 0
            if order.price not in self._prices(order.side):
                flags |= LEVEL_CREATED
            self.orders.append(order)
            return "applied", flags | self._best_flag(order.side, best)

        order = self._find(event["order_id"])
        assert order is not None
        best, flags = self._best(order.side), 0
        if kind == "reduce" and event["quantity"] < order.remaining:
            order.remaining -= event["quantity"]
            return "applied", 0
        self.orders.remove(order)
        if order.price not in self._prices(order.side):
            flags |= LEVEL_REMOVED
        if kind == "replace":
            if event["price"] not in self._prices(order.side):
                flags |= LEVEL_CREATED
            self.orders.append(Order(event["new_order_id"], order.side, event["price"], event["quantity"]))
        else:
            flags |= ORDER_REMOVED
        return "applied", flags | self._best_flag(order.side, best)

    def _best_flag(self, side: str, before: int | None) -> int:
        return BEST_CHANGED if self._best(side) != before else 0

    def _reject(self, kind: str, e: dict[str, Any]) -> str | None:
        c = self.config
        if kind in ("add", "reduce", "replace") and e["quantity"] == 0:
            return "zero_quantity"
        if kind in ("add", "replace"):
            if not c.price_lo <= e["price"] <= c.price_hi:
                return "price_out_of_range"
            if not c.id_lo <= e["order_id" if kind == "add" else "new_order_id"] <= c.id_hi:
                return "id_out_of_range"
        existing = self._find(e["order_id"])
        if kind == "add":
            if existing:
                return "duplicate_order_id"
            return "capacity_exhausted" if len(self.orders) >= c.max_orders else None
        if existing is None:
            return "unknown_order"
        if kind == "reduce" and e["quantity"] > existing.remaining:
            return "over_reduction"
        if kind == "replace" and e["new_order_id"] != e["order_id"] and self._find(e["new_order_id"]):
            return "duplicate_order_id"
        return None

    def export(self) -> dict[str, Any]:
        def side(name: str, descending: bool) -> list[dict[str, Any]]:
            levels = []
            for price in sorted(self._prices(name), reverse=descending):
                queue = [o for o in self.orders if o.side == name and o.price == price]
                levels.append(
                    {
                        "price": str(price),
                        "quantity": str(sum(o.remaining for o in queue)),
                        "orders": [[str(o.id), str(o.remaining)] for o in queue],
                    }
                )
            return levels

        return {"bids": side("bid", True), "asks": side("ask", False)}


NUMERIC = ("seq", "order_id", "new_order_id", "price", "quantity")


def decode(line: str) -> dict[str, Any]:
    raw = json.loads(line)
    return {k: int(v) if k in NUMERIC else v for k, v in raw.items()}


def dumps(value: Any) -> str:
    return json.dumps(value, separators=(",", ":"))


def replay(lines: Iterable[str], config: Config, every: bool) -> Iterable[str]:
    book = OracleBook(config)
    for line in lines:
        if not line.strip():
            continue
        event = decode(line)
        outcome, flags = book.apply(event)
        if every:
            yield dumps({"seq": str(event["seq"]), "outcome": outcome, "changed": flags, "book": book.export()})
    yield dumps(book.export())


def main(argv: list[str]) -> int:
    import argparse

    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("trace")
    p.add_argument("--states", choices=("every", "final"), default="final")
    p.add_argument("--max-orders", type=int, default=Config.max_orders)
    a = p.parse_args(argv)
    with open(a.trace, encoding="utf-8") as f:
        for out in replay(f, Config(max_orders=a.max_orders), a.states == "every"):
            print(out)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
