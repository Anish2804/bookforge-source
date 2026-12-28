"""Build and correctness gates. A gate that discovers zero tests is a failure."""

from __future__ import annotations

import json
import os
import re
import tempfile
import time
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from pathlib import Path

from reference import oracle, random_trace

from .common import ARTIFACTS, BUILD, EXIT_USAGE, ROOT, BfError, build_tree, evidence, guard, jobs, run, venv_python


def build(preset: str) -> None:
    guard(need_disk=1 << 30, need_mem=1 << 30)
    if preset == "wasm" and not (ROOT / ".tools/emsdk/upstream/emscripten").is_dir():
        raise BfError("Emscripten is not installed in .tools/emsdk; docs/portable.md has the commands", EXIT_USAGE)
    with build_tree(preset):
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


def sanitize() -> dict:
    """The C++ suite under AddressSanitizer and UndefinedBehaviorSanitizer, then the threaded feed lab under ThreadSanitizer."""
    from .data import generate

    started = time.time()
    total = ctest("asan", "^unit_")
    build("tsan")
    build("release")  # provides the generator
    trace, _ = generate("balanced", 73, 50_000)
    for transport in ("unicast", "multicast"):
        # This kernel's address randomization exceeds what GCC 13's runtime can map, so it is off for this process only.
        done = run(["setarch", "-R", BUILD / "tsan/bf_feedlab", trace, "--transport", transport, "--rate", "100000", "--loss-a", "50000", "--reorder", "50000"],
                   capture=True, check=False, timeout=120)
        if done.returncode != 0 or "ThreadSanitizer" in done.stderr:
            raise BfError(f"ThreadSanitizer, {transport}:\n{done.stderr[:4000]}")
    evidence("P01", "sanitize", {"sanitizers": ["address", "undefined"], "thread_sanitizer": "bf_feedlab, unicast and multicast", **total}, started)
    print("tsan feedlab: no reports")
    return total


def coverage() -> dict:
    started = time.time()
    for stale in (BUILD / "coverage").rglob("*.gcda"):  # counters accumulate across runs
        stale.unlink()
    total = ctest("coverage", "^unit_")
    out = BUILD / "coverage/summary.json"
    run([venv_python(), "-m", "gcovr", "--root", ROOT, "--filter", "include/", "--filter", "src/", "--json-summary", out, BUILD / "coverage"], capture=True)
    summary = json.loads(out.read_text())
    files = {f["filename"]: f["line_percent"] for f in summary["files"]}
    report = {"line_percent": summary["line_percent"], "branch_percent": summary["branch_percent"], "scope": "include/ and src/ under unit tests", "files": files, **total}
    evidence("P01", "coverage", report, started)
    print(f"coverage: {report['line_percent']}% lines, {report['branch_percent']}% branches; lowest {sorted(files.items(), key=lambda f: f[1])[:3]}")
    return report


def lint() -> None:
    """clang-tidy with .clang-tidy; every finding is an error.

    Layout templates are analysed through generated candidates that together use every policy.
    The test matrix instantiates dozens of books, so it skips only the path-sensitive analyzer.
    """
    from forge import registry
    from forge.builder import OUT, SOURCES, configure, policy_cover

    with build_tree("clang"):
        run(["cmake", "--preset", "clang"], capture=True)
    layouts = registry.enumerate_all()
    configure(layouts)
    plain = sorted([*(ROOT / "src").rglob("*.cpp"), *(ROOT / "apps").glob("*.cpp"), *(ROOT / "bench/baselines").glob("*.cpp")])
    work = [(ROOT / "tests/unit/test_layouts.cpp", BUILD / "clang", ["--checks=-clang-analyzer-*"]),
            *((SOURCES / f"{x.code_key}.cpp", OUT, []) for x in policy_cover(layouts)), *((u, BUILD / "clang", []) for u in plain)]
    tidy = Path(venv_python()).parent / "clang-tidy"

    def check(item: tuple[Path, Path, list[str]]):
        unit, database, extra = item
        return run([tidy, "--quiet", f"--config-file={ROOT / '.clang-tidy'}", *extra, "-p", database, unit], capture=True, check=False)

    with ThreadPoolExecutor(jobs()) as pool:
        results = list(pool.map(check, work))
    bad = {line for r in results for line in r.stdout.splitlines() if re.search(r"(error|warning): ", line)}
    if bad or any(r.returncode for r in results):
        raise BfError(f"clang-tidy: {len(bad)} findings\n" + "\n".join(sorted(bad)[:60] or [r.stderr[-1500:] for r in results if r.returncode][:2]))
    print(f"lint: {len(work)} translation units clean")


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
