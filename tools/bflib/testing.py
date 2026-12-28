"""Build and correctness gates. A gate that discovers zero tests is a failure."""

from __future__ import annotations

import os
import re
import tempfile
import time
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from pathlib import Path

from reference import oracle, random_trace

from .common import ARTIFACTS, BUILD, ROOT, BfError, evidence, guard, jobs, run, venv_python


def build(preset: str) -> None:
    guard(need_disk=1 << 30, need_mem=1 << 30)
    # Reconfiguring is cheap and picks up new sources.
    run(["cmake", "--preset", preset], capture=True)
    done = run(["cmake", "--build", "--preset", preset, "-j", str(jobs())], timeout=900, capture=True, check=False)
    if done.returncode != 0:
        errors = [line for line in done.stdout.splitlines() if re.search(r"error|undefined reference", line)]
        raise BfError("build failed:\n" + "\n".join(errors[:30] or done.stdout.splitlines()[-30:]))
    print(f"build {preset}: ok")


def ctest(preset: str, pattern: str) -> dict:
    """Runs matching test binaries in parallel and sums what they actually report."""
    build(preset)
    done = run(["ctest", "--test-dir", BUILD / preset, "-R", pattern, "-j", str(jobs()), "-V", "--no-tests=error"],
               timeout=900, capture=True, check=False)
    found = re.findall(r'BFTEST \{"tests":(\d+),"failed":(\d+),"checks":(\d+)\}', done.stdout)
    total = {"binaries": len(found), "tests": sum(int(f[0]) for f in found), "failed": sum(int(f[1]) for f in found),
             "checks": sum(int(f[2]) for f in found)}
    if done.returncode != 0 or total["tests"] == 0 or total["failed"]:
        raise BfError(f"{pattern} on {preset} failed: {total}\n" + "\n".join(
            line for line in done.stdout.splitlines() if re.search(r"CHECK|REQUIRE|FAILED|runtime error|Sanitizer|\*\*\*", line))[:6000])
    print(f"ctest {preset} /{pattern}/: {total}")
    return total


def pytest() -> dict:
    done = run([venv_python(), "-m", "pytest"], capture=True, check=False, timeout=600)
    match = re.search(r"(\d+) passed", done.stdout)
    if done.returncode != 0 or not match:
        raise BfError("pytest failed:\n" + done.stdout[-4000:])
    print(f"pytest: {match[1]} passed")
    return {"tests": int(match[1])}


def unit() -> dict:
    with ThreadPoolExecutor(2) as pool:
        cpp, py = pool.submit(ctest, "debug", "^unit_"), pool.submit(pytest)
        return {"cpp": cpp.result(), "python": py.result()}


def golden() -> dict:
    """Hand-computed expectations, checked against both the Python oracle and the C++ reference."""
    build("debug")
    traces = sorted((ROOT / "tests/golden/traces").glob("*.jsonl"))
    if not traces:
        raise BfError("no golden traces found")
    transitions = 0
    for trace in traces:
        expected = trace.with_suffix(".expected").read_text().splitlines()
        cpp = run([BUILD / "debug/bf_replay", trace, "--states", "every"], capture=True).stdout.splitlines()
        py = list(oracle.replay(trace.read_text().splitlines(), oracle.Config(), True))
        for name, actual in (("c++", cpp), ("python", py)):
            if actual != expected:
                at = next((i for i, (a, b) in enumerate(zip(actual, expected)) if a != b), min(len(actual), len(expected)))
                raise BfError(f"{trace.name}: {name} diverges at line {at + 1}\n  actual   {actual[at:at + 1]}\n  expected {expected[at:at + 1]}")
        transitions += len(expected) - 1
    print(f"golden: {len(traces)} traces, {transitions} transitions, both implementations match")
    return {"traces": len(traces), "transitions": transitions}


def _outputs(events: list[dict], capacity: int) -> tuple[list[str], list[str]]:
    text = random_trace.to_jsonl(events)
    with tempfile.NamedTemporaryFile("w", suffix=".jsonl", dir=ARTIFACTS, delete=False) as f:
        f.write(text)
    try:
        cpp = run([BUILD / "debug/bf_replay", f.name, "--states", "every", "--max-orders", str(capacity)], capture=True).stdout.splitlines()
    finally:
        os.unlink(f.name)
    return cpp, list(oracle.replay(text.splitlines(), oracle.Config(max_orders=capacity), True))


def minimize(events: list[dict], fails) -> list[dict]:
    """Greedy delta debugging: drops ever smaller blocks while the divergence persists."""
    size = max(1, len(events) // 2)
    while True:
        i = 0
        while i < len(events):
            shorter = events[:i] + events[i + size:]
            if shorter and fails(shorter):
                events = shorter
            else:
                i += size
        if size == 1:
            return events
        size //= 2


def _seed(seed: int) -> dict:
    capacity = 24
    events = random_trace.generate(seed, max_orders=capacity)
    cpp, py = _outputs(events, capacity)
    if cpp == py:
        outcomes: dict[str, int] = {}
        for line in py[:-1]:
            name = line.split('"outcome":"', 1)[1].split('"', 1)[0]
            outcomes[name] = outcomes.get(name, 0) + 1
        return {"seed": seed, "ok": True, "outcomes": outcomes}

    def fails(candidate: list[dict]) -> bool:
        a, b = _outputs(candidate, capacity)
        return a != b

    small = minimize(events, fails)
    path = ARTIFACTS / "divergence" / f"seed{seed}.jsonl"
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(random_trace.to_jsonl(small))
    return {"seed": seed, "ok": False, "minimized": str(path), "events": len(small)}


def differential(seeds: int) -> dict:
    """Every transition, full state, Python oracle against C++ reference, sharded across cores."""
    started = time.time()
    build("debug")
    ARTIFACTS.mkdir(exist_ok=True)
    with ProcessPoolExecutor(jobs()) as pool:
        results = list(pool.map(_seed, range(1, seeds + 1), chunksize=4))
    bad = [r for r in results if not r["ok"]]
    if bad or not results:
        raise BfError(f"differential divergence, minimized traces: {bad[:5]}")
    outcomes: dict[str, int] = {}
    for r in results:
        for k, v in r["outcomes"].items():
            outcomes[k] = outcomes.get(k, 0) + v
    unseen = set(("applied", "no_book_change", "zero_quantity", "unknown_order", "duplicate_order_id", "over_reduction",
                  "capacity_exhausted")) - outcomes.keys()
    if unseen:
        raise BfError(f"generator never produced outcomes {sorted(unseen)}; the gate would be hollow")
    report = {"seeds": seeds, "transitions": sum(outcomes.values()), "outcomes": outcomes, "mismatches": 0}
    evidence("P03", "differential", report, started)
    print(f"differential: {report}")
    return report
