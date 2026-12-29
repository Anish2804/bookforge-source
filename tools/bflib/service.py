"""P12: gates and load measurement of the local service, run against the real process."""

from __future__ import annotations

import asyncio
import contextlib
import copy
import importlib.metadata
import json
import multiprocessing
import random
import signal
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import httpx

from .bench import environment, machine
from .common import ARTIFACTS, ROOT, BfError, evidence, guard, run, venv_python

CAMPAIGN = {"name": "Recovery", "objective": "recovery", "dataset_ids": ["ds-recovery-s1"], "candidate_ids": ["L167"], "seed": 1}
JOB = {"mode": "recovery", "dataset_id": "ds-recovery-s1", "scenario": "both-lines-lose"}


class Server:
    """The real service in its own process, as a user would start it."""

    def __init__(self, data: Path, program: tuple[str, ...] = (sys.executable, "-m", "service"), cwd: Path = ROOT):
        self.data, self.program, self.cwd = data, program, cwd
        self.session_file = data.parent / f"{data.name}-session.json"
        self.process: subprocess.Popen | None = None
        self.start()

    def start(self) -> None:
        self.log = open(self.data.parent / f"{self.data.name}.log", "ab")
        self.process = subprocess.Popen([*self.program, "--data", str(self.data), "run", "--port", "0", "--session-file", str(self.session_file)],
                                        cwd=self.cwd, stdout=subprocess.PIPE, stderr=self.log)
        line = self.process.stdout.readline()
        assert line, Path(self.log.name).read_text()[-2000:]
        self.url = json.loads(line)["url"]
        self.token = json.loads(self.session_file.read_text())["token"]
        self.auth = {"Authorization": f"Bearer {self.token}"}
        self.http = httpx.Client(base_url=self.url, headers=self.auth, timeout=20)
        wait_for(lambda: self.http.get("/health/live").status_code == 200)

    def stop(self, how: int = signal.SIGTERM) -> float:
        started = time.monotonic()
        if self.process.poll() is None:
            self.process.send_signal(how)
            self.process.wait(20)
        self.http.close()
        self.process.stdout.close()
        self.log.close()
        return time.monotonic() - started

    def submit(self, key: str, job: dict | None = None) -> dict:
        c = self.http.post("/api/v1/campaigns", json=CAMPAIGN).json()
        r = self.http.post(f"/api/v1/campaigns/{c['id']}/jobs", json=job or JOB, headers={"Idempotency-Key": key})
        assert r.status_code == 202, r.text
        return r.json()

    def job(self, id_: str) -> dict:
        return self.http.get(f"/api/v1/jobs/{id_}").json()

    def finish(self, id_: str) -> dict:
        wait_for(lambda: self.job(id_)["state"] not in ("queued", "running"), 40)
        return self.job(id_)


def wait_for(condition, seconds: float = 15) -> None:
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        try:
            if condition():
                return
        except httpx.TransportError:
            pass
        time.sleep(0.03)
    raise AssertionError("the condition did not become true in time")


def children(pid: int) -> list[int]:
    """All live descendants."""
    parents = {}
    for p in Path("/proc").glob("[0-9]*/stat"):
        try:
            fields = p.read_text().rsplit(")", 1)[1].split()
        except OSError:
            continue
        if fields[0] != "Z":
            parents.setdefault(int(fields[1]), []).append(int(p.parent.name))
    out, todo = [], [pid]
    while todo:
        found = parents.get(todo.pop(), [])
        out += found
        todo += found
    return out


def alive(pid: int) -> bool:
    try:
        return Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()[0] != "Z"
    except OSError:
        return False


def _suite(name: str) -> dict:
    t = time.time()
    r = run([venv_python(), "-m", "pytest", "-p", "no:cacheprovider", "-W", "ignore::DeprecationWarning", ROOT / "tests/service" / f"test_{name}.py"], capture=True, check=False, timeout=300)
    tail = r.stdout.strip().splitlines()[-1] if r.stdout.strip() else ""
    if r.returncode:
        print(r.stdout[-6000:], r.stderr[-2000:], file=sys.stderr)
    return {"suite": name, "exit_code": r.returncode, "result": tail, "elapsed_s": round(time.time() - t, 1)}


def api() -> dict:
    """The service's test suites, side by side because each owns its processes and directories."""
    from .testing import build

    started = time.time()
    build("release")
    with ThreadPoolExecutor(4) as pool:
        rows = list(pool.map(_suite, ("store", "api", "jobs", "streams")))
    for r in rows:
        print(f"api: {r['suite']}: {r['result']} in {r['elapsed_s']} s")
    packages = inventory()
    ok = all(r["exit_code"] == 0 for r in rows)
    evidence("P12", "api", {"suites": rows, "dependencies": packages, "verdict": "PASS" if ok else "FAIL"}, started)
    if not ok:
        raise BfError("the service tests failed")
    return {"suites": rows}


# MPL applies per file and those files are used unmodified; everything else here is permissive.
ACCEPTED = ("MIT", "BSD", "Apache", "PSF", "Python Software Foundation", "Zlib", "Unlicense", "ISC", "MPL")


def licence(m: importlib.metadata.PackageMetadata) -> str:
    return (m.get("License-Expression") or "; ".join(c.rsplit(" :: ", 1)[1] for c in m.get_all("Classifier", []) if c.startswith("License :: OSI")) or (m.get("License") or "").split("\n")[0])[:100]


def inventory() -> list[dict]:
    """Installed Python packages with their licences. A licence outside the accepted list fails the gate."""
    rows = []
    for d in sorted(importlib.metadata.distributions(), key=lambda d: d.metadata["Name"].lower()):
        rows.append({"name": d.metadata["Name"], "version": d.version, "licence": licence(d.metadata)})
    if bad := [r["name"] for r in rows if not any(p.lower() in r["licence"].lower() for p in ACCEPTED)]:
        raise BfError(f"packages without an accepted licence: {', '.join(bad)}")
    return rows


# ---- backup and restore drill ----

RESULTS = ("run", "metric", "artifact", "incident", "decision", "dataset", "candidate")


def _reference_queries(server: Server) -> dict:
    get = lambda path: server.http.get("/api/v1" + path).json()
    runs = get("/runs?limit=100")
    out = {"campaigns": get("/campaigns?limit=100"), "runs": runs}
    for r in runs["items"]:
        for part in ("", "/metrics", "/incidents?limit=100", "/events?after=5000&limit=50"):
            out[r["id"] + part] = get(f"/runs/{r['id']}{part}")
    return out


def _service_cli(*args: object) -> str:
    return run([venv_python(), "-m", "service", *args], capture=True, timeout=120).stdout


def storage_restore() -> dict:
    """Simulated failure: the service is killed with SIGKILL and its database files are deleted.
    The job directories survive. Disk loss, file system damage and power failure are not simulated."""
    from service import store as st

    from .testing import build

    started = time.time()
    guard(need_disk=1 << 30)
    build("release")
    problems: list[str] = []

    def expect(ok: bool, what: str) -> None:
        if not ok:
            problems.append(what)

    ARTIFACTS.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ARTIFACTS, prefix="restore-") as tmp:
        base = Path(tmp)
        server = Server(base / "live")
        try:
            for i, scenario in enumerate(("both-lines-lose", "session-restart", "clean")):
                expect(server.finish(server.submit(f"drill-{i:06}", JOB | {"scenario": scenario})["id"])["state"] == "succeeded", scenario)
            busy = server.submit("drill-running", JOB | {"scenario": "two-holes"})
            wait_for(lambda: server.job(busy["id"])["state"] == "running")
            t = time.monotonic()
            _service_cli("--data", server.data, "backup", base / "backup.db")  # while a job runs
            backup_s, backed_up_at = time.monotonic() - t, time.time()
            expect(server.finish(busy["id"])["state"] == "succeeded", "job running during the backup")
            expect(server.finish(server.submit("drill-after")["id"])["state"] == "succeeded", "job after the backup")
            draft = server.http.post("/api/v1/campaigns", json=CAMPAIGN | {"name": "Draft after the backup"}).json()["id"]
            answers = _reference_queries(server)
            server.stop(signal.SIGKILL)
            failed_at, clock = time.time(), time.monotonic()
            live = st._connect(server.data / "catalog.db", read_only=True)
            before = st.fingerprint(live)
            live.close()
            for f in server.data.glob("catalog.db*"):
                f.unlink()

            # First into a separate database, compared with the backup it came from.
            separate = json.loads(_service_cli("--data", base / "separate", "restore", base / "backup.db"))
            source = st._connect(base / "backup.db", read_only=True)
            expect(separate == st.fingerprint(source), "the separate restore differs from the backup")
            source.close()

            json.loads(_service_cli("--data", server.data, "restore", base / "backup.db"))
            merged = json.loads(_service_cli("--data", server.data, "rebuild"))
            expect(merged["refused"] == {}, f"refused manifests: {merged['refused']}")
            server.start()
            expect(server.finish(busy["id"])["state"] == "succeeded", "the job that was running in the backup")
            ready = server.http.get("/health/ready").status_code == 200
            rto = time.monotonic() - clock
            expect(ready, "not ready after the restore")
            after = _reference_queries(server)
            lost = [k for k in answers if k not in after]
            expect(not lost and all(after[k] == answers[k] for k in answers if k not in ("campaigns", "runs")), "a run answers differently after the restore")
            expect(after["runs"]["items"] == answers["runs"]["items"], "the run list differs")
            missing = {c["id"] for c in answers["campaigns"]["items"]} - {c["id"] for c in after["campaigns"]["items"]}
            expect(missing == {draft}, "the loss after the backup is not exactly the draft campaign")
            replay = server.http.post(f"/api/v1/campaigns/{busy['campaign_id']}/jobs", json=JOB | {"scenario": "two-holes"}, headers={"Idempotency-Key": "drill-running"})
            expect(replay.json().get("id") == busy["id"], "an idempotency key was forgotten")
            server.stop()
            restored = st._connect(server.data / "catalog.db", read_only=True)
            final = st.fingerprint(restored)
            restored.close()

            # Without any backup: results come back from the manifests alone.
            for f in server.data.glob("catalog.db*"):
                f.unlink()
            t = time.monotonic()
            rebuilt = json.loads(_service_cli("--data", server.data, "rebuild"))
            rebuild_s = time.monotonic() - t
            alone = st._connect(server.data / "catalog.db", read_only=True)
            only = st.fingerprint(alone)
            alone.close()
            expect(rebuilt["jobs"] == 5 and rebuilt["refused"] == {}, f"rebuild: {rebuilt}")
            for name in RESULTS:
                expect(final[name] == before[name], f"{name} differs after restore")
                expect(only[name] == before[name], f"{name} differs after rebuild")
        finally:
            server.stop(signal.SIGKILL)
    report = {"simulated_failure": storage_restore.__doc__.split("\n    "), "rto_s": round(rto, 2), "rebuild_only_s": round(rebuild_s, 2), "backup_s": round(backup_s, 2),
              "rpo": {"backup_age_s": round(failed_at - backed_up_at, 2), "lost": ["one draft campaign created after the backup"],
                      "rule": "finished work is recovered from its manifest; drafts, failed and cancelled jobs since the last backup are lost"},
              "reference_queries": len(answers), "tables": {k: v["rows"] for k, v in final.items()}, "digests": {k: final[k]["sha256"] for k in RESULTS}, "problems": problems,
              "verdict": "FAIL" if problems else "PASS"}
    evidence("P12", "storage-restore", report, started)
    if problems:
        raise BfError("restore drill: " + "; ".join(problems))
    print(f"storage-restore: {len(answers)} reference queries equal; service back in {report['rto_s']} s; rebuild without a backup {report['rebuild_only_s']} s")
    return report


# ---- load ----

def _fill(directory: Path, runs: int) -> None:
    """Copies one real result under new ids until the catalog holds a season's worth of runs."""
    from service import catalog, store as st

    store = st.Store(directory)
    try:
        path = next((directory / "jobs").glob("*/attempt-1"))
        m, sha = catalog.verify_manifest(path)
        with store.write() as db:
            for i in range(runs - 1):
                x = copy.deepcopy(m)
                x["job"]["id"] = st.new_id("job")
                r = x["runs"][0]
                r |= {"id": st.new_id("run"), "artifacts": [], "incidents": [y | {"id": st.new_id("inc")} for y in r["incidents"]]}
                db.execute("INSERT INTO job SELECT ?, actor, ?, request_digest, request_json, campaign_id, trace_id, state, attempt, done, total, cancel_requested, created_at, started_at, "
                           "finished_at, heartbeat_at, exit_code, error_code, manifest_digest FROM job WHERE id = ?", (x["job"]["id"], f"copy-{i}", m["job"]["id"]))
                catalog.project(db, x, sha, "unused")
    finally:
        store.close()


async def _reader(host: str, port: int, token: str, paths: list[str], rate: float | None, end: float, skip: float, bad_share: float, seed: int) -> tuple[list[float], int, int]:
    rng, latency, wrong, refused = random.Random(seed), [], 0, 0
    r, w = await asyncio.open_connection(host, port)
    due = time.monotonic() + (rng.random() / rate if rate else 0)
    while (due if rate else time.monotonic()) < end:
        if rate and (wait := due - time.monotonic()) > 0:
            await asyncio.sleep(wait)
        started = due if rate else time.monotonic()
        bad = rng.random() < bad_share
        w.write(f"GET {rng.choice(paths)} HTTP/1.1\r\nHost: {host}:{port}\r\nAuthorization: Bearer {'wrong' if bad else token}\r\n\r\n".encode())
        head = (await r.readuntil(b"\r\n\r\n")).decode("latin-1").lower()
        length = int(head.split("content-length: ", 1)[1].split("\r\n", 1)[0])
        await r.readexactly(length)
        refused += bad
        wrong += int(head.split(" ", 2)[1]) != (401 if bad else 200)
        if started >= skip:
            latency.append((time.monotonic() - started) * 1000)
        due += 1 / rate if rate else 0
    w.close()
    return latency, wrong, refused


def _readers(args: tuple) -> tuple[list[float], int, int]:
    count, *rest, seed = args

    async def all_() -> list:
        return await asyncio.gather(*(_reader(*rest, seed * 1000 + i) for i in range(count)))

    rows = asyncio.run(all_())
    return [x for r in rows for x in r[0]], sum(r[1] for r in rows), sum(r[2] for r in rows)


def _summary(samples: list[float]) -> dict:
    s = sorted(samples)
    rank = lambda q: round(s[max(0, -(-len(s) * q // 1000) - 1)], 2)
    return {"requests": len(s), "p50_ms": rank(500), "p95_ms": rank(950), "p99_ms": rank(990), "max_ms": round(s[-1], 2)}


def _rss_kib(pid: int) -> int:
    return int(next(x for x in Path(f"/proc/{pid}/status").read_text().splitlines() if x.startswith("VmRSS")).split()[1])


def bench_service() -> dict:
    from websockets.sync.client import connect

    from .testing import build

    started = time.time()
    guard(need_disk=1 << 30)
    build("release")
    p = json.loads((ROOT / "configs/protocols/service-v1.json").read_text())
    with tempfile.TemporaryDirectory(dir=ARTIFACTS, prefix="load-") as tmp:
        server = Server(Path(tmp) / "data")
        try:
            run_id = server.finish(server.submit("load-000001")["id"])["run_ids"][0]
            server.stop()
            _fill(server.data, p["catalog_runs"])
            server.start()
            if (n := server.http.get("/api/v1/runs").json()["total"]) != p["catalog_runs"]:
                raise BfError(f"the catalog holds {n} runs")
            export = next(a for a in server.http.get(f"/api/v1/runs/{run_id}").json()["artifacts"] if a["type"] == "events")
            job = server.http.get("/api/v1/jobs?limit=1").json()["items"][0]["id"]
            paths = ["/api/v1/runs", "/api/v1/runs?limit=100", f"/api/v1/runs/{run_id}", f"/api/v1/runs/{run_id}/metrics", f"/api/v1/runs/{run_id}/incidents", "/api/v1/candidates", f"/api/v1/jobs/{job}"]
            host, port = "127.0.0.1", int(server.url.rsplit(":", 1)[1])
            cells = [(mode, n, 0, False) for mode in ("scheduled", "saturated") for n in p["readers"]]
            cells += [("scheduled", p["target"]["readers"], n, False) for n in p["slow_subscribers"]] + [("scheduled", p["target"]["readers"], 0, True)]
            samples: dict[tuple, list] = {c: [] for c in cells}
            facts: dict[tuple, dict] = {c: {"unexpected": 0, "refused_401": 0, "exported_bytes": 0, "rss_growth_kib": 0, "frames_dropped": 0} for c in cells}
            dropped = lambda: int(next(x for x in server.http.get("/metrics").text.splitlines() if 'outcome="dropped"' in x).rsplit(" ", 1)[1])
            rng = random.Random(12)
            with machine(exclusive=True), multiprocessing.get_context("spawn").Pool(2) as pool:
                env = environment()
                for round_ in range(p["rounds"]):
                    for cell in rng.sample(cells, len(cells)):
                        mode, readers, slow, exporting = cell
                        f = facts[cell]
                        with contextlib.ExitStack() as opened:
                            views = []
                            for _ in range(slow):
                                ws = opened.enter_context(connect(f"ws://{host}:{port}/api/v1/runs/{run_id}/views", additional_headers=server.auth, compression=None, max_queue=1, close_timeout=1))
                                lost, i = dropped(), 0
                                while dropped() == lost:  # fill the buffers until this client is really behind
                                    if i > 20_000:
                                        raise BfError("a client that never reads caused no backpressure")
                                    for i in range(i, i + 500):
                                        ws.send(json.dumps({"type": "seek", "position": i % 50}))
                                views.append(ws)
                            for ws in views:
                                ws.send('{"type":"play","percent":0.05}')
                            rss, lost = _rss_kib(server.process.pid), dropped()
                            begin = time.monotonic() + 0.3
                            skip, end = begin + p["warmup_seconds"], begin + p["warmup_seconds"] + p["seconds"]
                            shares = [readers - readers // 2, readers // 2]
                            jobs = pool.map_async(_readers, [(n, host, port, server.token, paths, p["scheduled_rate_per_reader"] if mode == "scheduled" else None, end, skip,
                                                              p["unauthenticated_share"], round_ * 10 + i) for i, n in enumerate(shares) if n], chunksize=1)
                            while exporting and time.monotonic() < end:
                                f["exported_bytes"] += len(server.http.get(f"/api/v1/artifacts/{export['id']}").content)
                            for latency, wrong, refused in jobs.get(60):
                                samples[cell] += latency
                                f["unexpected"] += wrong
                                f["refused_401"] += refused
                            f["rss_growth_kib"] = max(f["rss_growth_kib"], _rss_kib(server.process.pid) - rss)
                            f["frames_dropped"] += dropped() - lost
        finally:
            server.stop()
    rows = []
    for cell in cells:
        mode, readers, slow, exporting = cell
        s = _summary(samples[cell])
        row = {"mode": mode, "readers": readers, "slow_subscribers": slow, "exporting": exporting, **s, "requests_per_s": round(s["requests"] / p["rounds"] / p["seconds"], 1), **facts[cell]}
        if exporting:
            row["export_mb_per_s"] = round(facts[cell]["exported_bytes"] / 1e6 / p["rounds"] / (p["seconds"] + p["warmup_seconds"]), 1)
        rows.append(row)
        print(f"service: {mode:9} {readers:2} readers, {slow} slow views{', exporting' if exporting else ''}: {row['requests_per_s']:7} req/s, p95 {s['p95_ms']} ms, p99 {s['p99_ms']} ms, unexpected {row['unexpected']}")
    t = p["target"]
    judged = [r for r in rows if r["readers"] == t["readers"] and not r["slow_subscribers"] and not r["exporting"]]
    met = all(r["p95_ms"] < t["p95_ms"] and r["p99_ms"] < t["p99_ms"] for r in judged)
    wrong = sum(r["unexpected"] for r in rows)
    if any(r["slow_subscribers"] and not r["frames_dropped"] for r in rows):
        raise BfError("the slow views were not slow; their rows prove nothing")
    evidence("P12", "load", {"protocol": p, "catalog_runs": p["catalog_runs"], "environment": env, "cells": rows, "target": t | {"status": "MET" if met else "MISSED"},
                             "load_generator": "two processes on the same machine, sharing its cores with the service", "verdict": "FAIL" if wrong else "PASS"}, started)
    if wrong:
        raise BfError(f"{wrong} responses had an unexpected status")
    print(f"service: target at {t['readers']} readers {'MET' if met else 'MISSED'}")
    return {"cells": rows}
