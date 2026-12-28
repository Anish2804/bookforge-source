import hashlib
import json
import time

import pytest
from websockets.exceptions import ConnectionClosed, InvalidStatus
from websockets.sync.client import connect

from service import store as st

from bflib.service import children, wait_for


def sse(server, job, last=None):
    with server.http.stream("GET", f"/api/v1/jobs/{job}/stream", headers={} if last is None else {"Last-Event-ID": str(last)}) as r:
        assert r.headers["content-type"].startswith("text/event-stream")
        for block in r.read().decode().split("\n\n"):
            if block and not block.startswith(":"):
                f = dict(x.split(": ", 1) for x in block.split("\n"))
                yield int(f["id"]), f["event"], json.loads(f["data"])


def view(server, query="", **more):
    more.setdefault("additional_headers", server.auth)
    return connect(server.url.replace("http", "ws") + f"/api/v1/runs/{server.run_id}/views{query}", compression=None, **more)


def ask(ws, **command):
    ws.send(json.dumps(command))
    return json.loads(ws.recv(timeout=5))


def test_a_stream_can_resume_without_loss_or_repeats(recorded):
    full = list(sse(recorded, recorded.job_id))
    assert [i for i, _, _ in full] == list(range(1, len(full) + 1)) and full[-1][2]["state"] == "succeeded"
    assert list(sse(recorded, recorded.job_id, last=3)) == full[3:]


def test_an_id_the_job_never_issued_gets_a_snapshot(recorded):
    (_, kind, data), = sse(recorded, recorded.job_id, last=10_000)
    assert kind == "snapshot" and data["state"] == "succeeded"


def test_a_reader_that_missed_history_gets_a_snapshot(server):
    j = server.finish(server.submit("history-001")["id"])
    server.stop()
    db = st._connect(server.data / "catalog.db")
    db.execute("DELETE FROM job_event WHERE ordinal < 5")
    db.close()
    server.start()
    (id_, kind, data), = sse(server, j["id"], last=2)
    assert kind == "snapshot" and data["state"] == "succeeded" and id_ == max(i for i, _, _ in sse(server, j["id"], last=4))


def test_events_page_in_order_and_hide_generator_truth(recorded):
    seen, after = [], 960
    for _ in range(3):
        p = recorded.http.get(f"/api/v1/runs/{recorded.run_id}/events", params={"after": after, "limit": 30}).json()
        seen += p["items"]
        after = p["next_after"]
    assert [x["ordinal"] for x in seen] == list(range(961, 1051))  # crosses a row group
    assert [x["at_ns"] for x in seen] == sorted(x["at_ns"] for x in seen)
    total = p["total"]
    last = recorded.http.get(f"/api/v1/runs/{recorded.run_id}/events", params={"after": total - 2}).json()
    assert len(last["items"]) == 1 and last["next_after"] is None
    assert recorded.http.get(f"/api/v1/runs/{recorded.run_id}/events", params={"after": total + 5}).json()["items"] == []


def test_artifacts_are_exact_and_cacheable(recorded):
    a = next(x for x in recorded.http.get(f"/api/v1/runs/{recorded.run_id}").json()["artifacts"] if x["type"] == "events")
    r = recorded.http.get(f"/api/v1/artifacts/{a['id']}")
    assert hashlib.sha256(r.content).hexdigest() == a["digest"] and int(r.headers["content-length"]) == a["bytes"] == len(r.content)
    assert recorded.http.get(f"/api/v1/artifacts/{a['id']}", headers={"If-None-Match": r.headers["etag"]}).status_code == 304
    assert "relative_key" not in a


@pytest.mark.parametrize("damage", ["change", "symlink", "remove"])
def test_a_damaged_artifact_is_not_served(server, damage, tmp_path):
    j = server.finish(server.submit("damage-0001")["id"])
    a = next(x for x in server.http.get(f"/api/v1/runs/{j['run_ids'][0]}").json()["artifacts"] if x["type"] == "events")
    path = server.data / "jobs" / j["id"] / "attempt-1" / "events.parquet"
    raw = path.read_bytes()
    path.unlink()
    if damage == "change":
        path.write_bytes(raw[:-1] + bytes([raw[-1] ^ 1]))
    elif damage == "symlink":
        outside = tmp_path / "outside"
        outside.write_bytes(raw)
        path.symlink_to(outside)
    r = server.http.get(f"/api/v1/artifacts/{a['id']}")
    assert r.status_code == 503 and r.json()["error"]["code"] in ("artifact_damaged", "artifact_unavailable")


def test_replies_are_not_held_back_by_the_socket(recorded):
    """A delayed acknowledgement costs at least 40 ms per request, whatever the machine's speed."""
    took = [recorded.http.get("/api/v1/datasets?limit=1").elapsed.total_seconds() for _ in range(21)]
    assert sorted(took)[10] < 0.03


def test_recovery_runs_are_not_comparable(recorded):
    r = recorded.http.get("/api/v1/compare", params={"left": recorded.run_id, "right": recorded.run_id})
    assert r.status_code == 422 and r.json()["error"]["code"] == "incomparable"


def test_a_view_seeks_steps_and_resumes(recorded):
    with view(recorded) as ws:
        first = json.loads(ws.recv(timeout=5))
        assert first["schema"] == "bf.view.v1" and first["view"]["position"] == 0 and first["source"] == "recorded"
        at = ask(ws, type="seek", position=5000)
        assert at["refresh"] == at["view"]["position"] == 5000 and at["sequence"] > first["sequence"]
        assert ask(ws, type="step", count=-10)["refresh"] == 4990
        assert ask(ws, type="seek", position=10**12)["refresh"] == at["inputs"]
    with view(recorded, "?refresh=5000") as ws:
        assert json.loads(ws.recv(timeout=5))["view"] == at["view"]


def test_playback_advances_and_starts_from_the_last_seek(recorded):
    with view(recorded, "?refresh=9000") as ws:
        ws.recv(timeout=5)
        ws.send('{"type":"play","percent":0.5}')
        for _ in range(3):
            ws.recv(timeout=5)
        ws.send('{"type":"seek","position":100}')
        ws.send('{"type":"play","percent":0.01}')
        time.sleep(0.5)
        ws.send('{"type":"pause"}')
        while (last := json.loads(ws.recv(timeout=5)))["playing"] or last["refresh"] > 8000:
            pass
        assert 100 <= last["refresh"] < 1000


@pytest.mark.parametrize("text", ["{", '{"type":"shell"}', '{"type":"seek","position":-1}', '{"type":"play","percent":NaN}', '{"type":"seek","position":1,"x":"quit"}', "x" * 5000])
def test_a_bad_command_closes_the_view(recorded, text):
    with view(recorded) as ws:
        ws.recv(timeout=5)
        ws.send(text)
        with pytest.raises(ConnectionClosed) as e:
            for _ in range(5):
                ws.recv(timeout=5)
        assert e.value.rcvd.code in (1008, 1009)


def test_views_need_a_session_and_the_right_origin(recorded):
    cookie = {"Cookie": f"bookforge_session={recorded.token}"}
    refused = [{"additional_headers": {}}, {"additional_headers": {"Authorization": "Bearer x"}}, {"additional_headers": cookie}, {"additional_headers": cookie, "origin": "http://evil.example"},
               {"origin": "http://evil.example"}]
    for options in refused:
        with pytest.raises(InvalidStatus) as e, view(recorded, **options):
            pass
        assert e.value.response.status_code == 403
    with view(recorded, additional_headers=cookie, origin=recorded.url) as ws:
        assert ws.recv(timeout=5)


def test_leaving_ends_the_replay_process_and_frees_the_place(recorded):
    before = set(children(recorded.process.pid))
    open_ = [view(recorded).__enter__() for _ in range(8)]
    for ws in open_:
        ws.recv(timeout=5)
    with pytest.raises(InvalidStatus), view(recorded):
        pass
    for ws in open_:
        ws.close()
    wait_for(lambda: set(children(recorded.process.pid)) <= before, 5)
    with view(recorded) as ws:
        ws.recv(timeout=5)


def test_a_client_that_stops_reading_costs_frames_not_memory(recorded):
    """The stalled view's socket fills; the service drops frames and keeps answering everyone else."""
    rss = lambda: int(next(x for x in open(f"/proc/{recorded.process.pid}/status") if x.startswith("VmRSS")).split()[1])
    with view(recorded, max_queue=1) as stalled:
        stalled.recv(timeout=5)
        before = rss()
        for i in range(6000):  # every seek produces a frame nobody reads
            stalled.send(json.dumps({"type": "seek", "position": i % 50}))
            if i % 1000 == 0:
                assert recorded.http.get("/api/v1/runs").elapsed.total_seconds() < 1
        wait_for(lambda: "dropped\"} 0\n" not in recorded.http.get("/metrics").text, 20)
        assert rss() - before < 32 << 10
