import json
import os
import resource
import signal
import subprocess
import sys
import time

import pytest

from service import catalog, runner as rn, store as st

from bflib.common import ROOT
from bflib.service import CAMPAIGN, JOB, alive, children, wait_for


def test_a_crash_ends_the_children_and_the_job_is_retried_once(server):
    j = server.submit("crash-00001")
    wait_for(lambda: server.job(j["id"])["done"] == 1)  # judging has begun and takes about a second
    pids = children(server.process.pid)
    assert pids
    server.stop(signal.SIGKILL)
    wait_for(lambda: not any(alive(p) for p in pids), 0.4)  # sooner than the work could end by itself
    assert not (server.data / "jobs" / j["id"] / "attempt-1" / "manifest.json").exists()
    server.start()
    done = server.finish(j["id"])
    assert (done["state"], done["attempt"], len(done["run_ids"])) == ("succeeded", 2, 1)
    assert server.http.get("/api/v1/runs").json()["total"] == 1


def test_work_finished_before_a_crash_is_published_not_repeated(server):
    j = server.finish(server.submit("late-000001")["id"])
    server.stop()
    db = st._connect(server.data / "catalog.db")
    for t in ("incident", "artifact", "metric", "run"):
        db.execute(f"DELETE FROM {t}")
    db.execute("UPDATE job SET state = 'running', finished_at = NULL, manifest_digest = NULL")
    db.close()
    server.start()
    again = server.finish(j["id"])
    assert again["attempt"] == 1 and again["run_ids"] == j["run_ids"] and again["manifest_digest"] == j["manifest_digest"]


def test_a_changed_result_is_never_catalogued(server):
    j = server.finish(server.submit("tamper-0001")["id"])
    server.stop()
    db = st._connect(server.data / "catalog.db")
    for t in ("incident", "artifact", "metric", "run"):
        db.execute(f"DELETE FROM {t}")
    db.execute("UPDATE job SET state = 'running', finished_at = NULL, manifest_digest = NULL")
    db.close()
    events = server.data / "jobs" / j["id"] / "attempt-1" / "events.parquet"
    raw = bytearray(events.read_bytes())
    raw[len(raw) // 2] ^= 1
    events.write_bytes(raw)
    server.start()
    again = server.finish(j["id"])
    assert (again["state"], again["error_code"], again["run_ids"]) == ("failed", "invalid_manifest", [])
    assert server.http.get("/api/v1/runs").json()["total"] == 0


def test_a_full_disk_refuses_changes_and_keeps_answering(server):
    finished = server.finish(server.submit("before-full1")["id"])
    campaign = server.http.post("/api/v1/campaigns", json=CAMPAIGN).json()["id"]
    limits = resource.prlimit(server.process.pid, resource.RLIMIT_FSIZE)
    resource.prlimit(server.process.pid, resource.RLIMIT_FSIZE, (4096, limits[1]))  # writes beyond it fail, as on a full disk
    refused = server.http.post(f"/api/v1/campaigns/{campaign}/jobs", json=JOB, headers={"Idempotency-Key": "during-full1"})
    assert (refused.status_code, refused.json()["error"]["code"]) == (503, "storage_unavailable")
    assert server.http.get("/health/live").status_code == 200
    assert server.job(finished["id"]) == finished
    resource.prlimit(server.process.pid, resource.RLIMIT_FSIZE, limits)
    assert server.finish(server.submit("during-full1")["id"])["state"] == "succeeded"
    assert server.http.get("/api/v1/runs").json()["total"] == 2


def test_cancelling_a_running_job_stops_its_processes(server):
    j = server.submit("cancel-0001")
    wait_for(lambda: children(server.process.pid))
    pids = children(server.process.pid)
    assert server.http.post(f"/api/v1/jobs/{j['id']}/cancel").status_code == 202
    done = server.finish(j["id"])
    assert done["state"] == "cancelled" and done["run_ids"] == []
    assert not any(alive(p) for p in pids)
    assert not (server.data / "jobs" / j["id"] / "attempt-1").exists()


def test_sigterm_stops_quickly_with_work_and_a_stream_open(server):
    j = server.submit("term-000001")
    wait_for(lambda: server.job(j["id"])["state"] == "running")
    pids = children(server.process.pid)
    with server.http.stream("GET", f"/api/v1/jobs/{j['id']}/stream") as r:
        next(r.iter_lines())
        assert server.stop() < 5
    assert server.process.returncode in (0, -signal.SIGTERM)
    assert not any(alive(p) for p in pids) and not server.session_file.exists()
    server.start()
    assert server.finish(j["id"])["state"] == "succeeded"


def test_a_second_instance_neither_starts_nor_disturbs_the_first(server):
    r = subprocess.run([sys.executable, "-m", "service", "--data", str(server.data), "run", "--port", "0", "--session-file", str(server.session_file)], cwd=ROOT, capture_output=True, text=True, timeout=20)
    assert r.returncode == 1 and "owns this data directory" in r.stderr
    assert json.loads(server.session_file.read_text())["token"] == server.token
    assert server.http.get("/api/v1/datasets").status_code == 200


@pytest.mark.skipif(os.geteuid() == 0, reason="root ignores file modes")
def test_a_directory_it_may_not_write_stops_the_start_with_a_reason(tmp_path):
    data, session = tmp_path / "data", tmp_path / "session"
    data.mkdir(mode=0o500)
    r = subprocess.run([sys.executable, "-m", "service", "--data", str(data), "run", "--port", "0", "--session-file", str(session)], cwd=ROOT, capture_output=True, text=True, timeout=20)
    assert r.returncode == 1 and str(data) in r.stderr and "Traceback" not in r.stderr
    assert not session.exists() and not list(data.iterdir())


def test_the_session_file_is_private_and_the_service_is_local(server):
    assert server.session_file.stat().st_mode & 0o777 == 0o600
    assert server.url.startswith("http://127.0.0.1:")
    port = int(server.url.rsplit(":", 1)[1])
    rows = [x.split() for x in open("/proc/net/tcp").read().splitlines()[1:]]
    assert {x[1].split(":")[0] for x in rows if x[3] == "0A" and int(x[1].split(":")[1], 16) == port} == {"0100007F"}


@pytest.fixture
def supervised(tmp_path):
    """A runner whose worker is replaced by a script, to reach failures the real worker avoids."""
    s = st.Store(tmp_path / "d")
    with s.write() as db:
        hw = catalog.sync(db)
        db.execute("INSERT INTO campaign VALUES ('cmp_x', 'n', 'p', 'r', ?, 'recovery', 1, 1, 'active', ?)", (hw["id"], st.now()))
        db.execute("INSERT INTO job (id, actor, idempotency_key, request_digest, request_json, campaign_id, trace_id, state, total, created_at) VALUES ('job_x', 'a', 'k', 'd', ?, 'cmp_x', 't', 'queued', 3, ?)",
                   (json.dumps(JOB), st.now()))
    yield s, hw
    s.close()


def supervise(monkeypatch, supervised, script, **options):
    s, hw = supervised
    real = subprocess.Popen
    monkeypatch.setattr(rn.subprocess, "Popen", lambda argv, **k: real(["sh", "-c", script], **k))
    monkeypatch.setattr(rn, "GRACE_SECONDS", 0.5)
    r = rn.Runner(s, hw, **options)
    r.start()
    wait_for(lambda: s.one("SELECT state FROM job")["state"] not in ("queued", "running"))
    r.stop()
    return dict(s.one("SELECT * FROM job"))


def test_a_timeout_kills_a_worker_that_ignores_the_signal(monkeypatch, supervised, tmp_path):
    started = time.monotonic()
    j = supervise(monkeypatch, supervised, f"trap '' TERM; sleep 60 & echo $! > {tmp_path}/pid; wait; sleep 60", job_seconds=0.3)
    assert (j["state"], j["error_code"]) == ("failed", "timeout") and time.monotonic() - started < 10
    assert not alive(int((tmp_path / "pid").read_text()))


def test_a_leftover_grandchild_is_removed(monkeypatch, supervised, tmp_path):
    j = supervise(monkeypatch, supervised, f"sleep 60 >/dev/null & echo $! > {tmp_path}/pid; exit 7")
    assert (j["state"], j["error_code"], j["exit_code"]) == ("failed", "worker_failed", 7)
    wait_for(lambda: not alive(int((tmp_path / "pid").read_text())), 3)


@pytest.mark.parametrize("code, error", [(10, "mains_power_required"), (11, "insufficient_resources")])
def test_known_exit_codes_have_names(monkeypatch, supervised, code, error):
    assert supervise(monkeypatch, supervised, f"exit {code}")["error_code"] == error


def test_garbage_and_a_flood_of_progress_are_bounded(monkeypatch, supervised):
    j = supervise(monkeypatch, supervised, """echo garbage; echo '{"done":"x"}'; echo '[]'; i=0; while [ $i -lt 400 ]; do echo '{"done":99,"note":"n"}'; i=$((i+1)); done; exit 1""")
    s = supervised[0]
    events = s.all("SELECT kind FROM job_event ORDER BY ordinal")
    assert j["done"] == 3 and len(events) < 60 and [e["kind"] for e in events][-2:] == ["progress", "state"]


def test_the_event_history_is_bounded(supervised):
    s = supervised[0]
    with s.write() as db:
        for i in range(rn.KEEP_EVENTS + 50):
            rn.add_event(db, "job_x", "progress", {"done": i})
    r = s.one("SELECT count(*) n, min(ordinal) first, max(ordinal) last FROM job_event")
    assert tuple(r) == (rn.KEEP_EVENTS, 51, rn.KEEP_EVENTS + 50)


def test_a_restored_queue_entry_keeps_its_finished_result(server):
    j = server.finish(server.submit("requeue-001")["id"])
    server.stop()
    db = st._connect(server.data / "catalog.db")
    for t in ("incident", "artifact", "metric", "run"):
        db.execute(f"DELETE FROM {t}")
    db.execute("UPDATE job SET state = 'queued', attempt = 0, started_at = NULL, finished_at = NULL, manifest_digest = NULL")
    db.close()
    server.start()
    assert server.finish(j["id"])["manifest_digest"] == j["manifest_digest"]
