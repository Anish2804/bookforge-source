"""P16: the release as a user would run it, natively and in containers, and the way back from a bad one."""

from __future__ import annotations

import contextlib
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tarfile
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import httpx

from . import release
from .common import ARTIFACTS, ROOT, VERSION, BfError, evidence, git, guard, run
from .package import NAME, OUT, pack, sha
from .service import CAMPAIGN, JOB, Server, wait_for
from .web import BROWSERS, WEB, _suite, install

PROJECT = "bookforge-delivery-test"
SERVICE, VIEWER, MONITOR = "http://127.0.0.1:8733", "http://127.0.0.1:8734/", "http://127.0.0.1:9090"


def _need(condition: object, what: str) -> None:
    if not condition:
        raise BfError(f"delivery: {what}")


def _package() -> Path:
    archive, record = OUT / f"{NAME}.tar.gz", ROOT / "evidence/P16/package.json"
    _need(archive.is_file() and record.is_file(), "no package; run tools/bf package --offline")
    made = json.loads(record.read_text())
    _need(made["outputs"]["package"]["sha256"] == sha(archive), "the package is not the one its evidence describes")
    _need(not run(["git", "diff", "--name-only", made["commit"], "--", ".", ":!evidence", ":!docs", ":!*.md", ":!requirements.json"], capture=True).stdout, "the package was built from other sources")
    return archive


def _served(server: Server, runs: int) -> None:
    _need(server.http.get("/health/ready").status_code == 200, f"the service is not ready: {server.http.get('/health/ready').text}")
    _need(server.http.get("/api/v1/runs?limit=1").json()["total"] == runs, f"the catalog does not hold {runs} runs")


def _program(root: Path) -> dict:
    return {"program": (str(root / "current/tools/bf"), "service"), "cwd": root}


# ---- containers ----

def _compose(*argv: str, check: bool = True, timeout: float = 180) -> subprocess.CompletedProcess[str]:
    env = {"PATH": "/usr/bin:/bin", "HOME": str(Path.home()), "BF_VERSION": VERSION}
    done = subprocess.run(["docker", "compose", "--project-name", PROJECT, "--file", str(ROOT / "deploy/compose.yaml"), *argv], env=env, capture_output=True, text=True, timeout=timeout, check=False)
    if check and done.returncode:
        raise BfError(f"compose {' '.join(argv[:4])}: {done.stderr[-1500:]}")
    return done


def _inspect(name: str) -> dict:
    return json.loads(run(["docker", "inspect", f"{PROJECT}-{name}-1"], capture=True).stdout)[0]


def _restricted(name: str) -> dict:
    """What the running container may do, as the engine reports it and as a process inside finds it."""
    c, h = _inspect(name), _inspect(name)["HostConfig"]
    facts = {"user": c["Config"]["User"], "read_only": h["ReadonlyRootfs"], "capabilities_dropped": h["CapDrop"], "privileged": h["Privileged"], "memory_bytes": h["Memory"], "pids": h["PidsLimit"],
             "published_on": sorted({b["HostIp"] for ports in h["PortBindings"].values() for b in ports}), "host_directories_writable": [m["Source"] for m in c["Mounts"] if m["Type"] == "bind" and m["RW"]]}
    _need(facts["user"] == "10001:10001" and facts["read_only"] and facts["capabilities_dropped"] == ["ALL"] and not facts["privileged"] and facts["memory_bytes"] and facts["pids"]
          and set(facts["published_on"]) <= {"127.0.0.1"} and not facts["host_directories_writable"], f"{name} may do too much: {facts}")
    return facts


def _token() -> dict[str, str]:
    text = _compose("exec", "-T", "service", "python", "-c", "print(open('/state/run/session.json').read())").stdout
    return {"Authorization": f"Bearer {json.loads(text)['token']}"}


def _submit(http: httpx.Client, key: str) -> str:
    c = http.post("/api/v1/campaigns", json=CAMPAIGN).json()
    r = http.post(f"/api/v1/campaigns/{c['id']}/jobs", json=JOB, headers={"Idempotency-Key": key})
    _need(r.status_code == 202, f"job refused: {r.text}")
    return r.json()["id"]


def _done(http: httpx.Client, id_: str) -> dict:
    wait_for(lambda: http.get(f"/api/v1/jobs/{id_}").json()["state"] not in ("queued", "running"), 60)
    return http.get(f"/api/v1/jobs/{id_}").json()


def _firing(name: str) -> bool:
    return any(a["labels"]["alertname"] == name and a["state"] == "firing" for a in httpx.get(f"{MONITOR}/api/v1/alerts").json()["data"]["alerts"])


def _containers() -> dict:
    _need(all(socket.socket().connect_ex(("127.0.0.1", p)) for p in (8733, 8734, 9090)), "ports 8733, 8734 or 9090 are in use; stop what uses them first")
    report: dict = {}
    try:
        started = time.monotonic()
        _compose("--profile", "monitoring", "--profile", "viewer", "up", "--detach", "--wait", "--wait-timeout", "240")
        report["healthy_after_s"] = round(time.monotonic() - started, 1)
        report["limits"] = {n: _restricted(n) for n in ("service", "viewer", "monitor")}
        inside = _compose("exec", "-T", "service", "python", "-c",
                          "import os\nfor p in ('/opt/bookforge/x','/opt/bookforge/service/x','/etc/x'):\n  try: open(p,'w'); print('wrote',p)\n  except OSError as e: print(e.errno)\nprint(os.getuid(), open('/proc/self/status').read().split('CapEff:')[1].split()[0])").stdout.split()
        _need("wrote" not in inside and inside[-2:] == ["10001", "0" * 16], f"a process in the container can do too much: {inside}")
        with httpx.Client(base_url=SERVICE, headers=_token(), timeout=20) as http:
            _need(httpx.get(f"{SERVICE}/api/v1/runs").status_code == 401, "the API answers without a session")
            _need(_done(http, _submit(http, "container-1"))["state"] == "succeeded", "a job failed in the container")
            job = _submit(http, "container-2")
            wait_for(lambda: http.get(f"/api/v1/jobs/{job}").json()["state"] == "running", 20)
        _compose("kill", "--signal", "KILL", "service")
        wait_for(lambda: _firing("ServiceDown"), 90)  # the monitor notices what its runbook then explains
        _compose("--profile", "service", "up", "--detach", "--wait", "--wait-timeout", "60")
        with httpx.Client(base_url=SERVICE, headers=_token(), timeout=20) as http:
            after = _done(http, job)
            _need(after["state"] == "succeeded" and http.get("/api/v1/runs?limit=1").json()["total"] == 2, f"work was lost with the killed container: {after}")
        wait_for(lambda: not _firing("ServiceDown"), 60)
        rules = httpx.get(f"{MONITOR}/api/v1/rules").json()["data"]["groups"][0]["rules"]
        operations = (ROOT / "docs/operations.md").read_text()
        _need(len(rules) == 5 and all(r["health"] == "ok" and f"`{r['name']}`" in operations for r in rules), "an alert is broken or has no runbook")
        report["alerts"] = [r["name"] for r in rules]
        report["page"] = _pages({"viewer": VIEWER, "service": SERVICE + "/"})
        started = time.monotonic()
        _compose("stop", "service")
        report["stop_s"] = round(time.monotonic() - started, 1)
        # The server repeats the signal to itself after an orderly shutdown, so 143 alone would not tell it from a kill.
        _need(_inspect("service")["State"]["ExitCode"] == 143 and "Application shutdown complete" in _compose("logs", "--tail", "5", "service").stdout, "the service did not stop in order")
        lab = _compose("--profile", "lab", "run", "--rm", "lab")
        report["lab"] = lab.stdout.strip().splitlines()[-1][:300]
    except BaseException:
        print(_compose("logs", "--tail", "15", check=False).stdout[-3000:], file=sys.stderr)
        raise
    finally:
        _compose("--profile", "*", "down", "--volumes", "--timeout", "5", check=False)  # only this test's project
    return report


def _pages(urls: dict[str, str], browsers: tuple[str, ...] = ("chromium",)) -> dict:
    """One full visit: the engine starts in the page and a recorded fault is stepped through."""
    plans = [(name, {"browser": b, "suite": "flows", "url": url, "group": "recovery"}) for name, url in urls.items() for b in browsers]
    with ThreadPoolExecutor(3) as pool:
        results = list(pool.map(lambda x: _suite(x[1]), plans))
    _need(all(r["passed"] and not r["failed"] for r in results), f"the page fails: {[r['failed'] for r in results if r['failed']]}")
    return {f"{name}, {p['browser']}": r["passed"] for (name, p), r in zip(plans, results, strict=True)}


@contextlib.contextmanager
def _plain_server(directory: Path):
    """`python3 -m http.server`, the command docs/operations.md gives for the offline copy."""
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
    p = subprocess.Popen([shutil.which("python3", path="/usr/bin"), "-m", "http.server", str(port), "--bind", "127.0.0.1", "--directory", str(directory)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        wait_for(lambda: socket.socket().connect_ex(("127.0.0.1", port)) == 0)
        yield f"http://127.0.0.1:{port}/"
    finally:
        p.terminate()
        p.wait(10)


def clean_ci() -> dict:
    """The steps of the hosted workflow, read from its file, in a fresh clone."""
    started = time.time()
    steps = re.findall(r"^      - run: (.+)$", (ROOT / ".github/workflows/checks.yml").read_text(), re.M)
    _need(steps == ["uv sync --locked", "tools/bf ci"], f"the workflow runs something else: {steps}")
    with tempfile.TemporaryDirectory(dir=ARTIFACTS, prefix="ci-") as tmp:
        clone = Path(tmp) / "repository"
        run(["git", "clone", "--quiet", "--no-hardlinks", ROOT, clone])
        env = {"PATH": os.environ["PATH"], "HOME": str(Path.home()), "CI": "true"}
        for step in steps:
            done = subprocess.run(step.split(), cwd=clone, env=env, capture_output=True, text=True, timeout=1200, check=False)
            _need(done.returncode == 0, f"{step}:\n{(done.stdout + done.stderr)[-3000:]}")
    lines = done.stdout.splitlines()
    evidence("P16", "clean-ci", {"steps": steps, "output": lines, "hosted_run": "none: the free allowance could not be read"}, started)
    print(f"clean-ci: {len(steps)} steps passed in {time.time() - started:.0f} s; {lines[-1]}")
    return {"steps": steps}


def deploy_local() -> dict:
    started = time.time()
    guard(need_disk=2 << 30, need_mem=2 << 30)
    archive = _package()
    install()
    with tempfile.TemporaryDirectory(dir=ARTIFACTS, prefix="deploy-") as tmp:
        root = Path(tmp) / "host"
        installed = release.install(archive, root, sha(archive))
        server = Server(root / "state", **_program(root))
        try:
            job = server.finish(server.submit("native-1")["id"])
            _need(job["state"] == "succeeded", f"a job failed in the installed release: {job}")
            _served(server, 1)
            built = json.loads(next((root / "state/jobs").glob("*/attempt-*/manifest.json")).read_text())["source"]["commit"]
            _need(built == json.loads((installed / "release.json").read_text())["source"]["commit"], "a result does not name the commit of its release")
        finally:
            stopped = server.stop()
        native = {"release": installed.name, "stop_s": round(stopped, 2)}
        print(f"deploy: installed natively as {installed.name}, one job done", flush=True)
        with tarfile.open(OUT / f"bookforge-{VERSION}-site.tar.gz") as tar:
            tar.extractall(Path(tmp) / "site", filter="data")
        with _plain_server(next((Path(tmp) / "site").iterdir())) as url:
            offline = _pages({"offline copy": url}, BROWSERS)
        print(f"deploy: offline copy works: {offline}", flush=True)
    containers = _containers()
    record = {"commit": git("rev-parse", "HEAD"), "native": native, "offline_copy": offline, "containers": containers, "limits": "one machine; the images were not pushed to a registry; container timings are not performance evidence"}
    evidence("P16", "deploy-local", record, started)
    print(f"deploy-local: containers healthy after {containers['healthy_after_s']} s, a killed service lost no work, page passes {containers['page']}, stop in {containers['stop_s']} s")
    return record


# ---- rollback ----

def _variant(source: Path, target: Path, change, *, honest: bool = True) -> Path:
    """A different release made from this one. An honest one has the digests of what it holds."""
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        tree = Path(tmp) / NAME
        shutil.copytree(source, tree, ignore=shutil.ignore_patterns(".venv"))
        change(tree)
        if honest:
            names = sorted(p.relative_to(tree).as_posix() for p in tree.rglob("*") if p.is_file() and p.name != "SHA256SUMS")
            (tree / "SHA256SUMS").write_text("".join(f"{sha(tree / n)}  {n}\n" for n in names))
        pack(tree, target, NAME, 0)
    return target


_MAJOR_MINOR, _PATCH = VERSION.rsplit(".", 1)
NEXT = f"{_MAJOR_MINOR}.{int(_PATCH) + 1}"


def _next_version(tree: Path) -> None:
    for name in ("pyproject.toml", "uv.lock", "release.json"):
        text = (tree / name).read_text()
        (tree / name).write_text(text.replace(f'"{VERSION}"', f'"{NEXT}"', 1) if name != "uv.lock" else text.replace(f'name = "bookforge-tools"\nversion = "{VERSION}"', f'name = "bookforge-tools"\nversion = "{NEXT}"'))
    steps = sorted((tree / "service/migrations").glob("*.sql"))
    (tree / f"service/migrations/{len(steps) + 1:04}_next.sql").write_text("CREATE TABLE next_release (id INTEGER PRIMARY KEY) STRICT;\n")


def _broken_engine(tree: Path) -> None:
    (tree / "build/release/bf_replay").write_bytes(b"not a program")


def _refused(archive: Path, root: Path, why: str) -> str:
    before = release.current(root)
    try:
        release.install(archive, root)
    except BfError as e:
        _need(why in str(e), f"refused for another reason than {why!r}: {e}")
        _need(release.current(root) == before and len(list((root / "releases").iterdir())) == 2, "a refused release left something behind")
        return str(e)[:160]
    raise BfError(f"a release that should fail with {why!r} was installed")


def rollback() -> dict:
    started = time.time()
    guard(need_disk=3 << 30)
    archive = _package()
    with tempfile.TemporaryDirectory(dir=ARTIFACTS, prefix="rollback-") as tmp:
        work, root = Path(tmp), Path(tmp) / "host"
        first = release.install(archive, root)
        served = lambda key, runs: _one_job(root, key, runs)
        served("first", 1)
        second = release.install(_variant(first, work / "next.tar.gz", _next_version), root)
        _need(second != first and release.current(root) == second, "the new release is not current")
        served("second", 2)  # migrates the catalog to a schema the first release does not know
        truncated = work / "truncated.tar.gz"
        truncated.write_bytes(archive.read_bytes()[: archive.stat().st_size // 2])
        refusals = {"engine does not run": _refused(_variant(first, work / "broken.tar.gz", _broken_engine), root, "running release is unchanged"),
                    "file changed after signing off": _refused(_variant(first, work / "tampered.tar.gz", _broken_engine, honest=False), root, "differ from their digest"),
                    "half an archive": _refused(truncated, root, "cannot be unpacked")}
        t = time.monotonic()
        _need(release.rollback(root) == first and release.current(root) == first, "the rollback did not return to the first release")
        took = time.monotonic() - t
        served("third", 3)  # both earlier results are back, one from the backup and one from its manifest
        with contextlib.suppress(BfError):
            release.rollback(root)
            raise SystemExit("a second rollback went somewhere")
        history = json.loads((root / "history.json").read_text())
    record = {"from": second.name, "to": first.name, "rollback_s": round(took, 2), "refused": refusals, "history": [{k: h[k] for k in ("action", "from", "to")} for h in history],
              "catalog": "the newer schema was refused by the earlier release; the backup of the switch returned and later results were added from manifests", "note": "the second release is the first with a new version and one more migration, made for this test"}
    evidence("P16", "rollback", record, started)
    print(f"rollback: {second.name} to {first.name} in {took:.1f} s, 2 of 2 results kept across a schema change, {len(refusals)} bad packages refused")
    return record


def _one_job(root: Path, key: str, runs: int) -> None:
    server = Server(root / "state", **_program(root))
    try:
        _need(server.finish(server.submit(f"rollback-{key}")["id"])["state"] == "succeeded", f"the {key} job failed")
        _served(server, runs)
    finally:
        server.stop()
