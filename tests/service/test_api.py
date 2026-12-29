import json
import logging
import re
import threading
from concurrent.futures import ThreadPoolExecutor

import pytest
from fastapi.testclient import TestClient

from service import app as application
from service.security import Bucket, Session

from bflib.service import CAMPAIGN, JOB

PORT = 8799
ORIGIN = f"http://127.0.0.1:{PORT}"
SCREEN = {"name": "Screen", "objective": "throughput", "dataset_ids": ["ds-balanced-s101"], "candidate_ids": ["L167", "B2"], "seed": 73}
OPEN = {("GET", "/health/live"), ("GET", "/health/ready"), ("GET", "/api/v1/capabilities")}


@pytest.fixture(scope="module")
def svc(tmp_path_factory):
    """In process, with the job runner held still so queued jobs stay queued."""
    session = Session()
    app = application.create_app(tmp_path_factory.mktemp("api") / "data", session, PORT)
    app.state.service.runner.start = lambda: None
    app.state.service.runner.stop = lambda: None
    app.state.service.mutations = Bucket(1e9, 1_000_000)
    with TestClient(app, base_url=ORIGIN, raise_server_exceptions=False) as c:
        c.token, c.app_, c.session = session._token, app, session
        yield c


@pytest.fixture
def api(svc):
    svc.cookies.clear()
    svc.headers["Authorization"] = f"Bearer {svc.token}"
    with svc.app_.state.service.store.write() as db:
        db.execute("DELETE FROM job")
    yield svc
    svc.headers.pop("Authorization", None)


def error(r, status, code):
    assert r.status_code == status, r.text
    e = r.json()["error"]
    assert e["code"] == code and e["request_id"] == r.headers["x-request-id"]
    return e


def post_job(api, body=JOB, key="key-00000001", campaign=None):
    campaign = campaign or api.post("/api/v1/campaigns", json=CAMPAIGN).json()["id"]
    return campaign, api.post(f"/api/v1/campaigns/{campaign}/jobs", json=body, headers={"Idempotency-Key": key})


def test_every_route_needs_a_session_unless_listed(api):
    api.headers.pop("Authorization")
    checked = 0
    for path, methods in api.get("/api/v1/openapi.json").json()["paths"].items():
        for method in methods:
            if (method.upper(), path) in OPEN:
                continue
            concrete = re.sub(r"\{(\w+)_id\}", lambda m: {"campaign": "cmp", "job": "job", "run": "run", "artifact": "art"}[m[1]] + "_" + "0" * 24, path)
            r = api.request(method, concrete, headers={"Idempotency-Key": "key-00000001"}, json=CAMPAIGN if concrete.endswith("campaigns") else JOB if concrete.endswith("jobs") else None,
                            params={"left": "run_" + "0" * 24, "right": "run_" + "1" * 24} if concrete.endswith("compare") else None)
            error(r, 401, "unauthenticated")
            checked += 1
    assert checked >= 17


def test_wrong_and_expired_tokens(api, monkeypatch):
    error(api.get("/api/v1/datasets", headers={"Authorization": "Bearer nope"}), 401, "unauthenticated")
    monkeypatch.setattr(api.session, "expires", 0)
    error(api.get("/api/v1/datasets"), 401, "unauthenticated")


@pytest.mark.parametrize("host", ["evil.example", f"evil.example:{PORT}", "127.0.0.1", f"127.0.0.1:{PORT + 1}", ""])
def test_a_rebound_name_is_refused(api, host):
    error(api.get("/health/live", headers={"Host": host}), 400, "invalid_host")


def test_browser_sessions_need_origin_and_csrf(api):
    r = api.post("/api/v1/session", headers={"Origin": ORIGIN})
    cookie = r.headers["set-cookie"].lower()
    assert "httponly" in cookie and "samesite=strict" in cookie and api.token not in r.text
    csrf = r.json()["csrf_token"]
    api.headers.pop("Authorization")
    assert api.get("/api/v1/datasets").status_code == 200
    good = {"Origin": ORIGIN, "X-CSRF-Token": csrf}
    assert api.post("/api/v1/campaigns", json=CAMPAIGN, headers=good).status_code == 201
    error(api.post("/api/v1/campaigns", json=CAMPAIGN), 403, "csrf")
    error(api.post("/api/v1/campaigns", json=CAMPAIGN, headers={"Origin": ORIGIN}), 403, "csrf")
    error(api.post("/api/v1/campaigns", json=CAMPAIGN, headers={"X-CSRF-Token": csrf}), 403, "csrf")
    for origin in ("http://evil.example", "null", f"https://127.0.0.1:{PORT}"):
        error(api.post("/api/v1/campaigns", json=CAMPAIGN, headers=good | {"Origin": origin}), 403, "foreign_origin")
        error(api.post("/api/v1/session", headers={"Origin": origin}), 403, "foreign_origin")


def test_the_page_is_public_and_only_the_page(monkeypatch, tmp_path):
    page = {"/": (b"<!doctype html>", "text/html; charset=utf-8"), "/index.html": (b"<!doctype html>", "text/html; charset=utf-8"), "/service.json": (b'{"service": false}', "application/json"),
            "/assets/a-1.js": (b"1", "text/javascript")}
    site = application.site
    monkeypatch.setattr(site, "files", lambda: dict(page))
    app = application.create_app(tmp_path, Session(), PORT)
    with TestClient(app, base_url=ORIGIN) as client:
        r = client.get("/")
        assert r.status_code == 200 and r.headers["content-security-policy"] == site.POLICY and r.headers["x-content-type-options"] == "nosniff"
        assert "immutable" in client.get("/assets/a-1.js").headers["cache-control"] and r.headers["cache-control"] == "no-cache"
        assert client.get("/service.json").json() == {"service": True}
        for path in ("/../service/app.py", "/%2e%2e/service/app.py", "/assets/", "/.git/config", "/assets/a-1.js/.."):
            assert client.get(path).status_code in (401, 404), path
        error(client.get("/api/v1/datasets"), 401, "unauthenticated")
        assert client.get("/", headers={"Host": "evil.example"}).status_code == 400
        assert client.post("/").status_code == 405


def test_security_headers_and_no_cross_origin_permission(api):
    h = api.get("/api/v1/datasets", headers={"Origin": "http://evil.example"}).headers
    assert h["x-content-type-options"] == "nosniff" and h["cache-control"] == "no-store" and "default-src 'none'" in h["content-security-policy"]
    assert not any(k.startswith("access-control") for k in h)


def test_malformed_requests(api):
    post = lambda **k: api.post("/api/v1/campaigns", **k)
    error(post(content=b"{", headers={"Content-Type": "application/json"}), 400, "invalid_json")
    error(post(content=json.dumps(CAMPAIGN), headers={"Content-Type": "text/plain"}), 400, "invalid_content_type")
    error(post(content=b" " * 70_000, headers={"Content-Type": "application/json"}), 413, "too_large")
    error(post(content=iter([b"{}"]), headers={"Content-Type": "application/json"}), 400, "length_required")
    error(api.get("/api/v1/nothing"), 404, "not_found")
    error(api.delete("/api/v1/campaigns"), 405, "method_not_allowed")


@pytest.mark.parametrize("change, field", [
    ({"command": "rm"}, "command"), ({"name": ""}, "name"), ({"name": "a\nb"}, "name"), ({"seed": -1}, "seed"), ({"seed": "1"}, "seed"), ({"seed": 1.5}, "seed"),
    ({"candidate_ids": ["../../etc/passwd"]}, "candidate_ids.0"), ({"dataset_ids": ["ds-x-s1; DROP TABLE job"]}, "dataset_ids.0"), ({"candidate_ids": []}, "candidate_ids"),
    ({"dataset_ids": ["ds-nope-s1"]}, "dataset_ids"),
])
def test_values_outside_the_contract(api, change, field):
    r = api.post("/api/v1/campaigns", json=CAMPAIGN | change)
    assert r.status_code == 422 and field in [f["field"] for f in r.json()["error"]["fields"]]


@pytest.mark.parametrize("change, code", [
    ({"dataset_ids": ["ds-balanced-s301"]}, "holdout_reserved"), ({"dataset_ids": ["ds-replace_heavy-s302"]}, "holdout_reserved"), ({"candidate_ids": ["L109"]}, "ineligible_candidate"),
    ({"candidate_ids": ["L001", "B2"]}, "mixed_profiles"), ({"dataset_ids": ["ds-recovery-s1"]}, "wrong_dataset_kind"), ({"candidate_ids": ["B2", "B2"]}, "invalid_value"),
])
def test_campaigns_that_would_mislead(api, change, code):
    error(api.post("/api/v1/campaigns", json=SCREEN | change), 422, code)


def test_a_campaign_is_a_draft_with_a_location(api):
    r = api.post("/api/v1/campaigns", json=SCREEN)
    assert r.status_code == 201 and r.json()["state"] == "draft" and len(r.json()["assignments"]) == 2
    assert api.get(r.headers["location"]).json() == r.json()


def test_idempotent_job_creation(api):
    c, first = post_job(api)
    assert first.status_code == 202 and first.headers["location"].endswith(first.json()["id"])
    _, again = post_job(api, campaign=c)
    assert again.json()["id"] == first.json()["id"] and again.headers["idempotent-replay"] == "true"
    _, reused = post_job(api, JOB | {"scenario": "clean"}, campaign=c)
    error(reused, 409, "idempotency_conflict")
    assert api.get("/api/v1/jobs").json()["total"] == 1
    error(api.post(f"/api/v1/campaigns/{c}/jobs", json=JOB), 422, "invalid_value")


def test_twin_requests_create_one_job(api):
    c, _ = post_job(api, key="key-first-one")
    gate = threading.Barrier(8)

    def go(_):
        gate.wait()
        return post_job(api, key="key-twin-0001", campaign=c)[1].json()["id"]

    with ThreadPoolExecutor(8) as pool:
        assert len(set(pool.map(go, range(8)))) == 1


def test_jobs_must_fit_their_campaign(api):
    c, r = post_job(api, JOB | {"campaign": "cmp_" + "0" * 24})
    error(r, 422, "campaign_mismatch")
    screen = {"mode": "screen", "candidate_ids": ["L167"], "dataset_id": "ds-balanced-s101", "seed": 1}
    error(post_job(api, screen, campaign=c)[1], 422, "wrong_mode")
    s = api.post("/api/v1/campaigns", json=SCREEN).json()["id"]
    error(post_job(api, screen | {"candidate_ids": ["L168"]}, campaign=s)[1], 422, "outside_campaign")
    for bad in ({"parallelism": 2}, {"repetitions": 21}, {"trace": "all"}, {"flags": "-O3"}):
        error(post_job(api, screen | bad, campaign=s)[1], 422, "invalid_value")
    frozen = api.get("/api/v1/campaigns?state=frozen").json()["items"][0]["id"]
    error(post_job(api, screen, campaign=frozen)[1], 409, "campaign_frozen")
    error(post_job(api, campaign="cmp_" + "0" * 24)[1], 404, "not_found")


def test_a_full_queue_pushes_back(api):
    c, _ = post_job(api, key="key-queue-00")
    for i in range(1, application.QUEUE_LIMIT):
        assert post_job(api, key=f"key-queue-{i:02}", campaign=c)[1].status_code == 202
    r = post_job(api, key="key-queue-99", campaign=c)[1]
    assert error(r, 503, "queue_full")["retryable"] and r.headers["retry-after"]


def test_cancelling(api):
    _, r = post_job(api)
    url = r.headers["location"]
    assert api.post(url + "/cancel").json()["state"] == "cancelled"
    assert api.post(url + "/cancel").status_code == 202
    with api.app_.state.service.store.write() as db:
        db.execute("UPDATE job SET state = 'failed'")
    error(api.post(url + "/cancel"), 409, "job_finished")
    error(api.post("/api/v1/jobs/job_" + "0" * 24 + "/cancel"), 404, "not_found")


def test_pagination(api):
    r = api.get("/api/v1/candidates").json()
    assert len(r["items"]) == 25 and r["total"] == 867
    error(api.get("/api/v1/candidates?limit=101"), 422, "invalid_value")
    seen, cursor = [], None
    while True:
        p = api.get("/api/v1/candidates", params={"limit": 100, "eligible": False} | ({"cursor": cursor} if cursor else {})).json()
        seen += [x["id"] for x in p["items"]]
        if not (cursor := p["next_cursor"]):
            break
    assert len(seen) == len(set(seen)) == 108
    other = api.get("/api/v1/candidates").json()["next_cursor"]
    for bad in ("garbage", "!!", "WzEsMl0", other):
        error(api.get("/api/v1/candidates", params={"cursor": bad, "eligible": False}), 400, "invalid_cursor")


def test_changes_are_rate_limited(api, monkeypatch):
    monkeypatch.setattr(api.app_.state.service, "mutations", Bucket(0.001, 2))
    codes = [api.post("/api/v1/campaigns", json=CAMPAIGN).status_code for _ in range(3)]
    assert codes == [201, 201, 429]
    assert api.get("/api/v1/campaigns").status_code == 200


def test_a_failure_is_sanitized_and_counted(api, monkeypatch):
    def boom(*_a, **_k):
        raise RuntimeError("secret /home/path")
    monkeypatch.setattr(api.app_.state.service.store, "page", boom)
    r = api.get("/api/v1/datasets")
    error(r, 500, "internal")
    assert "secret" not in r.text and r.headers["x-content-type-options"] == "nosniff"
    assert 'bookforge_http_requests_total{class="5xx"}' in api.get("/metrics").text


def test_readiness_reports_a_dead_runner(api, monkeypatch):
    monkeypatch.setattr(api.app_.state.service.runner, "alive", lambda: False)
    r = api.get("/health/ready")
    assert r.status_code == 503 and r.json()["checks"]["runner"] is False
    assert api.get("/health/live").status_code == 200


def test_nothing_is_exported_even_when_the_environment_asks(monkeypatch, tmp_path):
    monkeypatch.setenv("FASTAPI_OTEL_AUTO_CONFIGURE", "true")
    app = application.create_app(tmp_path / "d", Session(), PORT)
    try:
        t = app._telemetry
        assert not (t["auto_configure"] or t["tracing"] or t["metrics"] or t["logs"])
    finally:
        app.state.service.store.close()


def test_the_log_carries_ids_but_no_secrets(api, caplog):
    with caplog.at_level(logging.INFO, "bookforge"):
        _, r = post_job(api, key="key-log-0001")
    records = [x for x in caplog.records if x.getMessage() == "job admitted"]
    assert records[0].trace_id == r.json()["trace_id"] and records[0].request_id == r.headers["x-request-id"]
    assert api.token not in str([x.__dict__ for x in caplog.records])


def test_a_monitor_reads_metrics_and_nothing_else(tmp_path):
    session = Session()
    session.publish(tmp_path / "session", tmp_path / "scrape")
    scrape = (tmp_path / "scrape").read_text()
    assert (tmp_path / "scrape").stat().st_mode & 0o777 == 0o600
    app = application.create_app(tmp_path / "d", session, 80, ("service",))
    with TestClient(app, base_url="http://service:80", headers={"Host": "service:80", "Authorization": f"Bearer {scrape}"}) as monitor:
        assert monitor.get("/metrics").status_code == 200
        assert monitor.get("/api/v1/runs").status_code == 401
        assert monitor.post("/api/v1/session").status_code == 401
        assert monitor.post("/api/v1/session", headers={"Origin": "http://service:80"}).status_code == 403  # no page lives under this name
        assert monitor.get("/metrics", headers={"Host": "other:80"}).status_code == 400
    assert not (tmp_path / "scrape").exists()


def test_a_container_refuses_to_time_native_code(api, monkeypatch):
    monkeypatch.setattr("service.app.CONTAINER", True)
    assert "layout_binaries" not in api.get("/health/ready").json()["checks"]
    assert api.get("/api/v1/capabilities").json()["job_modes"] == {"screen": False, "recovery": True}
    screen = SCREEN
    r = api.post("/api/v1/campaigns", json=screen)
    assert r.status_code == 201, r.text
    body = {"mode": "screen", "dataset_id": "ds-balanced-s101", "candidate_ids": ["B2"], "seed": 1}
    error(api.post(f"/api/v1/campaigns/{r.json()['id']}/jobs", json=body, headers={"Idempotency-Key": "key-container"}), 422, "native_only")
