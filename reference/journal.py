"""Independent reader of the journal format, written from the layout in src/replay/journal.cpp."""

from __future__ import annotations

import struct
import zlib
from dataclasses import dataclass
from pathlib import Path

KINDS = {1: "datagram", 2: "retransmit", 3: "snapshot", 4: "timer", 5: "session", 6: "rebuild", 7: "loss"}
COMMIT, END = 100, 101


@dataclass(frozen=True)
class Record:
    ordinal: int
    kind: str
    partition: int
    line: int
    at_ns: int
    attempt: int
    data: bytes


def read(directory: Path) -> list[Record]:
    """Every readable input. An unreadable tail ends a segment; what the next one starts with must follow on."""
    out: list[Record] = []
    for number, path in enumerate(sorted(directory.glob("segment-*.bfj"))):
        b = path.read_bytes()
        magic, found, first, _, size = struct.unpack_from(">8sIQBI", b)
        assert magic == b"BFJRNL01" and found == number and first == len(out), path.name
        at = 25 + size
        assert zlib.crc32(b[:at]) == int.from_bytes(b[at:at + 4], "big"), path.name
        at += 4
        while len(b) - at >= 40:
            sync, size, kind, partition, line, _, ordinal, at_ns, attempt = struct.unpack_from(">IIBBBBQQQ", b, at)
            end = at + 36 + size
            if sync != 0xBF4A5231 or end + 4 > len(b) or zlib.crc32(b[at + 4:end]) != int.from_bytes(b[end:end + 4], "big"):
                break
            assert ordinal == len(out), f"{path.name}: input {ordinal} where {len(out)} was due"
            if kind in KINDS:
                out.append(Record(ordinal, KINDS[kind], partition, line, at_ns, attempt, b[at + 36:end]))
            at = end + 4
            if kind == END:
                break
    return out
