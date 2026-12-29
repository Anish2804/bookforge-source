"""HTTP API v1 of the local service."""

from __future__ import annotations

import asyncio
import contextlib
import hashlib
import json
import logging
import os
import secrets
import shutil
import sqlite3
import statistics
import threading
import time
from collections import Counter
from collections.abc import AsyncIterator, Callable, Iterator
from pathlib import Path
from typing import Annotated, Any

import anyio.to_thread
import pyarrow.parquet as pq
from fastapi import Depends, FastAPI, Header, HTTPException, Query, Request, Response, WebSocket
from fastapi.exceptions import RequestValidationError
from fastapi.responses import JSONResponse, StreamingResponse
from starlette.exceptions import HTTPException as StarletteHTTPException
from starlette.types import ASGIApp, Message, Receive, Scope, Send

from bflib.bench import on_mains, paired_ratio
from bflib import site
from bflib.common import BUILD, CONTAINER, HOME_RESERVE, ROOT, ROOT_RESERVE, VERSION, source_identity

from . import catalog, schemas as s, views
from .live import LiveFeed
from .runner import QUEUE_LIMIT, STORAGE_LIMIT, TERMINAL, Runner, add_event
from .security import COOKIE, Bucket, Session
from .store import BadCursor, Store, canonical, digest, new_id, now

BODY_LIMIT = 64 << 10
MAX_REQUESTS, MAX_STREAMS, MAX_VIEWS = 64, 32, 8
STREAM_SECONDS, STREAM_HEARTBEAT = 600, 10
MAX_EVENTS = 100
# Handlers are short and hold the interpreter lock, so more threads only contend for it: 40 threads served half
# the requests of 2. One would be faster still, but a single slow request would then delay all others.
HANDLER_THREADS = 2
MUTATIONS_PER_SECOND, MUTATION_BURST = 1.0, 30
ACTOR = "local"
log = logging.getLogger("bookforge.api")
Limit = Annotated[int, Query(ge=1, le=100)]
Cursor = Annotated[str | None, Query(max_length=400)]

CODES = {400: "invalid_request", 401: "unauthenticated", 403: "forbidden", 404: "not_found", 405: "method_not_allowed", 409: "conflict", 413: "too_large", 422: "invalid_value",
         429: "rate_limited", 500: "internal", 503: "unavailable"}


class ApiError(Exception):
    def __init__(self, status: int, code: str, message: str, *, retryable: bool = False, fields: list[dict[str, str]] | None = None):
        super().__init__(message)
        self.status, self.code, self.message, self.retryable, self.fields = status, code, message, retryable, fields or []


def envelope(status: int, code: str, message: str, request_id: str, *, retryable: bool = False, fields: list[dict[str, str]] | None = None) -> JSONResponse:
    headers = {"Retry-After": "2"} if retryable else {}
    return JSONResponse({"error": {"code": code, "message": message, "request_id": request_id, "retryable": retryable, "fields": fields or []}}, status, headers)


class Service:
    """Everything one running instance owns."""

    def __init__(self, directory: Path, session: Session, port: int, names: tuple[str, ...]):
        self.store = Store(directory)
        with self.store.write() as db:
            self.hardware = catalog.sync(db)
        self.runner = Runner(self.store, self.hardware)
        self.session = session
        self.site = site.files()
        if self.site:
            self.site["/service.json"] = b'{"service": true}', "application/json"
        self.hosts = {f"127.0.0.1:{port}", f"localhost:{port}"}
        self.origins = {f"http://{h}" for h in self.hosts}
        self.hosts |= {f"{n}:{port}" for n in names}  # other containers may ask, but no page may be served under these names
        self.mutations = Bucket(MUTATIONS_PER_SECOND, MUTATION_BURST)
        self.counters: Counter[tuple[str, str]] = Counter()
        self._lock = threading.Lock()
        self.views = asyncio.Semaphore(MAX_VIEWS)
        self.streams = asyncio.Semaphore(MAX_STREAMS)
        self.closing = asyncio.Event()

    def count(self, name: str, label: str) -> None:
        with self._lock:
            self.counters[name, label] += 1

    def close(self) -> None:
        self.runner.stop()
        self.session.end()
        self.store.close()


class Gate:
    """Outermost layer: request ids, Host, body size, concurrency, security headers and the access log."""

    def __init__(self, app: ASGIApp, service: Service):
        self.app, self.service, self.active = app, service, 0

    async def __call__(self, scope: Scope, receive: Receive, send: Send) -> None:
        if scope["type"] != "http":
            return await self.app(scope, receive, send)
        request_id = scope.setdefault("state", {})["request_id"] = "req_" + secrets.token_hex(8)
        headers, started, status = {k: v for k, v in scope["headers"]}, time.monotonic(), 500
        begun = False
        length = headers.get(b"content-length", b"0")
        refused = None
        if headers.get(b"host", b"").decode("latin-1") not in self.service.hosts:
            refused = envelope(400, "invalid_host", "the Host header is not this service", request_id)
        elif not length.isdigit() or int(length) > BODY_LIMIT:
            refused = envelope(413, "too_large", f"request bodies are limited to {BODY_LIMIT} bytes", request_id)
        elif b"transfer-encoding" in headers:
            refused = envelope(400, "length_required", "send a Content-Length", request_id)
        elif self.active >= MAX_REQUESTS:
            refused = envelope(503, "at_capacity", "too many requests at once", request_id, retryable=True)

        async def tagged(m: Message) -> None:
            nonlocal status, begun
            begun = True
            if m["type"] == "http.response.start":
                status = m["status"]
                m["headers"] = [*m.get("headers", []), (b"x-request-id", request_id.encode()), (b"x-content-type-options", b"nosniff"), (b"referrer-policy", b"no-referrer"),
                                (b"content-security-policy", site.POLICY.encode() if scope["path"] in self.service.site else b"default-src 'none'; frame-ancestors 'none'"), (b"cross-origin-resource-policy", b"same-origin")]
                if not any(k.lower() == b"cache-control" for k, _ in m["headers"]):
                    m["headers"].append((b"cache-control", b"no-store"))
            await send(m)

        self.active += 1
        try:
            await (refused or self.app)(scope, receive, tagged)
        except Exception as e:  # handled here so a failure also carries its id and the security headers
            log.error("unhandled", exc_info=e, extra={"request_id": request_id})
            if begun:
                raise  # the server cuts the connection; a truncated body must not look complete
            await envelope(500, "internal", "the service failed; the log has the details", request_id)(scope, receive, tagged)
        finally:
            self.active -= 1
            self.service.count("requests", f"{status // 100}xx")
            log.info("request", extra={"request_id": request_id, "method": scope["method"], "route": getattr(scope.get("route"), "path", "unmatched"), "status": status,
                                       "ms": round((time.monotonic() - started) * 1000, 2)})


def _token(request: Request | WebSocket) -> tuple[str | None, bool]:
    scheme, _, bearer = request.headers.get("authorization", "").partition(" ")
    if scheme.lower() == "bearer" and bearer:
        return bearer, False
    return request.cookies.get(COOKIE), True


def create_app(directory: Path, session: Session, port: int, names: tuple[str, ...] = (), live_socket: Path | None = None) -> FastAPI:
    svc = Service(directory, session, port, names)
    feed = LiveFeed(live_socket, lambda outcome: svc.count("frames", outcome)) if live_socket else None
    revision = source_identity()["commit"]

    @contextlib.asynccontextmanager
    async def lifespan(_: FastAPI) -> AsyncIterator[None]:
        anyio.to_thread.current_default_thread_limiter().total_tokens = HANDLER_THREADS
        await asyncio.to_thread(svc.runner.start)
        if feed:
            feed.open()
        yield
        svc.closing.set()
        if feed:
            feed.close()
        await asyncio.to_thread(svc.close)

    errors = {code: {"model": s.ErrorEnvelope} for code in (400, 401, 403, 404, 409, 413, 422, 429, 500, 503)}
    app = FastAPI(title="BookForge local service", version=VERSION, lifespan=lifespan, docs_url=None, redoc_url=None, openapi_url="/api/v1/openapi.json", responses=errors,
                  telemetry={"tracing": False, "metrics": False, "logs": False, "auto_configure": False}, separate_input_output_schemas=False)
    app.add_middleware(Gate, service=svc)
    app.state.service = svc

    for path, (content, kind) in svc.site.items():
        # The page is public like any static site; everything it reads from the API needs the session.
        app.add_api_route(path, lambda content=content, kind=kind, path=path: Response(content, media_type=kind, headers={"Cache-Control": site.cache(path)}), include_in_schema=False)

    # ---- errors ----

    rid = lambda request: request.scope.get("state", {}).get("request_id", "unknown")

    @app.exception_handler(ApiError)
    async def api_error(request: Request, e: ApiError) -> JSONResponse:
        return envelope(e.status, e.code, e.message, rid(request), retryable=e.retryable, fields=e.fields)

    @app.exception_handler(StarletteHTTPException)
    async def http_error(request: Request, e: HTTPException) -> JSONResponse:
        return envelope(e.status_code, CODES.get(e.status_code, "error"), CODES.get(e.status_code, "error").replace("_", " "), rid(request))

    @app.exception_handler(RequestValidationError)
    async def invalid(request: Request, e: RequestValidationError) -> JSONResponse:
        found = e.errors()
        if any(x["type"] == "json_invalid" for x in found):
            return envelope(400, "invalid_json", "the body is not valid JSON", rid(request))
        fields = [{"field": ".".join(map(str, x["loc"][1:])) or str(x["loc"][0]), "problem": x["msg"][:200]} for x in found[:20]]
        return envelope(422, "invalid_value", "one or more values are not acceptable", rid(request), fields=fields)

    @app.exception_handler(BadCursor)
    async def bad_cursor(request: Request, e: BadCursor) -> JSONResponse:
        return envelope(400, "invalid_cursor", str(e), rid(request))

    @app.exception_handler(sqlite3.OperationalError)
    async def storage_error(request: Request, e: sqlite3.OperationalError) -> JSONResponse:
        log.error("storage failed", exc_info=e, extra={"request_id": rid(request)})
        return envelope(503, "storage_unavailable", "the catalog cannot be read or written; check the free disk space", rid(request), retryable=True)

    # ---- access ----

    def reader(request: Request) -> None:
        if not svc.session.valid(_token(request)[0]):
            raise ApiError(401, "unauthenticated", "a session is required")

    def writer(request: Request) -> None:
        token, from_cookie = _token(request)
        origin = request.headers.get("origin")
        if origin is not None and origin not in svc.origins:
            raise ApiError(403, "foreign_origin", "requests from other pages are refused")
        if not svc.session.valid(token):
            raise ApiError(401, "unauthenticated", "a session is required")
        if from_cookie and (origin is None or not svc.session.valid_csrf(request.headers.get("x-csrf-token"))):
            raise ApiError(403, "csrf", "a browser request needs its origin and the session's CSRF token")
        if request.headers.get("content-length", "0") != "0" and request.headers.get("content-type", "").split(";")[0].strip().lower() != "application/json":
            raise ApiError(400, "invalid_content_type", "send application/json")
        if not svc.mutations.take():
            raise ApiError(429, "rate_limited", "too many changes in a short time", retryable=True)

    def scraper(request: Request) -> None:
        token = _token(request)[0]
        if not svc.session.valid(token) and not svc.session.valid_scrape(token):
            raise ApiError(401, "unauthenticated", "a session is required")

    read, write = [Depends(reader)], [Depends(writer)]

    def need(row: Any, what: str) -> Any:
        if row is None:
            raise ApiError(404, "not_found", f"no such {what}")
        return row

    # ---- service ----

    def readiness() -> dict[str, bool]:
        def works(f: Callable[[], Any]) -> bool:
            try:
                return bool(f())
            except Exception:
                return False

        return {"database": works(lambda: svc.store.one("SELECT 1 FROM hardware LIMIT 1")), "runner": svc.runner.alive(),
                "native_tools": all(os.access(BUILD / "release" / x, os.X_OK) for x in ("bf_recoverylab", "bf_timetravel")),
                **({} if CONTAINER else {"layout_binaries": (BUILD / "forge/manifests.json").is_file()}), "disk": works(_disk_ok)}

    def _disk_ok() -> bool:
        return shutil.disk_usage("/").free > ROOT_RESERVE and shutil.disk_usage(ROOT).free > HOME_RESERVE

    @app.get("/health/live", tags=["service"])
    def live() -> s.Health:
        """The process answers."""
        return s.Health(status="ok")

    @app.get("/health/ready", tags=["service"], responses={503: {"model": s.Health}})
    def ready(response: Response) -> s.Health:
        """Whether a job would be accepted now, with the reason if not."""
        checks = readiness()
        response.status_code = 200 if all(checks.values()) else 503
        return s.Health(status="ok" if all(checks.values()) else "unavailable", checks=checks)

    @app.get("/api/v1/capabilities", tags=["service"])
    def capabilities(request: Request) -> s.Capabilities:
        """What this installation can run and its limits."""
        checks = readiness()
        return s.Capabilities(api="v1", mode="local", version=VERSION, authenticated=svc.session.valid(_token(request)[0]), objectives=["throughput", "p99", "recovery"],
                              job_modes={"screen": checks.get("layout_binaries", False) and on_mains(), "recovery": checks["native_tools"]}, scenarios=list(s.SCENARIOS),
                              limits={"page_default": 25, "page_max": 100, "events_max": MAX_EVENTS, "body_bytes": BODY_LIMIT, "queued_jobs": QUEUE_LIMIT, "views": MAX_VIEWS, "streams": MAX_STREAMS},
                              measurement={"mains_power": on_mains(), "hardware_counters": False, "datasets": "synthetic", "holdout": "browsable, never runnable"})

    @app.post("/api/v1/session", tags=["service"])
    def login(request: Request, response: Response) -> s.SessionInfo:
        """Exchanges the token from the private session file for a browser cookie."""
        origin = request.headers.get("origin")
        if origin is not None and origin not in svc.origins:
            raise ApiError(403, "foreign_origin", "requests from other pages are refused")
        if not svc.mutations.take():
            raise ApiError(429, "rate_limited", "too many attempts", retryable=True)
        token, from_cookie = _token(request)
        if not svc.session.valid(token):
            raise ApiError(401, "unauthenticated", "the token is wrong or has expired")
        if not from_cookie:
            # No Secure attribute: the service speaks plain HTTP on loopback only.
            response.set_cookie(COOKIE, token, httponly=True, samesite="strict", path="/", max_age=int(svc.session.expires - time.time()))
        return s.SessionInfo(csrf_token=svc.session.csrf, expires_unix=int(svc.session.expires))

    @app.get("/metrics", tags=["service"], dependencies=[Depends(scraper)], response_class=Response)
    def metrics() -> Response:
        """Counters and gauges in Prometheus text format."""
        out = []

        def emit(name: str, kind: str, text: str, values: list[tuple[str, float]]) -> None:
            out.append(f"# HELP bookforge_{name} {text}\n# TYPE bookforge_{name} {kind}")
            out.extend(f"bookforge_{name}{labels} {value}" for labels, value in values)

        states = Counter({r["state"]: r["n"] for r in svc.store.all("SELECT state, count(*) n FROM job GROUP BY state")})
        emit("jobs", "gauge", "Jobs by state", [(f'{{state="{x}"}}', states[x]) for x in ("queued", "running", *TERMINAL)])
        emit("job_queue_capacity", "gauge", "Jobs that may wait", [("", QUEUE_LIMIT)])
        beat = svc.store.one("SELECT min(julianday('now') - julianday(heartbeat_at)) * 86400 age FROM job WHERE state = 'running'")["age"]
        emit("job_heartbeat_age_seconds", "gauge", "Age of the oldest running heartbeat", [("", round(max(beat or 0, 0), 3))])
        emit("disk_headroom_bytes", "gauge", "Free space above the reserve", [('{volume="system"}', shutil.disk_usage("/").free - ROOT_RESERVE), ('{volume="data"}', shutil.disk_usage(ROOT).free - HOME_RESERVE)])
        with svc._lock:
            counters = dict(svc.counters)
        emit("http_requests_total", "counter", "Responses by class", [(f'{{class="{k[1]}"}}', v) for k, v in sorted(counters.items()) if k[0] == "requests"])
        emit("view_frames_total", "counter", "View frames by outcome", [(f'{{outcome="{x}"}}', counters.get(("frames", x), 0)) for x in ("sent", "dropped", "refused")])
        totals = {r["name"]: r["v"] for r in svc.store.all("SELECT name, sum(value) v FROM metric WHERE source_class = 'simulated' GROUP BY name")}
        emit("catalogued_engine_events", "gauge", "Engine event counts summed over catalogued recovery runs",
             [(f'{{event="{x}"}}', totals.get(x, 0)) for x in ("applied", "conflicts", "retransmits_requested", "snapshots_requested", "snapshots_applied", "obsolete_replies", "unsafe_decisions")])
        return Response("\n".join(out) + "\n", media_type="text/plain; version=0.0.4")

    # ---- collections ----

    def dataset(r: Any) -> s.Dataset:
        d = dict(r)
        return s.Dataset(profile=json.loads(d.pop("profile_json")), **d)

    def candidate(r: Any) -> s.Candidate:
        d = dict(r)
        return s.Candidate(policy=json.loads(d.pop("policy_json")), **d)

    def run_(r: Any) -> dict:
        d = dict(r)
        return {"parameters": json.loads(d.pop("parameters_json")), **d}

    def page(table: str, where: dict, cursor: str | None, limit: int, build: Callable, *, newest_first: bool = True) -> dict:
        p = svc.store.page(table, where, cursor, limit, newest_first=newest_first)
        return p | {"items": [build(r) for r in p["items"]]}

    @app.get("/api/v1/datasets", tags=["catalog"], dependencies=read)
    def datasets(split: s.Split | None = None, limit: Limit = 25, cursor: Cursor = None) -> s.Page[s.Dataset]:
        """Registered datasets."""
        return page("dataset", {"split": split}, cursor, limit, dataset, newest_first=False)

    @app.get("/api/v1/candidates", tags=["catalog"], dependencies=read)
    def candidates(semantic_profile: s.Literal["level3", "aggregate"] | None = None, eligible: bool | None = None, limit: Limit = 25, cursor: Cursor = None) -> s.Page[s.Candidate]:
        """Layouts and baselines, with the reason a layout is not eligible."""
        return page("candidate", {"semantic_profile": semantic_profile, "eligible": None if eligible is None else int(eligible)}, cursor, limit, candidate, newest_first=False)

    @app.get("/api/v1/campaigns", tags=["catalog"], dependencies=read)
    def campaigns(state: s.Literal["draft", "active", "frozen"] | None = None, limit: Limit = 25, cursor: Cursor = None) -> s.Page[s.Campaign]:
        """Campaigns, newest first."""
        return page("campaign", {"state": state}, cursor, limit, lambda r: s.Campaign(**dict(r)))

    @app.get("/api/v1/campaigns/{campaign_id}", tags=["catalog"], dependencies=read)
    def campaign_detail(campaign_id: s.CampaignId) -> s.CampaignDetail:
        """One campaign."""
        c = need(svc.store.one("SELECT * FROM campaign WHERE id = ?", campaign_id), "campaign")
        assigned = svc.store.all("SELECT dataset_id, candidate_id, split, stage FROM assignment WHERE campaign_id = ?", campaign_id)
        decided = [dict(r) for r in svc.store.all("SELECT * FROM decision WHERE campaign_id = ?", campaign_id)]
        return s.CampaignDetail(**dict(c), assignments=[s.Assignment(**dict(a)) for a in assigned],
                                decisions=[s.Decision(constraints=json.loads(d.pop("constraints_json")), **{k: v for k, v in d.items() if k != "campaign_id"}) for d in decided])

    @app.get("/api/v1/runs", tags=["runs"], dependencies=read)
    def runs(campaign_id: s.CampaignId | None = None, job_id: s.JobId | None = None, candidate_id: s.CandidateId | None = None, mode: s.Literal["screen", "recovery"] | None = None,
             limit: Limit = 25, cursor: Cursor = None) -> s.Page[s.Run]:
        """Finished runs, newest first."""
        return page("run", {"campaign_id": campaign_id, "job_id": job_id, "candidate_id": candidate_id, "mode": mode}, cursor, limit, lambda r: s.Run(**run_(r)))

    @app.get("/api/v1/jobs", tags=["jobs"], dependencies=read)
    def jobs(campaign_id: s.CampaignId | None = None, state: s.JobState | None = None, limit: Limit = 25, cursor: Cursor = None) -> s.Page[s.Job]:
        """Jobs, newest first."""
        return page("job", {"campaign_id": campaign_id, "state": state}, cursor, limit, job_view)

    # ---- campaigns and jobs ----

    def known(table: str, ids: list[str], field: str) -> dict[str, Any]:
        rows = {r["id"]: r for r in svc.store.all(f"SELECT * FROM {table} WHERE id IN ({', '.join('?' * len(ids))})", *ids)}
        if missing := [i for i in ids if i not in rows]:
            raise ApiError(422, "unknown_reference", f"unknown {table}", fields=[{"field": field, "problem": f"{i} does not exist"} for i in missing])
        return rows

    @app.post("/api/v1/campaigns", tags=["catalog"], dependencies=write, status_code=201)
    def create_campaign(body: s.CampaignRequest, response: Response) -> s.CampaignDetail:
        """Creates a campaign as a draft."""
        data = known("dataset", body.dataset_ids, "dataset_ids")
        layouts = known("candidate", body.candidate_ids, "candidate_ids")
        if held := [i for i, d in data.items() if d["split"] == "holdout"]:
            raise ApiError(422, "holdout_reserved", "holdout data was used once to judge the frozen selection and cannot be measured again",
                           fields=[{"field": "dataset_ids", "problem": f"{i} is holdout data"} for i in held])
        if bad := [i for i, c in layouts.items() if not c["eligible"]]:
            raise ApiError(422, "ineligible_candidate", "a candidate cannot be built", fields=[{"field": "candidate_ids", "problem": f"{i}: {layouts[i]['rejection_code']}"} for i in bad])
        if len({c["semantic_profile"] for c in layouts.values()}) > 1:
            raise ApiError(422, "mixed_profiles", "aggregate-only books answer fewer questions and cannot compete with order-level books")
        wanted = "recovery" if body.objective == "recovery" else "events"
        if any(d["kind"] != wanted for d in data.values()):
            raise ApiError(422, "wrong_dataset_kind", f"the objective needs {wanted} datasets")
        if wanted == "recovery" and body.candidate_ids != [catalog.ENGINE_LAYOUT]:
            raise ApiError(422, "wrong_candidate", f"recovery runs use the engine's own layout, {catalog.ENGINE_LAYOUT}")
        groups: dict[str, set[str]] = {}
        for d in data.values():
            groups.setdefault(d["split_group"], set()).add(d["split"])
        if any(len(x) > 1 for x in groups.values()):
            raise ApiError(422, "split_leakage", "one group of data appears in two splits")
        id_ = new_id("cmp")
        with svc.store.write() as db:
            db.execute("INSERT INTO campaign VALUES (?, ?, ?, ?, ?, ?, ?, ?, 'draft', ?)",
                       (id_, body.name, digest(body.model_dump()), revision, svc.hardware["id"], body.objective, body.seed, body.memory_limit, now()))
            db.executemany("INSERT INTO assignment VALUES (?, ?, ?, ?, ?, NULL, NULL)",
                           [(id_, d["id"], c, d["split"], "recovery" if wanted == "recovery" else "screen") for d in data.values() for c in body.candidate_ids])
        response.headers["Location"] = f"/api/v1/campaigns/{id_}"
        return campaign_detail(id_)

    @app.post("/api/v1/campaigns/{campaign_id}/jobs", tags=["jobs"], dependencies=write, status_code=202)
    def create_job(campaign_id: s.CampaignId, body: s.JobRequest, request: Request, response: Response,
                   idempotency_key: Annotated[str, Header(min_length=8, max_length=80, pattern=r"^[A-Za-z0-9._-]+$")]) -> s.Job:
        """Queues one job. The same Idempotency-Key returns the same job."""
        q = body.model_dump(exclude={"campaign"})
        if body.campaign not in (None, campaign_id):
            raise ApiError(422, "campaign_mismatch", "the body names another campaign than the path")
        wanted = digest([campaign_id, q])
        def earlier(row: Any) -> s.Job:
            if row["request_digest"] != wanted:
                raise ApiError(409, "idempotency_conflict", "this key was used for a different request")
            response.headers["Location"] = f"/api/v1/jobs/{row['id']}"
            response.headers["Idempotent-Replay"] = "true"
            return job_view(row)
        lookup = "SELECT * FROM job WHERE actor = ? AND idempotency_key = ?"
        if row := svc.store.one(lookup, ACTOR, idempotency_key):
            return earlier(row)
        c = need(svc.store.one("SELECT * FROM campaign WHERE id = ?", campaign_id), "campaign")
        if c["state"] == "frozen":
            raise ApiError(409, "campaign_frozen", "a frozen campaign accepts no more work")
        if (body.mode == "recovery") != (c["objective"] == "recovery"):
            raise ApiError(422, "wrong_mode", f"a {c['objective']} campaign does not run {body.mode} jobs")
        if body.mode == "screen" and CONTAINER:
            raise ApiError(422, "native_only", "a container is not a place to time native code; run the service outside one")
        assigned = {(a["dataset_id"], a["candidate_id"]) for a in svc.store.all("SELECT dataset_id, candidate_id FROM assignment WHERE campaign_id = ?", campaign_id)}
        names = body.candidate_ids if body.mode == "screen" else [catalog.ENGINE_LAYOUT]
        if missing := [n for n in names if (body.dataset_id, n) not in assigned]:
            raise ApiError(422, "outside_campaign", "the campaign does not include this combination", fields=[{"field": "candidate_ids", "problem": f"{n} on {body.dataset_id}"} for n in missing])
        if not _disk_ok() or _stored_bytes() > STORAGE_LIMIT:
            raise ApiError(503, "storage_full", "the storage limit is reached", retryable=False)
        id_, trace = new_id("job"), secrets.token_hex(16)
        total = body.repetitions * len(names) if body.mode == "screen" else 3
        with svc.store.write() as db:
            if row := db.execute(lookup, (ACTOR, idempotency_key)).fetchone():  # a twin request got here first
                return earlier(row)
            if db.execute("SELECT count(*) FROM job WHERE state = 'queued'").fetchone()[0] >= QUEUE_LIMIT:
                raise ApiError(503, "queue_full", f"{QUEUE_LIMIT} jobs are already waiting", retryable=True)
            db.execute("INSERT INTO job (id, actor, idempotency_key, request_digest, request_json, campaign_id, trace_id, state, total, created_at) VALUES (?, ?, ?, ?, ?, ?, ?, 'queued', ?, ?)",
                       (id_, ACTOR, idempotency_key, wanted, canonical(q), campaign_id, trace, total, now()))
            add_event(db, id_, "state", {"state": "queued"})
            db.execute("UPDATE campaign SET state = 'active' WHERE id = ? AND state = 'draft'", (campaign_id,))
        log.info("job admitted", extra={"request_id": rid(request), "job_id": id_, "trace_id": trace})
        svc.runner.wake()
        response.headers["Location"] = f"/api/v1/jobs/{id_}"
        return job_view(svc.store.one("SELECT * FROM job WHERE id = ?", id_))

    def _stored_bytes() -> int:
        return sum(p.stat().st_size for p in svc.runner.jobs_dir.rglob("*") if p.is_file())

    def job_view(r: Any) -> s.Job:
        d = dict(r)
        estimate = None
        if d["state"] == "running" and 0 < d["done"] < d["total"]:
            elapsed = svc.store.one("SELECT (julianday('now') - julianday(?)) * 86400 s", d["started_at"])["s"]
            estimate = round(max(0.0, elapsed / d["done"] * (d["total"] - d["done"])), 1)
        ids = [x["id"] for x in svc.store.all("SELECT id FROM run WHERE job_id = ? ORDER BY id", d["id"])] if d["state"] == "succeeded" else []
        hidden = ("actor", "idempotency_key", "request_digest", "request_json")
        return s.Job(estimate_s=estimate, request=json.loads(d["request_json"]), run_ids=ids, **{k: v for k, v in d.items() if k not in hidden})

    @app.get("/api/v1/jobs/{job_id}", tags=["jobs"], dependencies=read)
    def job_detail(job_id: s.JobId) -> s.Job:
        """One job with its progress."""
        return job_view(need(svc.store.one("SELECT * FROM job WHERE id = ?", job_id), "job"))

    @app.post("/api/v1/jobs/{job_id}/cancel", tags=["jobs"], dependencies=write, status_code=202)
    def cancel(job_id: s.JobId) -> s.Job:
        """Repeating a cancellation is harmless. A job that already ended otherwise is a conflict."""
        with svc.store.write() as db:
            j = need(db.execute("SELECT * FROM job WHERE id = ?", (job_id,)).fetchone(), "job")
            if j["state"] in ("succeeded", "failed"):
                raise ApiError(409, "job_finished", f"the job already {j['state']}")
            if j["state"] == "queued":
                Runner._end(db, job_id, "cancelled")
            elif j["state"] == "running" and not j["cancel_requested"]:
                db.execute("UPDATE job SET cancel_requested = 1 WHERE id = ?", (job_id,))
                add_event(db, job_id, "cancel", {})
        svc.runner.cancel(job_id)
        return job_detail(job_id)

    @app.get("/api/v1/jobs/{job_id}/stream", tags=["jobs"], dependencies=read, response_class=StreamingResponse,
             responses={200: {"content": {"text/event-stream": {}}, "description": "Events with resumable ids. `snapshot` replaces history the reader missed."}})
    async def job_stream(job_id: s.JobId, request: Request, last_event_id: Annotated[int | None, Header(ge=0)] = None) -> StreamingResponse:
        """Progress as server-sent events; Last-Event-ID continues."""
        await asyncio.to_thread(job_detail, job_id)
        if svc.streams.locked():
            raise ApiError(503, "at_capacity", "too many open streams", retryable=True)

        def fetch(after: int) -> tuple[list[Any], int, s.Job]:
            j = job_detail(job_id)  # read before the events, so a terminal state is never reported early
            first = svc.store.one("SELECT coalesce(min(ordinal), 1) n FROM job_event WHERE job_id = ?", job_id)["n"]
            return svc.store.all("SELECT * FROM job_event WHERE job_id = ? AND ordinal > ? ORDER BY ordinal LIMIT 100", job_id, after), first, j

        async def events() -> AsyncIterator[str]:
            after, beat, deadline = last_event_id or 0, time.monotonic(), time.monotonic() + STREAM_SECONDS
            newest = (await asyncio.to_thread(svc.store.one, "SELECT coalesce(max(ordinal), 0) n FROM job_event WHERE job_id = ?", job_id))["n"]
            unknown = after > newest  # an id this job never issued
            while time.monotonic() < deadline and not svc.closing.is_set() and not await request.is_disconnected():
                rows, first, j = await asyncio.to_thread(fetch, after)
                if unknown or after + 1 < first:
                    after = newest = (await asyncio.to_thread(svc.store.one, "SELECT max(ordinal) n FROM job_event WHERE job_id = ?", job_id))["n"]
                    unknown = False
                    fresh = await asyncio.to_thread(job_detail, job_id)
                    yield f"id: {after}\nevent: snapshot\ndata: {fresh.model_dump_json()}\n\n"
                    if fresh.state in TERMINAL:
                        return
                    continue
                for r in rows:
                    after = r["ordinal"]
                    yield f"id: {after}\nevent: {r['kind']}\ndata: {canonical(json.loads(r['payload_json']) | {'at': r['at']})}\n\n"
                if not rows and j.state in TERMINAL:
                    return
                if time.monotonic() - beat > STREAM_HEARTBEAT:
                    beat = time.monotonic()
                    yield ": heartbeat\n\n"
                if not rows:
                    with contextlib.suppress(asyncio.TimeoutError):
                        await asyncio.wait_for(svc.closing.wait(), 0.25)

        async def released() -> AsyncIterator[str]:
            async with svc.streams:  # taken here, so a client that leaves before the body starts holds nothing
                async for x in events():
                    yield x

        return StreamingResponse(released(), media_type="text/event-stream", headers={"X-Accel-Buffering": "no"})

    # ---- runs ----

    def run_row(run_id: str) -> Any:
        return need(svc.store.one("SELECT * FROM run WHERE id = ?", run_id), "run")

    @app.get("/api/v1/runs/{run_id}", tags=["runs"], dependencies=read)
    def run_detail(run_id: s.RunId) -> s.RunDetail:
        """One run with its manifest digests."""
        r = run_row(run_id)
        h = dict(svc.store.one("SELECT * FROM hardware WHERE id = ?", r["hardware_id"]))
        found = [{k: v for k, v in dict(a).items() if k != "relative_key"} for a in svc.store.all("SELECT * FROM artifact WHERE run_id = ? ORDER BY id", run_id)]
        return s.RunDetail(**run_(r), hardware=s.Hardware(cache=json.loads(h.pop("cache_json")), **h), artifacts=[s.Artifact(**a) for a in found])

    @app.get("/api/v1/runs/{run_id}/metrics", tags=["runs"], dependencies=read)
    def run_metrics(run_id: s.RunId) -> s.Metrics:
        """Measured values of a run."""
        run_row(run_id)
        rows = svc.store.all("SELECT * FROM metric WHERE run_id = ? ORDER BY stage, name", run_id)
        return s.Metrics(run_id=run_id, items=[s.Metric(**{k: v for k, v in dict(r).items() if k != "run_id"}) for r in rows])

    @app.get("/api/v1/runs/{run_id}/incidents", tags=["runs"], dependencies=read)
    def run_incidents(run_id: s.RunId, limit: Limit = 25, cursor: Cursor = None) -> s.Page[s.Incident]:
        """Faults found in a run and how each ended."""
        run_row(run_id)
        return page("incident", {"run_id": run_id}, cursor, limit, lambda r: s.Incident(**dict(r)), newest_first=False)

    def artifact_path(row: Any) -> Path:
        try:
            return catalog.contained(svc.store.directory, row["relative_key"])
        except (OSError, catalog.StoreError):
            raise ApiError(503, "artifact_unavailable", "the artifact is missing from storage") from None

    @app.get("/api/v1/runs/{run_id}/events", tags=["runs"], dependencies=read)
    def run_events(run_id: s.RunId, after: Annotated[int, Query(ge=-1, lt=2**53)] = -1, limit: Limit = 25) -> s.Events:
        """What the engine saw and did, in order. Generator truth is not part of it."""
        run_row(run_id)
        a = need(svc.store.one("SELECT * FROM artifact WHERE run_id = ? AND type = 'events'", run_id), "event history for this run")
        with pq.ParquetFile(artifact_path(a)) as f:
            total, size, first = f.metadata.num_rows, f.metadata.row_group(0).num_rows, after + 1
            if first >= total:
                return s.Events(run_id=run_id, items=[], total=total, next_after=None)
            groups = range(first // size, min(f.num_row_groups, (first + limit - 1) // size + 1))
            rows = f.read_row_groups(list(groups)).slice(first - groups[0] * size, limit).to_pylist()
        items = [s.Event(payload=json.loads(r.pop("payload")), **r) for r in rows]
        return s.Events(run_id=run_id, items=items, total=total, next_after=items[-1].ordinal if items[-1].ordinal + 1 < total else None)

    @app.get("/api/v1/artifacts/{artifact_id}", tags=["runs"], dependencies=read, response_class=StreamingResponse)
    def artifact(artifact_id: s.ArtifactId, if_none_match: Annotated[str | None, Header()] = None) -> Response:
        """An immutable file. Its digest is checked against the catalog before the first byte is sent."""
        row = need(svc.store.one("SELECT * FROM artifact WHERE id = ?", artifact_id), "artifact")
        tag = f'"{row["digest"]}"'
        headers = {"ETag": tag, "Cache-Control": "private, max-age=31536000, immutable", "Content-Disposition": "attachment", "Digest-Sha256": row["digest"]}
        if if_none_match == tag:
            return Response(status_code=304, headers=headers)
        f = open(artifact_path(row), "rb")  # noqa: SIM115
        if os.fstat(f.fileno()).st_size != row["bytes"] or hashlib.file_digest(f, "sha256").hexdigest() != row["digest"]:
            f.close()
            log.error("artifact does not match its digest", extra={"run_id": row["run_id"], "reason": "invalid_artifact"})
            raise ApiError(503, "artifact_damaged", "the stored file no longer matches its digest")
        f.seek(0)

        def chunks() -> Iterator[bytes]:
            with f:
                while block := f.read(1 << 18):
                    yield block

        return StreamingResponse(chunks(), media_type=row["media_type"], headers=headers | {"Content-Length": str(row["bytes"])})

    @app.get("/api/v1/compare", tags=["runs"], dependencies=read)
    def compare(left: s.RunId, right: s.RunId) -> s.Comparison:
        """Repetitions of one job are paired and get an interval. Anything else is exploratory."""
        a, b = run_row(left), run_row(right)
        same = {k: a[k] == b[k] for k in ("mode", "dataset_id", "hardware_id", "instrumentation")}
        if a["mode"] != "screen" or not all(same.values()):
            raise ApiError(422, "incomparable", "only timed runs with equal data, machine and instrumentation can be compared",
                           fields=[{"field": k, "problem": "differs"} for k, ok in same.items() if not ok])
        profiles = {r["semantic_profile"] for r in svc.store.all("SELECT semantic_profile FROM candidate WHERE id IN (?, ?)", a["candidate_id"], b["candidate_id"])}
        if len(profiles) > 1:
            raise ApiError(422, "incomparable", "the books answer different questions", fields=[{"field": "semantic_profile", "problem": "differs"}])
        if a["candidate_id"] == b["candidate_id"] and a["job_id"] == b["job_id"]:
            raise ApiError(422, "incomparable", "both runs are repetitions of the same candidate")
        series = lambda r: svc.store.all("SELECT m.stage, m.name, m.unit, m.value, r.repetition FROM run r JOIN metric m ON m.run_id = r.id WHERE r.job_id = ? AND r.candidate_id = ? "
                                         "AND m.source_class = 'measured' AND m.value IS NOT NULL ORDER BY r.repetition", r["job_id"], r["candidate_id"])
        found: dict[tuple, tuple[list, list]] = {}
        for i, r in enumerate((a, b)):
            for x in series(r):
                found.setdefault((x["stage"], x["name"], x["unit"]), ([], []))[i].append(x["value"])
        paired, out = a["job_id"] == b["job_id"], []
        for (stage, name, unit), (x, y) in sorted(found.items()):
            if not x or not y or min(*x, *y) <= 0:
                continue
            r = paired_ratio(x, y) if paired and len(x) > 1 else None
            sides = [s.Side(run_id=i, candidate_id=c["candidate_id"], repetitions=len(v), median=statistics.median(v)) for i, c, v in ((left, a, x), (right, b, y))]
            out.append(s.ComparedMetric(stage=stage, name=name, unit=unit, left=sides[0], right=sides[1], ratio=r["ratio"] if r else round(sides[0].median / sides[1].median, 4),
                                        ci95=tuple(r["ci95"]) if r else None, pairs=r["n"] if r else None))
        text = "Interleaved repetitions of one job; ratio is left over right, a paired geometric mean with a 95% interval." if paired else \
            "Runs from different jobs. Conditions may have changed between them, so no interval is given."
        return s.Comparison(kind="paired" if paired else "exploratory", explanation=text, dataset_id=a["dataset_id"], metrics=out)

    def welcome(socket: WebSocket) -> bool:
        origin = socket.headers.get("origin")
        token, from_cookie = _token(socket)
        return socket.headers.get("host") in svc.hosts and svc.session.valid(token) and (origin in svc.origins if from_cookie or origin is not None else True)

    @app.websocket("/api/v1/live")
    async def live_view(socket: WebSocket) -> None:
        if not welcome(socket) or feed is None:
            return await socket.close(1008)  # before accept: the client sees 403
        if svc.views.locked():
            return await socket.close(1013)
        async with svc.views:
            await socket.accept()
            await feed.stream(socket, svc.closing)

    @app.websocket("/api/v1/runs/{run_id}/views")
    async def run_views(socket: WebSocket, run_id: s.RunId, refresh: Annotated[int, Query(ge=0, lt=2**53)] = 0) -> None:
        if not welcome(socket):
            return await socket.close(1008)
        if svc.views.locked():
            return await socket.close(1013)
        async with svc.views:
            row = await asyncio.to_thread(svc.store.one, "SELECT r.parameters_json, a.relative_key FROM run r JOIN artifact a ON a.run_id = r.id AND a.type = 'journal' WHERE r.id = ? LIMIT 1", run_id)
            if row is None:
                return await socket.close(1008)
            await socket.accept()
            p = json.loads(row["parameters_json"])
            await views.stream(socket, artifact_path(row).parent, p["inputs"], p["end_ns"], refresh, lambda outcome: svc.count("frames", outcome))

    return app
