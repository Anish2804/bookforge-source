"""Request and response shapes of API v1. Unknown request fields are refused.

64-bit identifiers that JavaScript cannot represent travel as decimal strings; nanosecond offsets of
a session and counts stay far below 2^53 and travel as numbers.
"""

from __future__ import annotations

from typing import Annotated, Any, Literal

from pydantic import BaseModel, ConfigDict, Field, StringConstraints, model_validator

from bflib.recovery import SCENARIOS

DatasetId = Annotated[str, StringConstraints(pattern=r"^ds-[a-z_]{1,32}-s[0-9]{1,6}$")]
CandidateId = Annotated[str, StringConstraints(pattern=r"^(L[0-9]{3}|B[012])$")]
CampaignId = Annotated[str, StringConstraints(pattern=r"^cmp_[a-z0-9_]{8,40}$")]
JobId = Annotated[str, StringConstraints(pattern=r"^job_[0-9a-f]{24}$")]
RunId = Annotated[str, StringConstraints(pattern=r"^run_[0-9a-f]{24}$")]
ArtifactId = Annotated[str, StringConstraints(pattern=r"^art_[0-9a-f]{24}$")]
Seed = Annotated[int, Field(ge=0, le=2**31 - 1, strict=True)]
Scenario = Literal[tuple(SCENARIOS)]  # type: ignore[valid-type]
Split = Literal["train", "validation", "holdout", "lab"]
JobState = Literal["queued", "running", "succeeded", "failed", "cancelled"]


class Request(BaseModel):
    model_config = ConfigDict(extra="forbid")


class Response(BaseModel):
    model_config = ConfigDict(extra="forbid")


def _distinct(values: list[str], what: str) -> None:
    if len(set(values)) != len(values):
        raise ValueError(f"{what} contains duplicates")


class CampaignRequest(Request):
    model_config = ConfigDict(extra="forbid", json_schema_extra={"examples": [
        {"name": "Baseline check", "objective": "throughput", "dataset_ids": ["ds-balanced-s101"], "candidate_ids": ["L167", "B2"], "seed": 73}]})
    name: Annotated[str, StringConstraints(strip_whitespace=True, min_length=1, max_length=80, pattern=r"^[^\x00-\x1f\x7f]+$")]
    objective: Literal["throughput", "p99", "recovery"]
    dataset_ids: Annotated[list[DatasetId], Field(min_length=1, max_length=20)]
    candidate_ids: Annotated[list[CandidateId], Field(min_length=1, max_length=16)]
    seed: Seed
    memory_limit: Annotated[int, Field(ge=1 << 20, le=1 << 30, strict=True)] = 1 << 30

    @model_validator(mode="after")
    def distinct(self) -> CampaignRequest:
        _distinct(self.dataset_ids, "dataset_ids")
        _distinct(self.candidate_ids, "candidate_ids")
        return self


class ScreenJob(Request):
    """Times candidates on one dataset. `trace` also records the latency distribution of single events."""

    model_config = ConfigDict(extra="forbid", json_schema_extra={"examples": [
        {"mode": "screen", "candidate_ids": ["L167", "B2"], "dataset_id": "ds-balanced-s101", "seed": 73, "repetitions": 10, "parallelism": 1, "trace": "sampled"}]})
    mode: Literal["screen"]
    campaign: CampaignId | None = None
    candidate_ids: Annotated[list[CandidateId], Field(min_length=1, max_length=16)]
    dataset_id: DatasetId
    seed: Seed
    repetitions: Annotated[int, Field(ge=1, le=20, strict=True)] = 10
    parallelism: Literal[1] = 1
    trace: Literal["off", "sampled"] = "sampled"

    @model_validator(mode="after")
    def distinct(self) -> ScreenJob:
        _distinct(self.candidate_ids, "candidate_ids")
        return self


class RecoveryJob(Request):
    """Runs the engine through one fault scenario in virtual time and records it for time travel."""

    model_config = ConfigDict(extra="forbid", json_schema_extra={"examples": [{"mode": "recovery", "dataset_id": "ds-recovery-s1", "scenario": "both-lines-lose"}]})
    mode: Literal["recovery"]
    campaign: CampaignId | None = None
    dataset_id: DatasetId
    scenario: Scenario


JobRequest = Annotated[ScreenJob | RecoveryJob, Field(discriminator="mode")]


class ErrorBody(Response):
    code: str
    message: str
    request_id: str
    retryable: bool
    fields: list[dict[str, str]] = []


class ErrorEnvelope(Response):
    error: ErrorBody


class Health(Response):
    status: Literal["ok", "unavailable"]
    checks: dict[str, bool] = {}


class SessionInfo(Response):
    csrf_token: str
    expires_unix: int


class Capabilities(Response):
    api: Literal["v1"]
    mode: Literal["local"]
    version: str
    authenticated: bool
    objectives: list[str]
    job_modes: dict[str, bool]
    scenarios: list[str]
    limits: dict[str, int]
    measurement: dict[str, Any]


class Dataset(Response):
    id: str
    digest: str
    normalization: int
    kind: Literal["events", "recovery"]
    profile: dict[str, Any]
    origin: str
    licence: str
    redistribution: bool
    split: Split
    split_group: str
    row_count: int
    schema_version: int


class Candidate(Response):
    id: str
    policy: dict[str, str]
    semantic_profile: Literal["level3", "aggregate"]
    schema_version: int
    config_digest: str
    code_key: str | None
    eligible: bool
    rejection_code: str | None


class Campaign(Response):
    id: str
    name: str
    protocol_digest: str
    source_revision: str
    hardware_id: str
    objective: str
    seed: int
    memory_limit: int
    state: Literal["draft", "active", "frozen"]
    created_at: str


class Assignment(Response):
    dataset_id: str
    candidate_id: str
    split: Split
    stage: str


class Decision(Response):
    objective: str
    regime: str
    candidate_id: str
    training_rank: int
    selection_reason: str
    constraints: dict[str, Any]
    frozen_at: str
    test_evidence: str | None


class CampaignDetail(Campaign):
    assignments: list[Assignment]
    decisions: list[Decision]


class Job(Response):
    id: str
    campaign_id: str
    trace_id: str
    state: JobState
    attempt: int
    done: int
    total: int
    estimate_s: float | None
    cancel_requested: bool
    created_at: str
    started_at: str | None
    finished_at: str | None
    heartbeat_at: str | None
    exit_code: int | None
    error_code: str | None
    manifest_digest: str | None
    request: dict[str, Any]
    run_ids: list[str]


class Run(Response):
    id: str
    job_id: str
    campaign_id: str
    candidate_id: str
    dataset_id: str
    hardware_id: str
    mode: Literal["screen", "recovery"]
    seed: int
    repetition: int
    started_at: str
    finished_at: str
    instrumentation: str
    status: Literal["complete"]
    parameters: dict[str, Any]
    manifest_digest: str


class Hardware(Response):
    id: str
    cpu_family: str
    cache: dict[str, str]
    logical_cpus: int
    os: str
    counters_available: bool
    timer: str
    power_notes: str


class Artifact(Response):
    id: str
    run_id: str
    type: str
    media_type: str
    bytes: int
    digest: str
    schema_: Annotated[str, Field(alias="schema")]
    publishable: bool


class RunDetail(Run):
    hardware: Hardware
    artifacts: list[Artifact]


class Metric(Response):
    stage: str
    name: str
    unit: str
    value: float | None
    sample_count: int | None
    quantile_method: str | None
    uncertainty: str | None
    source_class: Literal["measured", "simulated", "counted"]
    missing_reason: str | None


class Metrics(Response):
    run_id: str
    items: list[Metric]


class Incident(Response):
    """One state change of one partition. `event_ordinal` is the partition's generation after it."""

    id: str
    run_id: str
    event_ordinal: int
    at_ns: int
    session: str
    partition: int
    seq: int
    state_before: str
    state_after: str
    reason: str
    fixture_ref: str


class Event(Response):
    ordinal: int
    at_ns: int
    kind: Literal["decision", "datagram", "gateway", "request", "retransmit"]
    partition: int | None
    payload: dict[str, Any]


class Events(Response):
    run_id: str
    items: list[Event]
    total: int
    next_after: int | None


class Side(Response):
    run_id: str
    candidate_id: str
    repetitions: int
    median: float


class ComparedMetric(Response):
    stage: str
    name: str
    unit: str
    left: Side
    right: Side
    ratio: float
    ci95: tuple[float, float] | None
    pairs: int | None


class Comparison(Response):
    kind: Literal["paired", "exploratory"]
    explanation: str
    dataset_id: str
    metrics: list[ComparedMetric]


class Page[T](Response):
    items: list[T]
    total: int
    next_cursor: str | None
