-- Jobs, and the results that verified manifests project into the catalog.
CREATE TABLE job (
    id TEXT PRIMARY KEY,
    actor TEXT NOT NULL,
    idempotency_key TEXT NOT NULL,
    request_digest TEXT NOT NULL,
    request_json TEXT NOT NULL CHECK (json_valid(request_json)),
    campaign_id TEXT NOT NULL REFERENCES campaign (id),
    trace_id TEXT NOT NULL,
    state TEXT NOT NULL CHECK (state IN ('queued', 'running', 'succeeded', 'failed', 'cancelled')),
    attempt INTEGER NOT NULL DEFAULT 0,
    done INTEGER NOT NULL DEFAULT 0,
    total INTEGER NOT NULL,
    cancel_requested INTEGER NOT NULL DEFAULT 0 CHECK (cancel_requested IN (0, 1)),
    created_at TEXT NOT NULL,
    started_at TEXT,
    finished_at TEXT,
    heartbeat_at TEXT,
    exit_code INTEGER,
    error_code TEXT,
    manifest_digest TEXT,
    UNIQUE (actor, idempotency_key),
    CHECK ((state IN ('succeeded', 'failed', 'cancelled')) = (finished_at IS NOT NULL)),
    CHECK ((state = 'succeeded') = (manifest_digest IS NOT NULL))
) STRICT;
CREATE INDEX job_by_state ON job (state, id);
CREATE INDEX job_by_campaign ON job (campaign_id, state, id);

-- A bounded history per job. Its first ordinal shows a reader whether anything was missed.
CREATE TABLE job_event (
    job_id TEXT NOT NULL REFERENCES job (id) ON DELETE CASCADE,
    ordinal INTEGER NOT NULL,
    at TEXT NOT NULL,
    kind TEXT NOT NULL,
    payload_json TEXT NOT NULL CHECK (json_valid(payload_json)),
    PRIMARY KEY (job_id, ordinal)
) STRICT, WITHOUT ROWID;

CREATE TABLE run (
    id TEXT PRIMARY KEY,
    job_id TEXT NOT NULL REFERENCES job (id),
    campaign_id TEXT NOT NULL REFERENCES campaign (id),
    candidate_id TEXT NOT NULL REFERENCES candidate (id),
    dataset_id TEXT NOT NULL REFERENCES dataset (id),
    hardware_id TEXT NOT NULL REFERENCES hardware (id),
    mode TEXT NOT NULL CHECK (mode IN ('screen', 'recovery')),
    seed INTEGER NOT NULL,
    repetition INTEGER NOT NULL,
    started_at TEXT NOT NULL,
    finished_at TEXT NOT NULL,
    instrumentation TEXT NOT NULL,
    status TEXT NOT NULL CHECK (status IN ('complete')),
    parameters_json TEXT NOT NULL CHECK (json_valid(parameters_json)),
    manifest_digest TEXT NOT NULL,
    UNIQUE (job_id, candidate_id, dataset_id, repetition)
) STRICT;
CREATE INDEX run_by_job ON run (job_id, status, id);
CREATE INDEX run_by_campaign ON run (campaign_id, status, id);

CREATE TABLE metric (
    run_id TEXT NOT NULL REFERENCES run (id),
    stage TEXT NOT NULL,
    name TEXT NOT NULL,
    unit TEXT NOT NULL,
    value REAL,
    sample_count INTEGER,
    quantile_method TEXT,
    uncertainty TEXT,
    source_class TEXT NOT NULL CHECK (source_class IN ('measured', 'simulated', 'counted')),
    missing_reason TEXT,
    PRIMARY KEY (run_id, stage, name),
    CHECK ((value IS NULL) = (missing_reason IS NOT NULL))
) STRICT, WITHOUT ROWID;
CREATE INDEX metric_by_name ON metric (name, run_id);

CREATE TABLE artifact (
    id TEXT PRIMARY KEY,
    run_id TEXT NOT NULL REFERENCES run (id),
    relative_key TEXT NOT NULL UNIQUE,
    type TEXT NOT NULL,
    media_type TEXT NOT NULL,
    bytes INTEGER NOT NULL CHECK (bytes >= 0),
    digest TEXT NOT NULL CHECK (length(digest) = 64),
    schema TEXT NOT NULL,
    publishable INTEGER NOT NULL CHECK (publishable IN (0, 1))
) STRICT;
CREATE INDEX artifact_by_run ON artifact (run_id, id);

CREATE TABLE incident (
    id TEXT PRIMARY KEY,
    run_id TEXT NOT NULL REFERENCES run (id),
    event_ordinal INTEGER NOT NULL,
    at_ns INTEGER NOT NULL,
    session TEXT NOT NULL,
    partition INTEGER NOT NULL,
    seq INTEGER NOT NULL,
    state_before TEXT NOT NULL,
    state_after TEXT NOT NULL,
    reason TEXT NOT NULL,
    fixture_ref TEXT NOT NULL
) STRICT;
CREATE INDEX incident_by_run ON incident (run_id, event_ordinal, id);
