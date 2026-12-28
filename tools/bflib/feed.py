"""P08: wire decoding checked against an independent decoder, and the local dual-line UDP lab."""

from __future__ import annotations

import json
import random
import struct
import time
from pathlib import Path

from reference import itch

from .common import ARTIFACTS, BUILD, LAB, BfError, evidence, run
from .testing import build, ctest

# Faults are per million datagrams. `outcome` is what a correct merger must reach without repair.
SCENARIOS: dict[str, list[dict]] = {
    "dual-line": [
        {"name": "clean", "options": {}, "outcome": "complete"},
        {"name": "one-line-loss", "options": {"--loss-a": 50_000}, "outcome": "complete"},
        {"name": "one-line-silent", "options": {"--loss-a": 1_000_000}, "outcome": "complete"},
        {"name": "reorder-and-duplicates", "options": {"--loss-a": 20_000, "--duplicate": 50_000, "--reorder": 50_000}, "outcome": "complete"},
        {"name": "both-lines-lose", "options": {"--loss-a": 50_000, "--loss-b": 50_000, "--reorder": 20_000}, "outcome": "gap"},
        {"name": "cut-datagrams", "options": {"--cut": 50_000}, "outcome": "gap"},
    ]
}


def _write_capture(path: Path, datagrams: list[bytes]) -> None:
    path.write_bytes(b"".join(struct.pack(">I", len(d)) + d for d in datagrams))


def _compare(name: str, datagrams: list[bytes]) -> list[str]:
    path = ARTIFACTS / "wire" / f"{name}.bin"
    path.parent.mkdir(parents=True, exist_ok=True)
    _write_capture(path, datagrams)
    actual = run([BUILD / "debug/bf_wire", path], capture=True).stdout.splitlines()
    expected = itch.decode_capture(datagrams)
    if actual != expected:
        at = next((i for i, (a, b) in enumerate(zip(actual, expected)) if a != b), min(len(actual), len(expected)))
        raise BfError(f"{name}: decoders disagree at line {at + 1}, capture kept in {path}\n  c++    {actual[at:at + 1]}\n  python {expected[at:at + 1]}")
    path.unlink()
    return expected


def _lab_messages() -> list[bytes]:
    data = (LAB / "phase29/datasets/bookforge/synthetic_itch.bin").read_bytes()
    out, at = [], 0
    while at < len(data):
        size = int.from_bytes(data[at:at + 2], "big")
        out.append(data[at + 2:at + 2 + size])
        at += 2 + size
    return out


def wire(seeds: int = 40, frames: int = 500) -> dict:
    started = time.time()
    unit = ctest("debug", "^unit_(wire|merger|net)$")
    lines = [line for seed in range(seeds) for line in _compare(f"seed{seed}", itch.random_capture(random.Random(seed), frames))]
    refusals: dict[str, int] = {}
    types: dict[str, int] = {}
    for line in lines:
        words = line.split()
        if "error" in words[:2]:
            refusals[words[-1]] = refusals.get(words[-1], 0) + 1
        elif words[0] != "frame":
            types[words[1]] = types.get(words[1], 0) + 1
    # Every refusal the decoders can produce must have been exercised, or agreement proves little.
    expected = {"short_header", "truncated_block", "trailing_bytes", "sequence_overflow", "unsupported_type", "wrong_length", "bad_side",
                "bad_status", "bad_system_code", "bad_printable", "price_out_of_range", "bad_timestamp", "zero_locate", "empty"}
    if missing := (expected - refusals.keys()) | (set(itch.BODIES) - types.keys()):
        raise BfError(f"random captures never produced {sorted(missing)}")
    messages = _lab_messages() if (LAB / "phase29/datasets/bookforge/synthetic_itch.bin").is_file() else []
    framed = [b"LAB0000001" + struct.pack(">QH", i + 1, len(part)) + b"".join(struct.pack(">H", len(m)) + m for m in part)
              for i in range(0, len(messages), 30) for part in [messages[i:i + 30]]]
    lab = _compare("lab-fixture", framed) if framed else []
    if bad := [line for line in lab if " error " in line]:
        raise BfError(f"lab fixture refused: {bad[:3]}")
    report = {"unit": unit, "random_frames": seeds * frames, "lines_compared": len(lines), "refusals": dict(sorted(refusals.items())),
              "accepted_by_type": dict(sorted(types.items())), "lab_fixture_messages": len(messages), "disagreements": 0}
    evidence("P08", "wire", report, started)
    print(f"wire: {report['random_frames']} random frames and {len(messages)} lab messages, decoders agree; refusals {report['refusals']}")
    return report


def _judge(case: dict, r: dict) -> list[str]:
    truth, problems = r["hidden_truth"], []
    expect = lambda ok, what: ok or problems.append(what)
    expect(r["reconciled"], "sent datagrams do not equal received plus kernel drops")
    expect(r["state_matches_clean_prefix"], "the book differs from the clean trace at the same sequence")
    expect(not (r["conflicts"] or r["decode_errors"] or r["directory_errors"] or r["rejected"]), "clean copies conflicted or were refused")
    expect(r["delivered"] == r["next"] - 1, "a sequence was delivered twice or skipped")
    expect(r["announced"] == r["messages"] + 1, "the end of the session was not learned")
    if r["kernel_drops"]:  # real loss outside the schedule: only the invariants above can be judged
        return problems + ["the kernel dropped datagrams; lower the rate"]
    expect(r["complete"] == (truth["lost_on_both_lines"] == 0), "completeness disagrees with what was really lost")
    expect(r["complete"] == (case["outcome"] == "complete"), f"expected outcome {case['outcome']}")
    if truth["lost_on_both_lines"]:
        expect(r["gap"]["first"] == truth["first"], "the reported gap is not the first message lost on both lines")
    return problems


def network(scenario: str, seeds: int = 5) -> dict:
    from .data import generate

    started = time.time()
    build("release")
    trace, meta = generate("balanced", 73, 50_000)
    results = []
    for case in SCENARIOS[scenario]:
        for transport in ("unicast", "multicast"):
            for seed in range(1, seeds + 1):
                options = [str(x) for pair in case["options"].items() for x in pair]
                r = json.loads(run([BUILD / "release/bf_feedlab", trace, "--transport", transport, "--seed", str(seed), *options], capture=True, timeout=60).stdout)
                problems = _judge(case, r)
                results.append({"case": case["name"], "seed": seed, "problems": problems, **r})
                if problems:
                    raise BfError(f"{case['name']}/{transport}/seed {seed}: {problems}\n{json.dumps(r)}")
    summary = []
    for case in SCENARIOS[scenario]:
        for transport in ("unicast", "multicast"):
            rs = [r for r in results if r["case"] == case["name"] and r["transport"] == transport]
            total = lambda key: sum(line[key] for r in rs for line in r["lines"])
            summary.append({"case": case["name"], "transport": transport, "runs": len(rs), "complete": sum(r["complete"] for r in rs),
                            "datagrams_built": total("datagrams_built"), "lost_by_schedule": total("lost_by_schedule"), "cut": total("cut"),
                            "sent": total("sent"), "received": total("received"), "kernel_drops": total("kernel_drops"),
                            "messages_lost_on_both_lines": sum(r["hidden_truth"]["lost_on_both_lines"] for r in rs)})
    report = {"scenario": scenario, "dataset": meta, "class": "synthetic", "interface": "loopback, TTL 0", "faults_per_million": SCENARIOS[scenario],
              "summary": summary, "runs": results}
    evidence("P08", f"network-{scenario}", report, started)
    for s in summary:
        print(f"{s['case']:<24}{s['transport']:<10} complete {s['complete']}/{s['runs']}  sent {s['sent']}  received {s['received']}  "
              f"kernel drops {s['kernel_drops']}  lost on both {s['messages_lost_on_both_lines']}")
    return report
