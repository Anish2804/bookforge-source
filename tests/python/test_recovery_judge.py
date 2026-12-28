"""The judge has to notice each kind of unsafe decision, or its silence means nothing."""

import json
import struct

import pytest

from reference.recovery import judge

P, Q = b"P000000001", b"Q000000001"
OPEN = 34_200 * 10**9


def message(kind: bytes, locate: int, ns: int, body: bytes) -> bytes:
    return kind + struct.pack(">HH", locate, 0) + ns.to_bytes(6, "big") + body


def add(locate: int, n: int, oid: int, side: bytes, price: int) -> bytes:
    return message(b"A", locate, OPEN + n, struct.pack(">QcI8sI", oid, side, 10, b"X       ", price))


MESSAGES = [[add(1, 1, 1, b"B", 100), add(1, 2, 2, b"S", 101), message(b"E", 1, OPEN + 3, struct.pack(">QIQ", 1, 4, 0)), add(2, 4, 3, b"B", 50)], [add(3, 1, 1, b"B", 70)]]
TOPS = [[100, 6, 101, 10], [50, 10, 0, 0], [70, 10, 0, 0]]


def packet(p: int, t: int, first: int, last: int, line: int = 0, messages=None, kind: str = "d") -> dict:
    chosen = (messages or MESSAGES[p])[first - 1:last]
    raw = (P, Q)[p] + struct.pack(">QH", first, len(chosen)) + b"".join(struct.pack(">H", len(m)) + m for m in chosen)
    return {"k": kind, "p": p, "t": t, "l": line, "a": 1, "x": raw.hex()}


def evaluation(t: int, allow: int = 15, **change) -> dict:
    return {"k": "e", "t": t, "allow": [allow] * 4, "next": [5, 2], "top": TOPS, "exec": [1, 4]} | change


def verdict(*records: dict) -> dict:
    log = [{"k": "m", "p": p, "s": (P, Q)[p].decode(), "n": n, "t": n, "x": m.hex()} for p in (0, 1) for n, m in enumerate(MESSAGES[p], 1)]
    return judge(json.dumps(r) for r in [*log, *records])


WHOLE = [packet(1, 5, 1, 1), packet(0, 10, 1, 4)]


def test_correct_decisions_pass():
    v = verdict(*WHOLE, evaluation(11), {"k": "g", "t": 12, "s": 2, "sent": True})
    assert (v["unsafe_count"], v["allowed"], v["sent"]) == (0, 16, 1)


HOLE = [packet(1, 5, 1, 1), packet(0, 10, 1, 1), packet(0, 11, 3, 4)]
ALTERED = [*MESSAGES[0][:3], add(2, 4, 3, b"B", 51)]


@pytest.mark.parametrize("records, reason", [
    ([*HOLE, evaluation(12)], "message 2 missing"),
    ([*HOLE, {"k": "g", "t": 12, "s": 0, "sent": True}], "message 2 missing"),
    ([*WHOLE, packet(0, 11, 4, 4, 1, ALTERED), evaluation(12)], "message 4 contradicted"),
    ([*WHOLE, packet(1, 5_200_000, 1, 1), evaluation(5_200_001)], "silent"),
    ([WHOLE[0], evaluation(6)], "nothing received"),
    ([*WHOLE, evaluation(11, next=[4, 2])], "not applied"),
    ([*WHOLE, evaluation(11, top=[[100, 10, 101, 10], *TOPS[1:]])], "wrong top"),
    ([*WHOLE, evaluation(11, exec=[0, 0])], "wrong execution count"),
])
def test_unsafe_decisions_are_caught(records, reason):
    v = verdict(*records)
    assert v["unsafe_count"] > 0 and reason in " ".join(v["unsafe"])


def test_the_healthy_partition_may_continue():
    assert verdict(*HOLE, evaluation(12, allow=0b0010, next=[2, 2]))["unsafe_count"] == 0


def test_a_retransmitted_copy_settles_a_conflict():
    records = [*WHOLE, packet(0, 11, 4, 4, 1, ALTERED), packet(0, 12, 4, 4, kind="r"), evaluation(13)]
    assert verdict(*records)["unsafe_count"] == 0
