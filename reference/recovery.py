"""Independent judge of the recovery laboratory.

Reads only a run's log: what was published, what each packet carried and when it arrived, and what
the engine allowed. From the packets it derives what a receiver could know at each moment, and from
the published messages what the right answers were. It shares no code with the C++ engine.

An allowed decision is unsafe if, given the packets received so far, an input was known to be
incomplete, contradicted or silent, or if the values offered differ from the published truth.
"""

from __future__ import annotations

import json
import struct
import zlib
from bisect import bisect_right
from collections import Counter
from typing import Any, Iterable

from .itch import Refused, split_frame
from .oracle import Config, OracleBook

SILENCE_NS = 5_000_000
TICK_NS = 100_000  # the engine looks at the clock this often
WINDOW_NS = 2_000_000
POLICIES = ("global", "dependent", "dependent_history", "global_history")
KEEPS_HISTORY = {"dependent_history", "global_history"}
STRATEGIES = ("alfa_top", "gamma_top", "alfa_gamma_spread", "alfa_executions")
INPUTS = ((0,), (1,), (0, 1), (0,))        # partitions
TOPS = ((0,), (2,), (0, 2), ())            # positions in the logged "top" list
EXECUTIONS = 3


def _event(b: bytes) -> tuple[int, int, dict[str, Any] | None]:
    """(locate, exchange time, book event) of a published message."""
    kind, locate, ns = chr(b[0]), int.from_bytes(b[1:3], "big"), int.from_bytes(b[5:11], "big")
    if kind == "A":
        oid, side, qty, _, price = struct.unpack(">QcI8sI", b[11:])
        return locate, ns, {"kind": "add", "order_id": oid, "side": "bid" if side == b"B" else "ask", "quantity": qty, "price": price}
    if kind in "EX":
        oid, qty = struct.unpack(">QI", b[11:23])
        return locate, ns, {"kind": "reduce", "order_id": oid, "quantity": qty, "executed": kind == "E"}
    if kind == "D":
        return locate, ns, {"kind": "delete", "order_id": int.from_bytes(b[11:19], "big")}
    if kind == "U":
        old, new, qty, price = struct.unpack(">QQII", b[11:])
        return locate, ns, {"kind": "replace", "order_id": old, "new_order_id": new, "quantity": qty, "price": price}
    return locate, ns, None


class Truth:
    """The published session, replayed into oracle books as far as asked."""

    def __init__(self, messages: list[tuple[int, bytes]], locates: tuple[int, ...]):
        self.published_at = [t for t, _ in messages]
        self.raw = [b for _, b in messages]
        self.events = [_event(b) for b in self.raw]
        self.books = {i: OracleBook(Config()) for i in locates}
        self.next = 1
        self.executions = [(ns, e["quantity"]) for locate, ns, e in self.events if locate == 1 and e and e.get("executed")]
        self.execution_ns = [ns for ns, _ in self.executions]
        self._tops: dict[int, list[int]] = {}

    def advance(self, until: int) -> None:
        for locate, _, event in self.events[self.next - 1:until - 1]:
            if event:
                outcome, _ = self.books[locate].apply(event)
                assert outcome == "applied", outcome
                self._tops.pop(locate, None)
        self.next = max(self.next, until)

    def top(self, locate: int) -> list[int]:
        if locate not in self._tops:
            out = []
            for side, best in (("bid", max), ("ask", min)):
                orders = [o for o in self.books[locate].orders if o.side == side]
                price = best((o.price for o in orders), default=0)
                out += [price, sum(o.remaining for o in orders if o.price == price)]
            self._tops[locate] = out
        return self._tops[locate]

    def window(self, until: int) -> list[int]:
        now = max((ns for _, ns, _ in self.events[max(0, until - 4):until - 1]), default=0)
        low, high = bisect_right(self.execution_ns, now - WINDOW_NS), bisect_right(self.execution_ns, now)
        return [high - low, sum(q for _, q in self.executions[low:high])]


def read_snapshot(b: bytes) -> dict[str, Any] | None:
    """The snapshot format, decoded from its description. None when it cannot be trusted."""
    if len(b) < 52 or b[:8] != b"BFSNAP01" or zlib.crc32(b[:-4]) != int.from_bytes(b[-4:], "big"):
        return None
    _, detail, _, session, nxt, _, _, count = struct.unpack(">HBB10sQQQH", b[8:48])
    if detail != 1:
        return None
    at, books = 48, {}
    for _ in range(count):
        locate, _, _, bids, asks = struct.unpack_from(">H8sBII", b, at)
        at += 19
        sides = []
        for n in (bids, asks):
            levels = []
            for _ in range(n):
                price, total, orders = struct.unpack_from(">iQI", b, at)
                at += 16
                queue = [struct.unpack_from(">QI", b, at + 12 * i) for i in range(orders)]
                at += 12 * orders
                levels.append({"price": str(price), "quantity": str(total), "orders": [[str(i), str(q)] for i, q in queue]})
            sides.append(levels)
        books[locate] = {"bids": sides[0], "asks": sides[1]}
    assert at == len(b) - 4, "snapshot length"
    return {"session": session.decode(), "next": nxt, "books": books}


class Evidence:
    """What one partition's packets prove, updated packet by packet."""

    def __init__(self, sessions: dict[str, Truth]):
        self.sessions = sessions
        self.session = next(iter(sessions))
        self.retired: set[str] = set()
        self._reset()
        self.heard = None

    def _reset(self) -> None:
        self.copies: dict[int, bytes] = {}
        self.trusted: set[int] = set()
        self.wrong: set[int] = set()    # copies disagree, or the only copy is not what was published
        self.missing: set[int] = set()
        self.announced, self.floor, self.foreign = 1, 1, False

    @property
    def truth(self) -> Truth:
        return self.sessions[self.session]

    def _announce(self, until: int) -> None:
        self.missing.update(s for s in range(max(self.announced, self.floor), until) if s not in self.copies)
        self.announced = max(self.announced, until)

    def packet(self, t: int, raw: bytes, trusted: bool) -> None:
        try:
            _, first, messages = split_frame(raw)
        except Refused:
            return
        session = raw[:10].decode()
        if session != self.session:
            self.foreign |= session not in self.retired
            return
        if not trusted:
            self.heard = t
        for seq, m in enumerate(messages, first):
            if trusted:
                self.trusted.add(seq)
                self.wrong.discard(seq)
            elif seq not in self.trusted and seq >= self.floor and (self.copies.get(seq, m) != m or self.truth.raw[seq - 1] != m):
                self.wrong.add(seq)
            self.copies.setdefault(seq, m)
            self.missing.discard(seq)
        self._announce(first + len(messages))

    def snapshot(self, raw: bytes) -> None:
        s = read_snapshot(raw)
        if s is None or s["session"] != self.session:
            return
        self._announce(s["next"])
        self.floor = max(self.floor, s["next"])
        self.missing = {x for x in self.missing if x >= self.floor}
        self.wrong = {x for x in self.wrong if x >= self.floor}
        self.truth.advance(s["next"])
        if self.truth.next == s["next"]:  # the oracle cannot run backwards
            for locate, book in s["books"].items():
                assert book == self.truth.books[locate].export(), f"snapshot at {s['next']} differs from the published state"

    def trust(self) -> None:
        self.retired.add(self.session)
        self.session = next(s for s in self.sessions if s not in self.retired)
        self._reset()

    def doubt(self, t: int) -> str | None:
        if self.heard is None:
            return "nothing received"
        if self.foreign:
            return "unknown session"
        if self.missing:
            return f"message {min(self.missing)} missing"
        if self.wrong:
            return f"message {min(self.wrong)} contradicted"
        if t - self.heard > SILENCE_NS + TICK_NS:
            return "silent"
        return None


def judge(lines: Iterable[str]) -> dict[str, Any]:
    published: list[dict[str, list[tuple[int, bytes]]]] = [{}, {}]
    evidence: list[Evidence] = []
    unsafe: list[str] = []
    counts: Counter[str] = Counter()
    wrong_history: Counter[str] = Counter()
    for line in lines:
        r = json.loads(line)
        k = r["k"]
        if k == "m":
            published[r["p"]].setdefault(r["s"], []).append((r["t"], bytes.fromhex(r["x"])))
            continue
        if not evidence:
            evidence = [Evidence({s: Truth(m, locates) for s, m in published[p].items()}) for p, locates in enumerate(((1, 2), (3,)))]
        if k in "drs":
            e = evidence[r["p"]]
            raw = bytes.fromhex(r["x"])
            if k == "s":
                e.snapshot(raw)
            else:
                e.packet(r["t"], raw, trusted=k == "r")
        elif k == "trust":
            evidence[r["p"]].trust()
        elif k == "g" and r["sent"]:
            counts["sent"] += 1
            for p in INPUTS[r["s"]]:
                if why := evidence[p].doubt(r["t"]):
                    unsafe.append(f"t={r['t']} sent {STRATEGIES[r['s']]}: partition {p} {why}")
        elif k == "e":
            doubts = [e.doubt(r["t"]) for e in evidence]
            for p, e in enumerate(evidence):
                if doubts[p] is None:
                    e.truth.advance(e.announced)
            tops = window = None
            for policy, mask in zip(POLICIES, r["allow"]):
                for s in range(4):
                    if not mask >> s & 1:
                        counts["refused"] += 1
                        continue
                    counts["allowed"] += 1
                    where = f"t={r['t']} {policy} allowed {STRATEGIES[s]}: "
                    if bad := [f"partition {p} {doubts[p]}" for p in INPUTS[s] if doubts[p]]:
                        unsafe.append(where + bad[0])
                        continue
                    if any(r["next"][p] != evidence[p].announced for p in INPUTS[s]):
                        unsafe.append(where + "messages received but not applied")
                    if tops is None:
                        tops = [evidence[0].truth.top(1) if not doubts[0] else None, None, evidence[1].truth.top(3) if not doubts[1] else None]
                    if any(r["top"][i] != tops[i] for i in TOPS[s]):
                        unsafe.append(where + f"wrong top of book {r['top']} against {tops}")
                    if s == EXECUTIONS:
                        window = window or evidence[0].truth.window(evidence[0].announced)
                        if r["exec"] != window:
                            wrong_history[policy] += 1
                            if policy in KEEPS_HISTORY:
                                unsafe.append(where + f"wrong execution count {r['exec']} against {window}")
    return {"unsafe": unsafe[:5], "unsafe_count": len(unsafe), "evaluations": counts["allowed"] + counts["refused"], "allowed": counts["allowed"],
            "sent": counts["sent"], "wrong_history": {p: wrong_history[p] for p in POLICIES},
            "published": [{s: t.published_at for s, t in e.sessions.items()} for e in evidence]}
