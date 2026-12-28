"""Independent decoder for the MoldUDP64 and ITCH 5.0 subset, written from the specifications.

It shares no tables with the C++ decoder: layouts here are struct formats, there they are offsets.
decode_capture() prints exactly what apps/bf_wire.cpp prints.
"""

from __future__ import annotations

import struct

DAY_NS = 86_400 * 10**9
MAX_PRICE = 200_000 * 10_000
HEAD = ">cHH6s"
BODIES = {"S": "c", "R": "8sccIcc2scccccIc", "H": "8scc4s", "Y": "8sc", "L": "4s8sccc", "V": "QQQ", "W": "c", "K": "8sIcI",
          "A": "QcI8sI", "F": "QcI8sI4s", "E": "QIQ", "C": "QIQcI", "X": "QI", "D": "Q", "U": "QQII",
          "P": "QcI8sIQ", "Q": "Q8sIQc", "B": "Q", "I": "QQc8sIIIcc", "N": "8sc"}
STATUS = {b"H": 2, b"P": 2, b"Q": 3, b"T": 1}


class Refused(Exception):
    pass


def _check(ok: bool, reason: str) -> None:
    if not ok:
        raise Refused(reason)


def decode_message(b: bytes) -> str:
    _check(len(b) > 0, "empty")
    kind = chr(b[0])
    _check(kind in BODIES, "unsupported_type")
    layout = HEAD + BODIES[kind]
    _check(len(b) == struct.calcsize(layout), "wrong_length")
    _, locate, _, raw_ns, *f = struct.unpack(layout, b)
    ns = int.from_bytes(raw_ns, "big")
    _check(ns < DAY_NS, "bad_timestamp")
    e = {"kind": 0, "id": 0, "new": 0, "side": 0, "price": 0, "qty": 0, "reason": 0, "status": 0}
    symbol, match, tail, prices = None, 0, "", []
    if kind in "AF":
        _check(f[1] in (b"B", b"S"), "bad_side")
        e |= {"kind": 1, "id": f[0], "side": int(f[1] == b"S"), "qty": f[2], "price": f[4]}
        symbol, prices = f[3], [f[4]]
    elif kind in "EC":
        if kind == "C":
            _check(f[3] in (b"Y", b"N"), "bad_printable")
            prices, tail = [f[4]], f" printable={int(f[3] == b'Y')} at={f[4]}"
        e |= {"kind": 2, "id": f[0], "qty": f[1], "reason": 2}
        match = f[2]
    elif kind == "X":
        e |= {"kind": 2, "id": f[0], "qty": f[1], "reason": 1}
    elif kind == "D":
        e |= {"kind": 3, "id": f[0]}
    elif kind == "U":
        e |= {"kind": 4, "id": f[0], "new": f[1], "qty": f[2], "price": f[3]}
        prices = [f[3]]
    elif kind == "P":
        e |= {"kind": 7, "qty": f[2], "price": f[4]}
        symbol, match, prices = f[3], f[5], [f[4]]
    elif kind == "H":
        _check(f[1] in STATUS, "bad_status")
        e |= {"kind": 6, "status": STATUS[f[1]]}
        symbol = f[0]
    elif kind == "S":
        _check(f[0] in (b"O", b"S", b"Q", b"M", b"E", b"C"), "bad_system_code")
    elif kind == "R":
        symbol = f[0]
    elif kind == "Q":
        symbol, match = f[1], f[3]
    elif kind == "B":
        match = f[0]
    _check(all(p <= MAX_PRICE for p in prices), "price_out_of_range")
    _check(locate != 0 or kind not in "AFECXDUPHRQB", "zero_locate")
    text = f"{kind} locate={locate} ns={ns}"
    if e["kind"]:
        text += "".join(f" {k}={v}" for k, v in e.items())
    if kind == "S":
        text += f" code={f[0].decode()}"
    if symbol is not None:
        text += f" symbol={symbol.hex()}"
    return text + (f" match={match}" if match else "") + tail


def split_frame(d: bytes) -> tuple[int, int, list[bytes]]:
    """(kind, first sequence, messages); kind is 0 data, 1 heartbeat, 2 end of session."""
    _check(len(d) >= 20, "short_header")
    first, count = struct.unpack_from(">QH", d, 10)
    if count in (0, 0xFFFF):
        _check(len(d) == 20, "trailing_bytes")
        return (1 if count == 0 else 2), first, []
    _check(first + count < 1 << 64, "sequence_overflow")
    messages, rest = [], d[20:]
    for _ in range(count):
        _check(len(rest) >= 2, "truncated_block")
        size = int.from_bytes(rest[:2], "big")
        _check(len(rest) - 2 >= size, "truncated_block")
        messages.append(rest[2:2 + size])
        rest = rest[2 + size:]
    _check(not rest, "trailing_bytes")
    return 0, first, messages


def decode_capture(datagrams: list[bytes]) -> list[str]:
    out = []
    for d in datagrams:
        try:
            kind, first, messages = split_frame(d)
        except Refused as r:
            out.append(f"frame error {r}")
            continue
        out.append(f"frame {kind} first={first} count={len(messages)}")
        for seq, m in enumerate(messages, first):
            try:
                out.append(f"{seq} {decode_message(m)}")
            except Refused as r:
                out.append(f"{seq} error {r}")
    return out


def _message(rng) -> bytes:
    """A mostly valid message: field values are chosen near their limits."""
    kind = rng.choice(list(BODIES))
    code = {"S": b"OSQMECZ", "H": b"HPQTZ", "C": b"YNZ", "A": b"BSZ", "F": b"BSZ", "P": b"B"}
    values = []
    for c in BODIES[kind].replace("8s", "8").replace("4s", "4").replace("2s", "2"):
        if c in "842":
            values.append(rng.choice([b"SIMA    ", b"\xff\x00AB CD ", b"TEST    "])[:int(c)])
        elif c == "c":
            values.append(bytes([rng.choice(code.get(kind, b"NY "))]))
        elif c == "I":
            values.append(rng.choice([0, 1, 100, 10**6, MAX_PRICE, MAX_PRICE + 1, 2**32 - 1]))
        else:
            values.append(rng.choice([0, 1, 9001, 2**63, 2**64 - 1]))
    ns = rng.choice([0, 1, 34_200 * 10**9, DAY_NS - 1, DAY_NS]) if rng.random() < 0.2 else rng.randrange(DAY_NS)
    return struct.pack(HEAD + BODIES[kind], kind.encode(), rng.choice([0, 1, 1, 1, 65535]), 0, ns.to_bytes(6, "big"), *values)


def random_capture(rng, frames: int) -> list[bytes]:
    """Frames that are valid, then damaged half of the time by one edit."""
    out = []
    for _ in range(frames):
        messages = [_message(rng) if rng.random() < 0.98 else b"" for _ in range(rng.randrange(6))]
        first = rng.choice([1, 101, 2**64 - 3, rng.randrange(2**63)])
        count = rng.choice([0xFFFF, 0]) if not messages else len(messages)
        d = bytearray(b"DEMO000001" + struct.pack(">QH", first, count) + b"".join(struct.pack(">H", len(m)) + m for m in messages))
        if rng.random() < 0.5:
            at = rng.randrange(len(d))
            match rng.randrange(4):
                case 0: d[at] ^= 1 << rng.randrange(8)
                case 1: del d[at:]
                case 2: d[at:at] = bytes([rng.randrange(256)])
                case 3: del d[at]
        out.append(bytes(d))
    return out
