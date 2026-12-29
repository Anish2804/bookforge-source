"""Installs a package beside earlier ones and switches between them in one step.

ROOT/releases/<id>   unpacked and verified, never changed afterwards
ROOT/current         symbolic link; replacing it is the whole switch
ROOT/state           data of the service, shared by all releases
ROOT/work            generated datasets and scratch files, can be deleted
ROOT/backups         the catalog as it was before each switch
"""

from __future__ import annotations

import hashlib
import json
import os
import shutil
import subprocess
import tarfile
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

from .common import BfError


def check_sums(directory: Path) -> int:
    """Every file is listed with its digest, and nothing else is there."""
    listed = dict(line.split("  ", 1)[::-1] for line in (directory / "SHA256SUMS").read_text().splitlines())
    present = {p.relative_to(directory).as_posix() for p in directory.rglob("*") if p.is_file() and ".venv" not in p.relative_to(directory).parts} - {"SHA256SUMS"}
    if extra := sorted(present ^ listed.keys()):
        raise BfError(f"files missing from or added to the release: {extra[:5]}")
    if bad := [n for n in present if hashlib.sha256((directory / n).read_bytes()).hexdigest() != listed[n]]:
        raise BfError(f"files differ from their digest: {sorted(bad)[:5]}")
    return len(present)


def _tool(release: Path, *argv: str | Path, check: bool = True) -> subprocess.CompletedProcess[str]:
    done = subprocess.run([str(release / "tools/bf"), *map(str, argv)], capture_output=True, text=True, timeout=120, check=False)
    if check and done.returncode:
        raise BfError(f"{release.name}: bf {argv[0]} failed: {(done.stderr or done.stdout)[-800:]}")
    return done


def _smoke(release: Path) -> None:
    """The programs run on this machine, and the page is whole. A release that fails is never switched to."""
    done = subprocess.run([str(release / "build/release/bf_replay"), str(release / "tests/golden/traces/fifo_demo.jsonl"), "--states", "every"], capture_output=True, text=True, timeout=60, check=False)
    if done.returncode or not done.stdout:
        raise BfError(f"{release.name}: the engine does not run here: {done.stderr[-400:]}")
    _tool(release, "--version")
    if not all((release / "build/web" / n).is_file() for n in ("index.html", "engine/bookforge.wasm")):
        raise BfError(f"{release.name}: the page is incomplete")
    with tempfile.TemporaryDirectory() as tmp, open(Path(tmp) / "log", "w+") as log:
        service = subprocess.Popen([str(release / "tools/bf"), "service", "--data", f"{tmp}/data", "run", "--port", "0", "--session-file", f"{tmp}/session"], cwd=release, stdout=subprocess.PIPE, stderr=log, text=True)
        try:
            line = service.stdout.readline()
            if not line or not _ready(json.loads(line)["url"]):
                raise BfError(f"{release.name}: the service does not start here: {(Path(tmp) / 'log').read_text()[-600:]}")
        finally:
            service.terminate()
            service.wait(20)
            service.stdout.close()
    check_sums(release)  # running it changed nothing


def _ready(url: str) -> bool:
    for _ in range(50):
        try:
            with urllib.request.urlopen(f"{url}/health/ready", timeout=3) as r:
                return r.status == 200
        except urllib.error.HTTPError:
            return False
        except OSError:
            time.sleep(0.1)
    return False


def current(root: Path) -> Path | None:
    link = root / "current"
    return link.resolve() if link.is_symlink() else None


def _history(root: Path) -> list[dict]:
    path = root / "history.json"
    return json.loads(path.read_text()) if path.is_file() else []


def _switch(root: Path, to: Path, action: str, backup: str | None) -> None:
    before = current(root)
    history = [*_history(root), {"at_unix": int(time.time()), "action": action, "from": before.name if before else None, "to": to.name, "catalog_backup": backup}]
    partial = root / "history.json.partial"
    partial.write_text(json.dumps(history, indent=1) + "\n")
    partial.replace(root / "history.json")
    link = root / "current.partial"
    link.unlink(missing_ok=True)
    link.symlink_to(Path("releases") / to.name)
    os.replace(link, root / "current")


def _backup(root: Path, release: Path | None) -> str | None:
    if release is None or not (root / "state/catalog.db").is_file():
        return None
    (root / "backups").mkdir(exist_ok=True)
    target = root / "backups" / f"{release.name}-{time.time_ns()}.db"
    _tool(release, "service", "--data", root / "state", "backup", target)
    return target.name


def install(archive: Path, root: Path, expected_sha256: str | None = None) -> Path:
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    if expected_sha256 and digest != expected_sha256:
        raise BfError(f"{archive.name} has another digest than announced")
    (root / "releases").mkdir(parents=True, exist_ok=True)
    partial = root / "releases/.unpacking"
    shutil.rmtree(partial, ignore_errors=True)
    try:
        with tarfile.open(archive) as tar:
            tar.extractall(partial, filter="data")  # refuses links and paths that leave the directory
        inner = list(partial.iterdir())
        if len(inner) != 1 or not (inner[0] / "release.json").is_file():
            raise BfError(f"{archive.name} is not a BookForge package")
        check_sums(inner[0])
        release = root / "releases" / f"{json.loads((inner[0] / 'release.json').read_text())['version']}-{digest[:12]}"
        fresh = not release.exists()
        if fresh:
            inner[0].rename(release)
        try:
            subprocess.run(["uv", "sync", "--locked", "--no-dev", "--quiet", "--project", str(release)], env={k: v for k, v in os.environ.items() if k != "VIRTUAL_ENV"}, check=True, capture_output=True, text=True, timeout=600)
            _smoke(release)
        except (BfError, subprocess.SubprocessError, OSError) as e:
            if fresh:
                shutil.rmtree(release)
            raise BfError(f"not installed, the running release is unchanged: {getattr(e, 'stderr', None) or e}") from e
    except (tarfile.TarError, EOFError, OSError) as e:
        raise BfError(f"{archive.name} cannot be unpacked: {e}") from e
    finally:
        shutil.rmtree(partial, ignore_errors=True)
    if release != current(root):
        _switch(root, release, "install", _backup(root, current(root)))
    return release


def rollback(root: Path) -> Path:
    """Back to the release before the last switch. If it cannot read today's catalog, the catalog saved at that switch returns
    and finished results are added to it again from their manifests."""
    now, history = current(root), _history(root)
    last = next((h for h in reversed(history) if now and h["to"] == now.name and h["action"] == "install"), None)
    if last is None or last["from"] is None:
        raise BfError("there is no earlier release to return to")
    earlier, state = root / "releases" / last["from"], root / "state"
    check_sums(earlier)
    _smoke(earlier)
    backup = None
    if (state / "catalog.db").is_file():
        backup = _backup(root, now)
        opened = _tool(earlier, "service", "--data", state, "rebuild", check=False)
        if opened.returncode and "this version knows" in opened.stderr and last["catalog_backup"]:
            aside = state / f"replaced-{time.time_ns()}"
            aside.mkdir()
            for p in state.glob("catalog.db*"):
                p.rename(aside / p.name)
            _tool(earlier, "service", "--data", state, "restore", root / "backups" / last["catalog_backup"])
            _tool(earlier, "service", "--data", state, "rebuild")
        elif opened.returncode:
            raise BfError(f"the earlier release cannot open the catalog, so nothing was switched: {opened.stderr[-400:]}")
    _switch(root, earlier, "rollback", backup)
    return earlier
