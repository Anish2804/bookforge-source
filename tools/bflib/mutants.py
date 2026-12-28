"""P15: defects planted in disposable copies of the source. Each must fail the unit test that guards it."""

from __future__ import annotations

import json
import shutil
import subprocess
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from .common import ARTIFACTS, ROOT, BfError, build_tree, evidence, guard, jobs
from .testing import build

CORE = ("book", "domain", "platform", "recovery", "replay", "wire")


def plant(tree: Path, m: dict) -> None:
    path = tree / m["file"]
    text = path.read_text()
    if text.count(m["old"]) != 1:
        raise BfError(f"mutant {m['name']}: its text occurs {text.count(m['old'])} times in {m['file']}; update configs/mutants.json")
    path.write_text(text.replace(m["old"], m["new"]))


def _attempt(root: Path, m: dict) -> dict:
    """The unchanged core comes from the debug library; only what the mutant touches is compiled again."""
    tree, started = root / m["name"], time.time()
    for part in ("include", "src"):
        shutil.copytree(ROOT / part, tree / part)
    plant(tree, m)
    header = m["file"].startswith("include/")
    sources = [str(p) for d in CORE for p in (tree / "src" / d).glob("*.cpp")] if header else [str(tree / m["file"])]
    flags = ["-std=c++23", "-O1", "-w", f"-I{tree}/include", f"-I{ROOT}/tests", f"-I{ROOT}/bench", *(f"-D{d}" for d in m.get("defines", []))]
    done = subprocess.run(["g++", *flags, str(ROOT / "tests/unit" / f"test_{m['test']}.cpp"), *sources, *([] if header else [str(ROOT / "build/debug/libbf_core.a")]), "-lpthread", "-o", str(tree / "test")], capture_output=True, text=True, timeout=300)
    if done.returncode:
        raise BfError(f"mutant {m['name']} does not compile:\n{done.stderr[-1500:]}")
    try:
        ran = subprocess.run([str(tree / "test")], capture_output=True, text=True, timeout=60)
        outcome = "survived" if ran.returncode == 0 else "failed checks" if "BFTEST" in ran.stdout else "crashed"
        seen = next((line.rsplit(": ", 1)[-1][:120] for line in ran.stderr.splitlines() if "CHECK" in line or "REQUIRE" in line), "")
    except subprocess.TimeoutExpired:
        outcome, seen = "hung", ""
    shutil.rmtree(tree)
    return {"name": m["name"], "file": m["file"], "test": f"unit_{m['test']}", "outcome": outcome, "first_check": seen, "elapsed_s": round(time.time() - started, 1)}


def mutants() -> dict:
    started = time.time()
    guard(need_disk=1 << 30, need_mem=1 << 30)
    build("debug")
    chosen = json.loads((ROOT / "configs/mutants.json").read_text())["mutants"]
    with build_tree("debug"), tempfile.TemporaryDirectory(dir=ARTIFACTS) as tmp, ThreadPoolExecutor(jobs()) as pool:
        rows = list(pool.map(lambda m: _attempt(Path(tmp), m), chosen))
    alive = [r["name"] for r in rows if r["outcome"] == "survived"]
    evidence("P15", "mutants", {"planted": len(rows), "survived": alive, "mutants": rows}, started)
    print(f"mutants: {len(rows) - len(alive)} of {len(rows)} planted defects caught")
    if alive:
        raise BfError(f"planted defects that no test noticed: {alive}")
    return {"planted": len(rows)}
