"""P16: a release built from a clean clone, twice, without a network. Both builds must give the same bytes."""

from __future__ import annotations

import gzip
import hashlib
import importlib.metadata
import io
import json
import os
import re
import shutil
import subprocess
import tarfile
import tempfile
import time
import tomllib
from pathlib import Path

from .common import ARTIFACTS, GIB, ROOT, VERSION, BfError, evidence, git, guard, run
from .data import GENERATOR
from .service import ACCEPTED, licence

NAME = f"bookforge-{VERSION}-linux-x86_64"
OUT = ARTIFACTS / "release"
IMAGE = f"bookforge:{VERSION}"
EMSCRIPTEN = "7.0.5"
PROGRAMS = ("bf_replay", "bf_gen", "bf_profile", "bf_portable", "bf_primitives", "bf_corescan", "bf_wire", "bf_feedlab", "bf_recoverylab", "bf_recoverybench", "bf_timetravel", "bf_enginebench", "bf_soak", "bf_reflect")
# Sources a running release reads. Tests, C++ and page sources stay in the repository.
TREES = ("configs", "deploy", "docs", "forge", "reference", "schemas", "service", "tools", "evidence/P04/calibration.json", "evidence/P07/frozen.json", "tests/golden/traces/fifo_demo.jsonl",
         "pyproject.toml", "uv.lock", "requirements.json", "README.md", "LICENSE", *GENERATOR)
# Every client that could download is pointed at a closed port, so a build that needs the network fails.
OFFLINE = {k: "http://127.0.0.1:9" for k in ("http_proxy", "https_proxy", "HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY")} | {"UV_OFFLINE": "1", "npm_config_offline": "true", "PIP_NO_INDEX": "1"}


def _in(clone: Path, *argv: str | Path, timeout: float = 1200) -> None:
    done = subprocess.run([str(a) for a in argv], cwd=clone, env={k: v for k, v in os.environ.items() if k != "VIRTUAL_ENV"} | OFFLINE, capture_output=True, text=True, timeout=timeout, check=False)
    if done.returncode:
        raise BfError(f"clean build, {' '.join(map(str, argv[:4]))}: exit {done.returncode}\n{(done.stdout + done.stderr)[-3000:]}")


def _build(clone: Path) -> None:
    run(["git", "clone", "--quiet", "--no-hardlinks", ROOT, clone])
    run(["git", "-C", clone, "checkout", "--quiet", "--detach", git("rev-parse", "HEAD")])
    (clone / ".tools").symlink_to(ROOT / ".tools")  # the browser toolchain, 1.6 GB and pinned by version
    _in(clone, "uv", "sync", "--locked")
    _in(clone, "tools/bf", "build", "--preset", "release")
    _in(clone, "tools/bf", "forge", "verify", "--set", "all")
    _in(clone, "tools/bf", "web", "build")


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def python_runtime() -> list[dict]:
    """Packages the service runs with: the lock file without the development group."""
    listed = run(["uv", "export", "--locked", "--no-dev", "--offline", "--no-header", "--no-annotate"], capture=True).stdout
    rows = []
    for name, version, rest in re.findall(r"^([\w.-]+)==([^\s;]+)[^\n]*\\\n((?:\s+--hash=\S+[^\n]*\n?)+)", listed, re.M):
        rows.append({"name": name, "version": version, "licence": licence(importlib.metadata.metadata(name)), "hashes": sorted(re.findall(r"sha256:([0-9a-f]{64})", rest))})
    if not rows or [r["name"] for r in rows if not any(a.lower() in r["licence"].lower() for a in ACCEPTED)]:
        raise BfError("the runtime packages could not be listed with accepted licences")
    return rows


def bill_of_materials(commit: str) -> dict:
    """CycloneDX 1.6. No serial number or clock time, so that it is the same for the same sources."""
    components = [{"type": "library", "name": r["name"], "version": r["version"], "purl": f"pkg:pypi/{r['name']}@{r['version']}", "licenses": [{"license": {"name": r["licence"]}}],
                   "properties": [{"name": "locked:sha256", "value": h} for h in r["hashes"]]} for r in python_runtime()]
    for path, p in json.loads((ROOT / "web/package-lock.json").read_text())["packages"].items():
        if path and not p.get("dev") and not p.get("optional"):
            name = path.rpartition("node_modules/")[2]
            components.append({"type": "library", "name": name, "version": p["version"], "purl": f"pkg:npm/{name.replace('@', '%40')}@{p['version']}", "licenses": [{"license": {"id": p["license"]}}],
                               "properties": [{"name": "locked:integrity", "value": p["integrity"]}]})
    components += [{"type": "library", "name": "emscripten-runtime", "version": EMSCRIPTEN, "description": "musl, libc++ and support code linked into bookforge.wasm", "licenses": [{"license": {"name": "MIT; NCSA; Apache-2.0 with LLVM exception"}}]}]
    tools = [{"type": "application", "name": n, "version": run([n, "--version"], capture=True).stdout.splitlines()[0]} for n in ("c++", "cmake", "ninja", "node", "uv")]
    return {"bomFormat": "CycloneDX", "specVersion": "1.6", "version": 1,
            "metadata": {"component": {"type": "application", "name": "bookforge", "version": VERSION, "licenses": [{"license": {"id": "MIT"}}], "properties": [{"name": "commit", "value": commit}]}, "tools": {"components": tools}},
            "components": sorted(components, key=lambda c: c["purl"] if "purl" in c else c["name"])}


def _assemble(clone: Path, out: Path, commit: str, stamp: int) -> None:
    out.mkdir(parents=True)
    tracked = run(["git", "-C", clone, "ls-files", *TREES], capture=True).stdout.splitlines()
    for name in tracked:
        (out / name).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(clone / name, out / name)
    (out / "build/release").mkdir(parents=True)
    for name in PROGRAMS:
        shutil.copy2(clone / "build/release" / name, out / "build/release" / name)
    from forge.builder import BASELINES

    manifests = json.loads((clone / "build/forge/manifests.json").read_text())
    (out / "build/forge").mkdir()
    shutil.copy2(clone / "build/forge/manifests.json", out / "build/forge")
    for key in manifests:
        shutil.copy2(clone / "build/forge" / BASELINES.get(key, key), out / "build/forge")
    shutil.copytree(clone / "build/web", out / "build/web", ignore=shutil.ignore_patterns(".vite"))
    (out / "sbom.cdx.json").write_text(json.dumps(bill_of_materials(commit), indent=1) + "\n")
    digest = run([clone / ".venv/bin/python", "-c", "import sys; sys.path[:0] = ['tools', '.']; from bflib.phases import source_digest; print(source_digest())"], capture=True, cwd=clone).stdout.strip()
    # The commit is the identity. The branch it was built on is not, and neither is the time of the build.
    (out / "release.json").write_text(json.dumps({"schema": "bf.release.v1", "name": NAME, "version": VERSION, "committed_unix": stamp, "source_digest": digest, "source": {"commit": commit, "branch": "", "dirty": False, "diff_sha256": None}}, indent=1) + "\n")
    names = sorted(p.relative_to(out).as_posix() for p in out.rglob("*") if p.is_file())
    (out / "SHA256SUMS").write_text("".join(f"{sha(out / n)}  {n}\n" for n in names))


def pack(directory: Path, target: Path, root: str, stamp: int) -> str:
    """A tar whose bytes depend on names and contents only."""
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode="w", format=tarfile.PAX_FORMAT) as tar:
        for p in sorted(directory.rglob("*"), key=lambda p: p.relative_to(directory).as_posix()):
            if p.is_file():
                info = tarfile.TarInfo(f"{root}/{p.relative_to(directory).as_posix()}")
                info.size, info.mtime, info.mode = p.stat().st_size, stamp, 0o755 if os.access(p, os.X_OK) else 0o644
                with open(p, "rb") as f:
                    tar.addfile(info, f)
    target.write_bytes(gzip.compress(raw.getvalue(), 6, mtime=0))
    return sha(target)


def leaks_of_this_machine(directory: Path) -> list[str]:
    needles = [str(Path.home()).encode(), os.environ.get("USER", "\0").encode() + b"@"]
    return [p.relative_to(directory).as_posix() for p in directory.rglob("*") if p.is_file() and any(n in p.read_bytes() for n in needles)]


def image(tree: Path) -> dict:
    """The container image, made from the checked package and the locked wheels with no network."""
    with tempfile.TemporaryDirectory(dir=ARTIFACTS) as tmp:
        context = Path(tmp)
        shutil.copytree(tree, context / "release")
        shutil.copy(tree / "deploy/Dockerfile", context)
        env = os.environ | {"UV_PROJECT_ENVIRONMENT": str(context / "venv")}
        subprocess.run(["uv", "sync", "--locked", "--no-dev", "--offline", "--link-mode", "copy", "--project", str(tree)], env=env, check=True, capture_output=True, timeout=300)
        (context / "venv/lib/python3.12/site-packages").rename(context / "site-packages")
        shutil.rmtree(context / "venv")
        commit = json.loads((tree / "release.json").read_text())["source"]["commit"]
        run(["docker", "build", "--quiet", "--network", "none", "--label", f"org.opencontainers.image.revision={commit}", "--label", f"org.opencontainers.image.version={VERSION}",
             "--label", "org.opencontainers.image.licenses=MIT", "--tag", IMAGE, context], capture=True, timeout=600)
    found = json.loads(run(["docker", "image", "inspect", IMAGE], capture=True).stdout)[0]
    return {"tag": IMAGE, "id": found["Id"], "bytes": found["Size"], "user": found["Config"]["User"]}


def package() -> dict:
    started = time.time()
    if run(["git", "status", "--porcelain", "--untracked-files=no", "--", ".", ":!evidence", ":!docs", ":!requirements.json"], capture=True).stdout:
        raise BfError("commit the sources first: a release is built from a commit, not from a working tree")
    if (found := (ROOT / ".tools/emsdk/upstream/emscripten/emscripten-version.txt").read_text().strip().strip('"')) != EMSCRIPTEN:
        raise BfError(f"the browser toolchain is {found}, not {EMSCRIPTEN}")
    commit, stamp = git("rev-parse", "HEAD"), int(git("show", "-s", "--format=%ct", "HEAD"))
    shutil.rmtree(OUT, ignore_errors=True)
    OUT.mkdir(parents=True)
    digests, tree, times = [], OUT / NAME, []
    for i in ("a", "a-longer-path-to-another-clone"):  # different paths, because a path is what usually leaks into a build
        guard(need_disk=2 * GIB, need_mem=GIB)
        t = time.time()
        with tempfile.TemporaryDirectory(dir=ARTIFACTS, prefix="clean-") as tmp:
            clone, made = Path(tmp) / i, Path(tmp) / "made"
            _build(clone)
            _assemble(clone, made, commit, stamp)
            lines = (made / "SHA256SUMS").read_text().splitlines()
            digests.append({x.split("  ", 1)[1]: x.split("  ", 1)[0] for x in lines})
            if not tree.exists():
                shutil.copytree(made, tree)
        times.append(round(time.time() - t))
        print(f"package: clean build {len(times)} took {times[-1]} s, {len(digests[-1])} files", flush=True)
    if differing := sorted(n for n in digests[0].keys() | digests[1].keys() if digests[0].get(n) != digests[1].get(n)):
        raise BfError(f"{len(differing)} files differ between two builds of one commit: {differing[:10]}")
    if named := leaks_of_this_machine(tree):
        raise BfError(f"the package names this machine or its user: {named[:10]}")
    files = {"package": {"file": f"{NAME}.tar.gz", "sha256": pack(tree, OUT / f"{NAME}.tar.gz", NAME, stamp)}, "site": {"file": f"bookforge-{VERSION}-site.tar.gz", "sha256": pack(tree / "build/web", OUT / f"bookforge-{VERSION}-site.tar.gz", f"bookforge-{VERSION}-site", stamp)}}
    for f in files.values():
        f["bytes"] = (OUT / f["file"]).stat().st_size
    (OUT / "SHA256SUMS").write_text("".join(f"{f['sha256']}  {f['file']}\n" for f in files.values()))
    made = image(tree)
    components = json.loads((tree / "sbom.cdx.json").read_text())["components"]
    record = {"version": VERSION, "commit": commit, "clean_builds_s": times, "files_identical": len(digests[0]), "outputs": files, "image": made, "sbom_components": len(components), "network": "every downloading client was pointed at a closed port"}
    evidence("P16", "package", record, started)
    for f in files.values():
        print(f"package: {f['file']}, {f['bytes'] / 1e6:.1f} MB, sha256 {f['sha256'][:16]}")
    print(f"package: {len(digests[0])} files identical in two clean offline builds; image {IMAGE}, {made['bytes'] / 1e6:.0f} MB, user {made['user']}; {len(components)} components listed")
    return record
