"""P17: the public copy of the page. A separate repository holds the built files and nothing else; the sources stay private.

rehearse()     everything short of the network: contents, privacy, a staged release and its rollback, the page under its public path
release_site() the authorized step. It refuses a repository it did not create
check(url)     the published site as a stranger's browser sees it
"""

from __future__ import annotations

import contextlib
import functools
import hashlib
import http.server
import json
import re
import shutil
import socket
import tarfile
import tempfile
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import httpx

from .common import ARTIFACTS, ROOT, BfError, evidence, git, run
from .package import OUT, sha
from .site import TYPES
from .web import BROWSERS, FLOWS, _suite

TARGET: dict = json.loads((ROOT / "configs/public.json").read_text())
MANIFEST, SCHEMA = "release.json", "bf.public.v1"
LIMIT_BYTES = 50 << 20  # the host allows 1 GB; a page that grows past this carries something it should not
NOT_SERVED = {MANIFEST, "README.md", ".nojekyll"}
README = """# BookForge, public demo

The built files of <{url}>. BookForge asks which order-book memory layout a workload should use on a given CPU, and rebuilds the same book after lost or damaged market data.

The page runs the C++ core in the browser as WebAssembly and shows recorded native measurements. All data is synthetic. It connects to no market, broker or other service.

- `release.json` lists every file with its SHA-256 and names the release.
- To run a copy offline: `python3 -m http.server` in this directory.
- Licence: [MIT](LICENSE). Bundled components: [licenses.txt](licenses.txt).

This repository holds no source code and takes no changes; each release replaces the files.
"""


# ---- The files ----

def assemble(out: Path) -> dict:
    """Unpacks the site of the packaged release and adds what a public copy needs."""
    record = json.loads((ROOT / "evidence/P16/package.json").read_text())
    made, archive = record["outputs"]["site"], OUT / record["outputs"]["site"]["file"]
    if not archive.is_file() or sha(archive) != made["sha256"]:
        raise BfError("the packaged site is missing or differs from its evidence; run tools/bf package --offline")
    if run(["git", "diff", "--name-only", record["commit"], "--", ".", ":!evidence", ":!docs", ":!*.md", ":!requirements.json"], capture=True).stdout:
        raise BfError("sources changed since the package was made; package again")
    with tarfile.open(archive) as tar:
        tar.extractall(out.parent, filter="data")
    (out.parent / archive.name.removesuffix(".tar.gz")).rename(out)
    shutil.copy(ROOT / "LICENSE", out)
    (out / "README.md").write_text(README.format(url=TARGET["url"]))
    (out / ".nojekyll").touch()  # the host would otherwise drop files whose names start with an underscore
    return write_manifest(out, record["version"], record["commit"], made["sha256"])


def write_manifest(out: Path, version: str, commit: str, site_sha256: str) -> dict:
    names = sorted(n for p in out.rglob("*") if p.is_file() and ".git" not in p.relative_to(out).parts and (n := p.relative_to(out).as_posix()) not in NOT_SERVED)
    manifest = {"schema": SCHEMA, "name": "bookforge-demo", "version": version, "source_commit": commit, "site_sha256": site_sha256,
                "files": {n: {"sha256": sha(out / n), "bytes": (out / n).stat().st_size} for n in names}}
    (out / MANIFEST).write_text(json.dumps(manifest, indent=1) + "\n")
    return manifest


def private_content(out: Path) -> list[str]:
    """What must never be public: this machine, its user, addresses, keys, sources and lab data."""
    home, user = str(Path.home()), Path.home().name
    # /home/web_user is the home of Emscripten's in-memory file system, a constant of its loader.
    patterns = {"a home directory": rf"{re.escape(home)}|/home/(?!web_user\b)[a-z]|/Users/[A-Za-z]", "the user or host": rf"\b{re.escape(user)}@|\b{re.escape(socket.gethostname())}\b", "a key": r"-----BEGIN [A-Z ]*PRIVATE KEY|gh[pousr]_[A-Za-z0-9]{30}|AKIA[0-9A-Z]{16}",
                "an e-mail address": r"[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+\.[A-Za-z]{2,}", "a private network": r"\b(?:192\.168|10\.\d+)\.\d+\.\d+\b"}
    found = []
    for p in sorted(x for x in out.rglob("*") if x.is_file()):
        name, content = p.relative_to(out).as_posix(), p.read_bytes().decode("latin-1")
        if p.suffix in (".cpp", ".hpp", ".py", ".ts", ".tsx", ".map", ".db", ".bfev", ".parquet"):
            found.append(f"{name}: a source or data file")
        for what, pattern in patterns.items():
            if what == "an e-mail address" and name == "licenses.txt":
                continue  # licence texts name their authors
            if m := re.search(pattern, content):
                found.append(f"{name}: {what}: {m[0][:40]}")
    return found


# ---- Releases as commits ----

def _identity() -> list[str]:
    name, mail = git("config", "user.name"), git("config", "user.email")
    if not mail.endswith("@users.noreply.github.com"):
        raise BfError("the git identity would publish a mail address; use the noreply address of the account")
    return ["-c", f"user.name={name}", "-c", f"user.email={mail}"]


def push_release(files: Path, remote: str, message: str) -> str:
    """One release is one commit that replaces everything, except that the scripts of the release before stay for pages that are still open."""
    with tempfile.TemporaryDirectory(dir=ARTIFACTS, prefix="public-") as tmp:
        work = Path(tmp) / "work"
        run(["git", "clone", "--quiet", remote, work], capture=True)
        g = ["git", "-C", work]
        before = json.loads((work / MANIFEST).read_text())["files"] if (work / MANIFEST).is_file() else {}
        for p in work.iterdir():
            if p.name not in (".git", "assets"):
                shutil.rmtree(p) if p.is_dir() else p.unlink()
        for p in (work / "assets").glob("*") if (work / "assets").is_dir() else ():
            if f"assets/{p.name}" not in before:
                p.unlink()
        shutil.copytree(files, work, dirs_exist_ok=True)
        run([*g, "checkout", "--quiet", "-B", "main"], capture=True)
        run([*g, "add", "--all"], capture=True)
        if run([*g, "status", "--porcelain"], capture=True).stdout:
            run([*g, *_identity(), "commit", "--quiet", "-m", message], capture=True)
            run([*g, "push", "--quiet", "origin", "main"], capture=True)
        return run([*g, "rev-parse", "HEAD"], capture=True).stdout.strip()


def push_rollback(remote: str) -> str:
    """Returns to the release before by a new commit, so the history keeps both."""
    with tempfile.TemporaryDirectory(dir=ARTIFACTS, prefix="public-") as tmp:
        work = Path(tmp) / "work"
        run(["git", "clone", "--quiet", remote, work], capture=True)
        run(["git", "-C", work, *_identity(), "revert", "--no-edit", "HEAD"], capture=True)
        run(["git", "-C", work, "push", "--quiet", "origin", "main"], capture=True)
        return json.loads((work / MANIFEST).read_text())["version"]


def _served(directory: Path) -> list[str]:
    """Files that differ from the manifest beside them."""
    manifest = json.loads((directory / MANIFEST).read_text())
    return [n for n, f in manifest["files"].items() if not (directory / n).is_file() or sha(directory / n) != f["sha256"]]


def _staging(files: Path, tmp: Path) -> dict:
    """Two releases and a rollback against a local repository."""
    remote, old, seen = tmp / "remote.git", tmp / "old", tmp / "seen"
    run(["git", "init", "--quiet", "--bare", "--initial-branch=main", remote], capture=True)
    shutil.copytree(files, old)
    (old / "icon.svg").write_text((old / "icon.svg").read_text() + "\n<!-- earlier release -->\n")
    write_manifest(old, "0.0.0-staging", "0" * 40, "0" * 64)
    push_release(old, str(remote), "Earlier release")
    push_release(files, str(remote), "Next release")
    expected = {"next": json.loads((files / MANIFEST).read_text()), "back": json.loads((old / MANIFEST).read_text())}
    for step in ("next", "back"):
        if step == "back":
            push_rollback(str(remote))
        shutil.rmtree(seen, ignore_errors=True)
        run(["git", "clone", "--quiet", remote, seen], capture=True)
        if json.loads((seen / MANIFEST).read_text()) != expected[step] or _served(seen):
            raise BfError(f"staging: the repository does not hold the {step} release")
    commits = int(run(["git", "-C", seen, "rev-list", "--count", "HEAD"], capture=True).stdout)
    return {"releases": 2, "rolled_back_to": expected["back"]["version"], "commits_kept": commits, "verdict": "PASS"}


@contextlib.contextmanager
def _under_public_path(files: Path, tmp: Path):
    """The page below a directory name, as the public host serves it. A path that starts at the root would fail here."""
    path = httpx.URL(TARGET["url"]).path.strip("/")
    (tmp / "host").mkdir()
    (tmp / "host" / path).symlink_to(files, target_is_directory=True)
    handler = type("Quiet", (http.server.SimpleHTTPRequestHandler,), {"log_message": lambda *_: None})
    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(handler, directory=str(tmp / "host"))) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        yield f"http://127.0.0.1:{server.server_port}/{path}/"
        server.shutdown()


def _browse(url: str, groups: tuple[str, ...]) -> dict:
    plans = [{"browser": b, "suite": "flows", "url": url, "group": g} for b in BROWSERS for g in groups]
    with ThreadPoolExecutor(3) as pool:
        results = list(pool.map(_suite, plans))
    if failed := [f"{r['browser']}: {f['name']}: {f['why']}" for r in results for f in r["failed"]]:
        raise BfError("the page fails: " + "; ".join(failed[:5]))
    return {b: {"version": next(r["version"] for r in results if r["browser"] == b), "passed": sum(r["passed"] for r in results if r["browser"] == b)} for b in BROWSERS}


# ---- The host ----

def _repository() -> dict | None:
    r = run(["gh", "api", f"repos/{TARGET['repository']}"], capture=True, check=False)
    if r.returncode:
        if "404" not in r.stdout + r.stderr:
            raise BfError(f"GitHub does not answer: {r.stderr.strip()[-300:]}")
        return None
    found = json.loads(r.stdout)
    marker = run(["gh", "api", f"repos/{TARGET['repository']}/contents/{MANIFEST}", "-H", "Accept: application/vnd.github.raw"], capture=True, check=False)
    empty = found["size"] == 0 and marker.returncode != 0
    if not empty and (marker.returncode or json.loads(marker.stdout).get("schema") != SCHEMA):
        raise BfError(f"{TARGET['repository']} exists and was not made by this tool; nothing was changed")
    return {"private": found["private"], "release": None if empty else json.loads(marker.stdout)["version"]}


def rehearse() -> dict:
    started = time.time()
    with tempfile.TemporaryDirectory(dir=ARTIFACTS, prefix="rehearsal-") as t:
        tmp = Path(t)
        files = tmp / "site"
        manifest = assemble(files)
        size = sum(f["bytes"] for f in manifest["files"].values())
        if private := private_content(files):
            raise BfError("not publishable: " + "; ".join(private[:10]))
        if size > LIMIT_BYTES or _served(files):
            raise BfError(f"the site has {size} bytes or does not match its manifest")
        staging = _staging(files, tmp)
        with _under_public_path(files, tmp) as url:
            browsers = _browse(url, ("recovery",))
    there = _repository()
    record = {"target": TARGET, "version": manifest["version"], "source_commit": manifest["source_commit"], "site_sha256": manifest["site_sha256"], "files": len(manifest["files"]), "bytes": size,
              "private_content": [], "staging": staging, "browsers_under_public_path": browsers, "repository_now": there or "absent, would be created", "changed_remotely": False, "verdict": "PASS"}
    evidence("P17", "dry-run", record, started)
    print(f"publish --dry-run: {len(manifest['files'])} files, {size / 1e6:.1f} MB, nothing private found; release and rollback work in staging; {TARGET['repository']} is {'present' if there else 'absent'}; nothing was published")
    return record


def release_site() -> dict:
    """Needs the owner's authorization. The command line asks for the name of the target to be typed."""
    started, there = time.time(), _repository()
    rehearsal = json.loads((ROOT / "evidence/P17/dry-run.json").read_text())
    if there and there["private"]:
        raise BfError(f"{TARGET['repository']} is private; free pages need a public repository")
    with tempfile.TemporaryDirectory(dir=ARTIFACTS, prefix="release-") as tmp:
        files = Path(tmp) / "site"
        manifest = assemble(files)
        if private_content(files) or rehearsal["verdict"] != "PASS" or rehearsal["site_sha256"] != manifest["site_sha256"]:
            raise BfError("rehearse exactly this release first: tools/bf publish --dry-run")
        if not there:
            run(["gh", "repo", "create", TARGET["repository"], "--public", "--description", TARGET["description"], "--homepage", TARGET["url"], "--disable-issues", "--disable-wiki"], capture=True)
        commit = push_release(files, f"https://github.com/{TARGET['repository']}.git", f"Release {manifest['version']} from {manifest['source_commit'][:12]}")
    if run(["gh", "api", f"repos/{TARGET['repository']}/pages"], capture=True, check=False).returncode:
        run(["gh", "api", "--method", "POST", f"repos/{TARGET['repository']}/pages", "-f", "source[branch]=main", "-f", "source[path]=/"], capture=True)
    _wait_for(manifest)
    record = {"target": TARGET, "version": manifest["version"], "source_commit": manifest["source_commit"], "site_sha256": manifest["site_sha256"], "public_commit": commit, "live_after_s": round(time.time() - started), "cost": "none: static pages of a public repository"}
    evidence("P17", "publish", record, started)
    print(f"publish: {TARGET['url']} serves {manifest['version']}, site {manifest['site_sha256'][:16]}")
    return record


def _wait_for(manifest: dict) -> None:
    deadline = time.monotonic() + 900
    while time.monotonic() < deadline:
        with contextlib.suppress(httpx.HTTPError, json.JSONDecodeError):
            # The query only avoids an old cached answer.
            if httpx.get(f"{TARGET['url']}{MANIFEST}?at={time.time_ns()}", timeout=20, follow_redirects=False).json() == manifest:
                return
        time.sleep(10)
    raise BfError("the host does not serve the new release after 15 minutes; look at the Pages build of the public repository")


def check(url: str) -> dict:
    """Compares every published byte with the release, then uses the page in new browser profiles."""
    started = time.time()
    if not url.startswith("https://") or not url.endswith("/"):
        raise BfError("name the public https address, with its final slash")
    expected = json.loads((ROOT / "evidence/P17/publish.json").read_text())
    with httpx.Client(timeout=30, follow_redirects=False) as http:
        manifest = http.get(url + MANIFEST).raise_for_status().json()
        if (manifest["version"], manifest["site_sha256"]) != (expected["version"], expected["site_sha256"]):
            raise BfError(f"{url} serves {manifest['version']} {manifest['site_sha256'][:16]}, published was {expected['version']} {expected['site_sha256'][:16]}")

        def fetch(name: str) -> str | None:
            r = http.get(url + name)
            kind, wanted = r.headers.get("content-type", "").partition(";")[0], TYPES.get(Path(name).suffix, "").partition(";")[0]
            same = kind == wanted or {kind, wanted} <= {"text/javascript", "application/javascript"}
            # Browsers refuse scripts, styles and streamed modules of a wrong type; the rest are downloads.
            strict = Path(name).suffix in (".html", ".js", ".mjs", ".css", ".json", ".wasm", ".svg")
            if r.status_code != 200 or hashlib.sha256(r.content).hexdigest() != manifest["files"][name]["sha256"]:
                return f"{name}: status {r.status_code} or another content"
            return f"{name}: served as {kind}" if strict and not same else None
        with ThreadPoolExecutor(8) as pool:
            wrong = [x for x in pool.map(fetch, manifest["files"]) if x]
        insecure = http.get(url.replace("https://", "http://"))
        absent = http.get(url + "no-such-file")
    if insecure.status_code not in (301, 308):
        wrong.append("plain http is not redirected")
    if absent.status_code != 404:
        wrong.append("a missing file is not a 404")
    if wrong:
        raise BfError("; ".join(wrong[:8]))
    browsers = _browse(url, FLOWS)
    record = {"url": url, "version": manifest["version"], "source_commit": manifest["source_commit"], "site_sha256": manifest["site_sha256"], "files_equal": len(manifest["files"]), "browsers": browsers,
              "other_origins_contacted": 0, "limits": "desktop engines on the development machine, new profiles, over the internet; no phone. Availability is the host's", "verdict": "PASS"}
    evidence("P17", "public", record, started)
    print(f"test public: {len(manifest['files'])} files equal to release {manifest['version']}; {sum(b['passed'] for b in browsers.values())} checks pass in {len(browsers)} browsers; no other origin was contacted")
    return record
