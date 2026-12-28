-- Reference data and campaigns. Times are UTC text in the form 2026-01-31T09:30:00.000Z.
CREATE TABLE dataset (
    id TEXT PRIMARY KEY,
    digest TEXT NOT NULL CHECK (length(digest) = 64),
    normalization INTEGER NOT NULL,
    kind TEXT NOT NULL CHECK (kind IN ('events', 'recovery')),
    profile_json TEXT NOT NULL CHECK (json_valid(profile_json)),
    origin TEXT NOT NULL,
    licence TEXT NOT NULL,
    redistribution INTEGER NOT NULL CHECK (redistribution IN (0, 1)),
    split TEXT NOT NULL CHECK (split IN ('train', 'validation', 'holdout', 'lab')),
    split_group TEXT NOT NULL,
    row_count INTEGER NOT NULL CHECK (row_count >= 0),
    schema_version INTEGER NOT NULL,
    UNIQUE (digest, normalization)
) STRICT;

CREATE TABLE hardware (
    id TEXT PRIMARY KEY,
    cpu_family TEXT NOT NULL,
    cache_json TEXT NOT NULL CHECK (json_valid(cache_json)),
    logical_cpus INTEGER NOT NULL,
    os TEXT NOT NULL,
    counters_available INTEGER NOT NULL CHECK (counters_available IN (0, 1)),
    timer TEXT NOT NULL,
    power_notes TEXT NOT NULL
) STRICT;

CREATE TABLE candidate (
    id TEXT PRIMARY KEY,
    policy_json TEXT NOT NULL CHECK (json_valid(policy_json)),
    semantic_profile TEXT NOT NULL CHECK (semantic_profile IN ('level3', 'aggregate')),
    schema_version INTEGER NOT NULL,
    config_digest TEXT NOT NULL,
    code_key TEXT,
    eligible INTEGER NOT NULL CHECK (eligible IN (0, 1)),
    rejection_code TEXT,
    UNIQUE (schema_version, config_digest),
    CHECK ((eligible = 1) = (rejection_code IS NULL)),
    CHECK ((eligible = 1) = (code_key IS NOT NULL))
) STRICT;

CREATE TABLE campaign (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    protocol_digest TEXT NOT NULL,
    source_revision TEXT NOT NULL,
    hardware_id TEXT NOT NULL REFERENCES hardware (id),
    objective TEXT NOT NULL CHECK (objective IN ('throughput', 'p99', 'recovery')),
    seed INTEGER NOT NULL CHECK (seed >= 0),
    memory_limit INTEGER NOT NULL CHECK (memory_limit > 0),
    state TEXT NOT NULL CHECK (state IN ('draft', 'active', 'frozen')),
    created_at TEXT NOT NULL
) STRICT;

CREATE TABLE assignment (
    campaign_id TEXT NOT NULL REFERENCES campaign (id),
    dataset_id TEXT NOT NULL REFERENCES dataset (id),
    candidate_id TEXT NOT NULL REFERENCES candidate (id),
    split TEXT NOT NULL,
    stage TEXT NOT NULL,
    verdict TEXT,
    reason TEXT,
    PRIMARY KEY (campaign_id, dataset_id, candidate_id, split, stage)
) STRICT, WITHOUT ROWID;

-- One group of related data must not reach two splits of a campaign, whatever writes the row.
CREATE TRIGGER assignment_split_leak BEFORE INSERT ON assignment
WHEN EXISTS (
    SELECT 1 FROM assignment a JOIN dataset d ON d.id = a.dataset_id
    WHERE a.campaign_id = NEW.campaign_id AND a.split <> NEW.split
      AND d.split_group = (SELECT split_group FROM dataset WHERE id = NEW.dataset_id))
BEGIN SELECT RAISE(ABORT, 'split leakage'); END;
CREATE TRIGGER assignment_split_matches BEFORE INSERT ON assignment
WHEN NEW.split <> (SELECT split FROM dataset WHERE id = NEW.dataset_id)
BEGIN SELECT RAISE(ABORT, 'split differs from the dataset'); END;

CREATE TABLE decision (
    campaign_id TEXT NOT NULL REFERENCES campaign (id),
    objective TEXT NOT NULL,
    regime TEXT NOT NULL,
    candidate_id TEXT NOT NULL REFERENCES candidate (id),
    training_rank INTEGER NOT NULL,
    selection_reason TEXT NOT NULL,
    constraints_json TEXT NOT NULL CHECK (json_valid(constraints_json)),
    frozen_at TEXT NOT NULL,
    test_evidence TEXT,
    PRIMARY KEY (campaign_id, objective, regime)
) STRICT, WITHOUT ROWID;
CREATE TRIGGER decision_is_final BEFORE UPDATE ON decision BEGIN SELECT RAISE(ABORT, 'a frozen decision cannot change'); END;
CREATE TRIGGER decision_is_kept BEFORE DELETE ON decision BEGIN SELECT RAISE(ABORT, 'a frozen decision cannot change'); END;
