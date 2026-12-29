"""Paths, bounded subprocesses, resource guard and evidence records."""

from __future__ import annotations

import contextlib
import fcntl
import hashlib
import json
import os
import shutil
import subprocess
import sys
import time
import tomllib
from pathlib import Path
from typing import Any, Sequence

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build"
# Everything a command writes, except builds and evidence. An installed release (ROOT/releases/<id>) must stay as it was signed off,
# so its working files lie beside all releases.
STATE = Path(os.environ["BF_STATE"]) if "BF_STATE" in os.environ else ROOT.parents[1] / "work" if ROOT.parent.name == "releases" else ROOT
ARTIFACTS, DATA = STATE / "artifacts", STATE / "data"
LAB = Path(os.environ.get("BF_LAB", Path.home() / "benchmark-lab"))
GIB = 1 << 30
ROOT_RESERVE, HOME_RESERVE = (int(os.environ.get(name, usual)) * GIB for name, usual in (("BF_SYSTEM_RESERVE_GIB", 15), ("BF_DATA_RESERVE_GIB", 5)))
VERSION: str = tomllib.loads((ROOT / "pyproject.toml").read_text())["project"]["version"]
# Written by `tools/bf package`. An installed release has no repository and no compiler; this file says what it was built from.
RELEASE: dict[str, Any] | None = json.loads((ROOT / "release.json").read_text()) if (ROOT / "release.json").is_file() else None
CONTAINER = os.environ.get("BF_CONTAINER") == "1"

EXIT_FAILED, EXIT_USAGE, EXIT_NOT_IMPLEMENTED, EXIT_RESOURCES = 1, 2, 3, 4


class BfError(Exception):
    def __init__(self, message: str, code: int = EXIT_FAILED):
        super().__init__(message)
        self.code = code


def venv_python() -> str:
    path = ROOT / ".venv/bin/python"
    if not path.exists():
        raise BfError("project venv missing: run `uv sync --locked`", EXIT_USAGE)
    return str(path)


def mem_available() -> int:
    for line in Path("/proc/meminfo").read_text().splitlines():
        if line.startswith("MemAvailable:"):
            return int(line.split()[1]) * 1024
    raise BfError("MemAvailable not reported")


def guard(need_disk: int = 0, need_mem: int = GIB // 2) -> None:
    """Refuses work that would eat into the agreed disk reserves or available memory."""
    for path, reserve in ((Path("/"), ROOT_RESERVE), (ROOT, HOME_RESERVE)):
        free = shutil.disk_usage(path).free
        if free - need_disk < reserve:
            raise BfError(f"disk reserve: {free / GIB:.1f} GiB free, {reserve / GIB:.0f} GiB must remain", EXIT_RESOURCES)
    if mem_available() < need_mem:
        raise BfError(f"memory: {mem_available() / GIB:.1f} GiB available, {need_mem / GIB:.1f} GiB needed", EXIT_RESOURCES)


def jobs() -> int:
    """Physical cores, reduced when memory is tight (about 700 MiB per C++ compile job)."""
    return max(1, min(4, os.cpu_count() or 1, mem_available() // (700 << 20)))


def run(argv: Sequence[str | Path], *, timeout: float = 600, capture: bool = False, check: bool = True,
        cwd: Path = ROOT) -> subprocess.CompletedProcess[str]:
    args = [str(a) for a in argv]
    try:
        done = subprocess.run(args, cwd=cwd, timeout=timeout, text=True, capture_output=capture, check=False)
    except FileNotFoundError as e:
        raise BfError(f"missing executable: {args[0]}") from e
    except subprocess.TimeoutExpired as e:
        raise BfError(f"timed out after {timeout:.0f}s: {' '.join(args[:3])}") from e
    if check and done.returncode != 0:
        if capture:
            sys.stderr.write((done.stdout or "")[-4000:] + (done.stderr or "")[-4000:])
        raise BfError(f"exit {done.returncode}: {' '.join(args[:4])}")
    return done


@contextlib.contextmanager
def build_tree(preset: str):
    """Serializes work on one build directory. Two concurrent configures corrupt each other's Ninja files."""
    BUILD.mkdir(exist_ok=True)
    with open(BUILD / f".{preset}.lock", "w") as f:
        fcntl.flock(f, fcntl.LOCK_EX)
        yield


def git(*args: str) -> str:
    return run(["git", *args], capture=True).stdout.strip()


def source_identity() -> dict[str, Any]:
    if RELEASE:
        return RELEASE["source"]
    dirty = run(["git", "status", "--porcelain"], capture=True).stdout
    diff = run(["git", "diff", "HEAD"], capture=True).stdout
    return {"commit": git("rev-parse", "HEAD"), "branch": git("branch", "--show-current"), "dirty": bool(dirty),
            "diff_sha256": hashlib.sha256((dirty + diff).encode()).hexdigest() if dirty else None}


def redact(value: Any) -> Any:
    """Removes host paths from anything written into committed evidence."""
    if isinstance(value, str):
        return value.replace(str(ROOT), "$REPO").replace(str(STATE), "$STATE").replace(str(LAB), "$LAB").replace(str(Path.home()), "$HOME")
    if isinstance(value, dict):
        return {k: redact(v) for k, v in value.items()}
    if isinstance(value, (list, tuple)):
        return [redact(v) for v in value]
    return value


def write_json(path: Path, value: Any) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    partial = path.with_suffix(path.suffix + ".partial")
    partial.write_text(json.dumps(redact(value), indent=2, sort_keys=False) + "\n", encoding="utf-8")
    partial.replace(path)


def evidence(phase: str, name: str, payload: dict[str, Any], started: float) -> Path:
    path = (ARTIFACTS if RELEASE else ROOT) / "evidence" / phase / f"{name}.json"
    write_json(path, {"phase": phase, "check": name, "command": ["tools/bf", *sys.argv[1:]],
                      "recorded_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
                      "elapsed_s": round(time.time() - started, 2), "source": source_identity(), **payload})
    return path
