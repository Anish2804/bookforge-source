"""Supervises jobs: one at a time, in a child process, with progress, cancellation and recovery."""

from __future__ import annotations

import json
import logging
import os
import shutil
import signal
import sqlite3
import subprocess
import sys
import threading
import time
from pathlib import Path

from .catalog import project, verify_manifest
from .security import Bucket
from .store import Store, StoreError, now

log = logging.getLogger("bookforge.runner")

TERMINAL = ("succeeded", "failed", "cancelled")
QUEUE_LIMIT = 16
JOB_SECONDS = 600
GRACE_SECONDS = 5
HEARTBEAT_SECONDS = 2
KEEP_EVENTS = 200
PROGRESS_PER_SECOND, PROGRESS_BURST = 10, 20
MAX_ATTEMPTS = 2
STORAGE_LIMIT = 2 << 30
# The environment of a worker. PYTHONPATH and BF_STATE say where a container keeps its packages and files.
PASSED_ON = ("PATH", "HOME", "LANG", "PYTHONPATH", "PYTHONDONTWRITEBYTECODE", "BF_LAB", "BF_BENCH_CPU", "BF_STATE", "BF_CONTAINER", "BF_SYSTEM_RESERVE_GIB", "BF_DATA_RESERVE_GIB")
EXIT_ERRORS = {10: "mains_power_required", 11: "insufficient_resources", -signal.SIGKILL: "killed", 143: "terminated", -signal.SIGTERM: "terminated"}


def add_event(db, job_id: str, kind: str, payload: dict) -> None:
    ordinal = db.execute("SELECT coalesce(max(ordinal), 0) + 1 FROM job_event WHERE job_id = ?", (job_id,)).fetchone()[0]
    db.execute("INSERT INTO job_event VALUES (?, ?, ?, ?, ?)", (job_id, ordinal, now(), kind, json.dumps(payload)))
    db.execute("DELETE FROM job_event WHERE job_id = ? AND ordinal <= ?", (job_id, ordinal - KEEP_EVENTS))


class Runner:
    def __init__(self, store: Store, hardware: dict, *, job_seconds: float = JOB_SECONDS):
        self.store, self.hardware, self.job_seconds = store, hardware, job_seconds
        self.jobs_dir = store.directory / "jobs"
        self.jobs_dir.mkdir(exist_ok=True)
        self._wake, self._stop = threading.Event(), threading.Event()
        self._child: tuple[str, subprocess.Popen] | None = None
        self._child_lock = threading.Lock()
        self._thread = threading.Thread(target=self._loop, name="jobs", daemon=True)

    def start(self) -> None:
        self._recover()
        self._thread.start()

    def alive(self) -> bool:
        return self._thread.is_alive()

    def wake(self) -> None:
        self._wake.set()

    def stop(self) -> None:
        """Interrupted jobs stay `running` in the catalog and are retried by the next start."""
        self._stop.set()
        self._wake.set()
        self._terminate()
        self._thread.join(GRACE_SECONDS + 5)

    def cancel(self, job_id: str) -> None:
        with self._child_lock:
            if self._child is not None and self._child[0] == job_id:
                _signal(self._child[1], signal.SIGTERM)
        self._wake.set()

    def _terminate(self) -> None:
        with self._child_lock:
            if self._child is not None:
                _signal(self._child[1], signal.SIGTERM)

    def _recover(self) -> None:
        """After a restart: publish what finished, retry what did not. The kernel already ended the children."""
        for job in self.store.all("SELECT * FROM job WHERE state = 'running'"):
            directory = self._directory(job["id"], job["attempt"])
            if (directory / "manifest.json").exists():
                self._publish(job["id"], directory)
            elif job["cancel_requested"]:
                self._finish(job["id"], "cancelled")
            elif job["attempt"] < MAX_ATTEMPTS:
                with self.store.write() as db:
                    db.execute("UPDATE job SET state = 'queued', done = 0, heartbeat_at = NULL WHERE id = ?", (job["id"],))
                    add_event(db, job["id"], "state", {"state": "queued", "reason": "service_restarted"})
            else:
                self._finish(job["id"], "failed", error="service_restarted")

    def _hardware(self, hardware_id: str) -> dict:
        h = dict(self.store.one("SELECT * FROM hardware WHERE id = ?", hardware_id))
        cache = json.loads(h.pop("cache_json"))
        return h | {"cache": cache}

    def _directory(self, job_id: str, attempt: int) -> Path:
        return self.jobs_dir / job_id / f"attempt-{attempt}"

    def _loop(self) -> None:
        while not self._stop.is_set():
            job = self._claim()
            if job is None:
                self._wake.wait(1)
                self._wake.clear()
                continue
            try:
                self._run(job)
            except Exception:
                log.exception("job supervision failed", extra={"job_id": job["id"], "trace_id": job["trace_id"]})
                self._finish(job["id"], "failed", error="internal")

    def _claim(self) -> dict | None:
        with self.store.write() as db:
            row = db.execute("SELECT * FROM job WHERE state = 'queued' ORDER BY id LIMIT 1").fetchone()
            if row is None:
                return None
            t = now()
            db.execute("UPDATE job SET state = 'running', attempt = attempt + 1, started_at = ?, heartbeat_at = ? WHERE id = ?", (t, t, row["id"]))
            add_event(db, row["id"], "state", {"state": "running", "attempt": row["attempt"] + 1})
        return dict(row) | {"attempt": row["attempt"] + 1}

    def _run(self, job: dict) -> None:
        directory = self._directory(job["id"], job["attempt"])
        if (directory / "manifest.json").exists():  # a restored catalog may still queue work that later finished
            return self._publish(job["id"], directory)
        shutil.rmtree(directory, ignore_errors=True)
        directory.mkdir(parents=True)
        campaign = dict(self.store.one("SELECT * FROM campaign WHERE id = ?", job["campaign_id"]))
        assignments = [{k: a[k] for k in ("dataset_id", "candidate_id", "split", "stage")} for a in self.store.all("SELECT * FROM assignment WHERE campaign_id = ?", job["campaign_id"])]
        described = {k: job[k] for k in ("id", "actor", "idempotency_key", "campaign_id", "trace_id", "total", "created_at")} | {"request": json.loads(job["request_json"])}
        (directory / "job.json").write_text(json.dumps({"job": described, "campaign": campaign, "assignments": assignments, "attempt": job["attempt"],
                                                       "hardware": self.hardware, "campaign_hardware": self._hardware(campaign["hardware_id"])}))
        fields = {"job_id": job["id"], "trace_id": job["trace_id"]}
        with open(directory / "worker.log", "wb") as errors:
            child = subprocess.Popen([sys.executable, "-m", "service.worker", str(directory)], cwd=Path(__file__).resolve().parents[1], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                     stderr=errors, start_new_session=True, env={k: v for k, v in os.environ.items() if k in PASSED_ON} | {"BF_SUPERVISOR": str(os.getpid())})
        with self._child_lock:
            self._child = (job["id"], child)
        log.info("job started", extra=fields | {"attempt": job["attempt"]})
        reader = threading.Thread(target=self._progress, args=(job["id"], child), daemon=True)
        reader.start()
        timed_out = self._watch(job["id"], child)
        reader.join(GRACE_SECONDS)
        with self._child_lock:
            self._child = None
        cancelled = self.store.one("SELECT cancel_requested FROM job WHERE id = ?", job["id"])["cancel_requested"]
        if (directory / "manifest.json").exists():  # the work was complete before anything interrupted it
            self._publish(job["id"], directory)
        elif self._stop.is_set() and not cancelled:
            return
        elif cancelled:
            self._finish(job["id"], "cancelled", exit_code=child.returncode)
            shutil.rmtree(directory, ignore_errors=True)
        else:
            self._finish(job["id"], "failed", exit_code=child.returncode, error="timeout" if timed_out else EXIT_ERRORS.get(child.returncode, "worker_failed"))

    def _watch(self, job_id: str, child: subprocess.Popen) -> bool:
        deadline, stop_by, timed_out = time.monotonic() + self.job_seconds, None, False
        beat = 0.0
        while child.poll() is None:
            t = time.monotonic()
            if t - beat >= HEARTBEAT_SECONDS:
                beat = t
                with self.store.write() as db:
                    db.execute("UPDATE job SET heartbeat_at = ? WHERE id = ?", (now(), job_id))
                if stop_by is None and self.store.one("SELECT cancel_requested FROM job WHERE id = ?", job_id)["cancel_requested"]:
                    _signal(child, signal.SIGTERM)
                    stop_by = t + GRACE_SECONDS
            if stop_by is None and (t > deadline or self._stop.is_set()):
                timed_out = t > deadline
                _signal(child, signal.SIGTERM)
                stop_by = t + GRACE_SECONDS
            if stop_by is not None and t > stop_by:
                _signal(child, signal.SIGKILL)
            try:
                child.wait(0.1)
            except subprocess.TimeoutExpired:
                continue
        _signal(child, signal.SIGKILL)  # whatever the worker started must not outlive it
        return timed_out

    def _progress(self, job_id: str, child: subprocess.Popen) -> None:
        """Every line is read, so the worker never blocks. A flood is thinned, and the last one is always stored."""
        waiting, budget = None, Bucket(PROGRESS_PER_SECOND, PROGRESS_BURST)

        def save() -> None:
            with self.store.write() as db:
                if db.execute("UPDATE job SET done = min(?, total) WHERE id = ? AND state = 'running'", (waiting["done"], job_id)).rowcount:
                    add_event(db, job_id, "progress", waiting)

        for line in iter(lambda: child.stdout.readline(4096), b""):
            try:
                p = json.loads(line)
                waiting = {"done": int(p["done"]), "note": str(p["note"])[:200]}
            except (ValueError, KeyError, TypeError):
                continue
            if budget.take():
                save()
                waiting = None
        if waiting is not None:
            save()

    def _publish(self, job_id: str, directory: Path) -> None:
        try:
            m, sha = verify_manifest(directory)
            if m["job"]["id"] != job_id:
                raise StoreError("the manifest belongs to another job")
            with self.store.write() as db:
                project(db, m, sha, directory.relative_to(self.store.directory).as_posix())
                self._end(db, job_id, "succeeded", exit_code=0, manifest=sha)
        except (StoreError, OSError, ValueError, KeyError, sqlite3.IntegrityError) as e:
            log.error("manifest refused: %s", e, extra={"job_id": job_id})
            (directory / "manifest.json").rename(directory / "manifest.refused")
            self._finish(job_id, "failed", error="invalid_manifest")
            return
        log.info("job published", extra={"job_id": job_id, "runs": len(m["runs"])})

    def _finish(self, job_id: str, state: str, *, exit_code: int | None = None, error: str | None = None) -> None:
        with self.store.write() as db:
            self._end(db, job_id, state, exit_code=exit_code, error=error)
        log.info("job ended", extra={"job_id": job_id, "state": state, "reason": error})

    @staticmethod
    def _end(db, job_id: str, state: str, *, exit_code: int | None = None, error: str | None = None, manifest: str | None = None) -> None:
        changed = db.execute("UPDATE job SET state = ?, finished_at = ?, exit_code = ?, error_code = ?, manifest_digest = ?, done = CASE WHEN ? = 'succeeded' THEN total ELSE done END "
                             "WHERE id = ? AND state IN ('queued', 'running')", (state, now(), exit_code, error, manifest, state, job_id)).rowcount
        if changed:
            add_event(db, job_id, "state", {"state": state, "error_code": error})


def _signal(child: subprocess.Popen, number: int) -> None:
    try:
        os.killpg(child.pid, number)  # the child leads its own group, so this never reaches the service
    except ProcessLookupError:
        pass
