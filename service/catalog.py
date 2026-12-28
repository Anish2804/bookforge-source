"""Fills the reference tables from the repository, and projects verified manifests into the catalog."""

from __future__ import annotations

import hashlib
import json
import os
import platform
import sqlite3
from pathlib import Path

from bflib.common import ROOT
from forge import registry

from .store import StoreError, digest

NORMALIZATION = 1
MANIFEST = "bf.service.manifest.v1"
RECOVERY_SEEDS = (1, 2, 3, 4, 5)
ENGINE_LAYOUT = "L167"  # include/bookforge/engine/engine_book.hpp
BASELINES = {"B0": "Reference book: sorted maps and lists", "B1": "Sorted contiguous prices", "B2": "Hand-written bitmap ladder"}


def dataset_specs() -> dict[str, dict]:
    """Every dataset the service offers, by id. A request can name an id, never a file."""
    splits = json.loads((ROOT / "configs/splits.json").read_text())["splits"]
    size = {"train": 100_000, "validation": 100_000, "holdout": 500_000}
    out = {f"ds-{r}-s{s}": {"workload": r, "seed": s, "events": size[name], "split": name} for name, x in splits.items() for r in x["regimes"] for s in x["seeds"]}
    return out | {f"ds-recovery-s{s}": {"workload": "instrument", "seed": s, "events": None, "split": "lab"} for s in RECOVERY_SEEDS}


def _dataset_rows() -> list[tuple]:
    from bflib.data import generate
    from bflib.recovery import traces

    rows = []
    for id_, spec in dataset_specs().items():
        if spec["split"] == "lab":
            metas = [json.loads(t.with_suffix(".json").read_text()) for t in traces(spec["seed"])]
            found = digest([m["sha256"] for m in metas])
            count = sum(m["events"] for m in metas)
            kind = "recovery"
        else:
            path, meta = generate(spec["workload"], spec["seed"], spec["events"])
            found, count, kind = meta["sha256"], meta["events"], "events"
            if not path.exists():
                raise StoreError(f"{id_}: the dataset is missing")
        profile = {"workload": spec["workload"], "seed": spec["seed"]}
        rows.append((id_, found, NORMALIZATION, kind, json.dumps(profile, sort_keys=True), "synthetic, bf_gen", "MIT", 1, spec["split"], f"{spec['workload']}-s{spec['seed']}", count, 1))
    return rows


def hardware() -> dict:
    """Describes the machine without anything that identifies the individual one."""
    cache = Path("/sys/devices/system/cpu/cpu0/cache")
    read = lambda p: p.read_text().strip()
    levels = {f"L{read(c / 'level')}{read(c / 'type')[:1]}": read(c / "size") for c in sorted(cache.glob("index*"))}
    model = next((line.split(":", 1)[1].strip() for line in Path("/proc/cpuinfo").read_text().splitlines() if line.startswith("model name")), "unknown")
    governor = Path("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor")
    paranoid = int(read(Path("/proc/sys/kernel/perf_event_paranoid")))
    row = {"cpu_family": model, "cache": levels, "logical_cpus": os.cpu_count() or 1, "os": f"{platform.system()} {platform.release()}", "counters_available": paranoid <= 2,
           "timer": "invariant TSC, calibrated against the monotonic clock", "power_notes": f"governor {read(governor)}" if governor.exists() else "governor unknown"}
    return {"id": "hw-" + digest(row)[:12], **row}


def sync(db: sqlite3.Connection) -> dict:
    """Idempotent; returns this machine's hardware row. A reference row whose content changed under the same id is an error, not an update."""
    def put(table: str, columns: str, row: tuple) -> None:
        names = columns.split(", ")
        db.execute(f"INSERT INTO {table} ({columns}) VALUES ({', '.join('?' * len(names))}) ON CONFLICT (id) DO NOTHING", row)
        stored = db.execute(f"SELECT {columns} FROM {table} WHERE id = ?", (row[0],)).fetchone()
        if tuple(stored) != row:
            raise StoreError(f"{table} {row[0]} changed since the catalog was created; use a new data directory")

    for row in _dataset_rows():
        put("dataset", "id, digest, normalization, kind, profile_json, origin, licence, redistribution, split, split_group, row_count, schema_version", row)
    for x in registry.enumerate_all():
        put("candidate", "id, policy_json, semantic_profile, schema_version, config_digest, code_key, eligible, rejection_code",
            (x.id, json.dumps(x.policy, sort_keys=True), x.league, 1, digest(x.policy), None if x.rejection else x.code_key, int(x.rejection is None), x.rejection["code"] if x.rejection else None))
    for id_, text in BASELINES.items():
        policy = {"baseline": text}
        put("candidate", "id, policy_json, semantic_profile, schema_version, config_digest, code_key, eligible, rejection_code",
            (id_, json.dumps(policy), "level3", 1, digest(policy), id_, 1, None))
    h = hardware()
    _put_hardware(db, h)
    _import_selection(db, h["id"])
    return h


def _put_hardware(db: sqlite3.Connection, h: dict) -> None:
    db.execute("INSERT INTO hardware VALUES (?, ?, ?, ?, ?, ?, ?, ?) ON CONFLICT DO NOTHING",  # the id is a digest of the rest
               (h["id"], h["cpu_family"], json.dumps(h["cache"], sort_keys=True), h["logical_cpus"], h["os"], int(h["counters_available"]), h["timer"], h["power_notes"]))


def _import_selection(db: sqlite3.Connection, hardware_id: str) -> None:
    """The committed layout selection, as an immutable campaign."""
    record = json.loads((ROOT / "evidence/P07/frozen.json").read_text())
    selection, sha = record["selection"], record["selection_sha256"]
    id_ = "cmp_frozen_" + sha[:12]
    if db.execute("SELECT 1 FROM campaign WHERE id = ?", (id_,)).fetchone():
        return
    frozen_at = record["frozen_utc"].removesuffix("Z") + ".000Z"
    db.execute("INSERT INTO campaign VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
               (id_, "Frozen layout selection", selection["race_sha256"], record["source"]["commit"], hardware_id, "throughput", 0, 1 << 30, "frozen", frozen_at))
    for objective, rule in selection["objectives"].items():
        for regime, candidate in rule["by_regime"].items():
            db.execute("INSERT INTO decision VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)",
                       (id_, objective, regime, candidate, 1, "won the validation race, ties decided by size", json.dumps({"books_in_memory": 2}), frozen_at, "evidence/P07/holdout.json"))


def verify_manifest(directory: Path) -> tuple[dict, str]:
    """Reads a job's manifest and checks every file it lists. Raises on any deviation."""
    raw = (directory / "manifest.json").read_bytes()
    if len(raw) > 16 << 20:
        raise StoreError("the manifest is too large")
    m = json.loads(raw)
    if m.get("schema") != MANIFEST:
        raise StoreError("unknown manifest schema")
    for name, expected in m["files"].items():
        path = contained(directory, name)
        if path.stat().st_size != expected["bytes"] or file_digest(path) != expected["sha256"]:
            raise StoreError(f"{name} does not match the manifest")
    return m, hashlib.sha256(raw).hexdigest()


def file_digest(path: Path) -> str:
    with open(path, "rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def contained(root: Path, relative: str) -> Path:
    """Resolves a stored key beneath root; symlinks and parent references cannot leave it."""
    path = (root / relative).resolve(strict=True)
    if not path.is_relative_to(root.resolve()) or not path.is_file():
        raise StoreError("the path leaves its directory")
    return path


def project(db: sqlite3.Connection, m: dict, manifest_digest: str, prefix: str) -> None:
    """Inserts one job's results. The caller's transaction makes them visible together or not at all."""
    job = m["job"]
    for r in m["runs"]:
        db.execute("INSERT INTO run VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 'complete', ?, ?)",
                   (r["id"], job["id"], job["campaign_id"], r["candidate_id"], r["dataset_id"], m["hardware"]["id"], job["request"]["mode"], r["seed"], r["repetition"], r["started_at"],
                    r["finished_at"], r["instrumentation"], json.dumps(r["parameters"], sort_keys=True), manifest_digest))
        db.executemany("INSERT INTO metric VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                       [(r["id"], x["stage"], x["name"], x["unit"], x["value"], x.get("sample_count"), x.get("quantile_method"), x.get("uncertainty"), x["source_class"], x.get("missing_reason"))
                        for x in r["metrics"]])
        db.executemany("INSERT INTO artifact VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)",
                       [(a["id"], r["id"], f"{prefix}/{a['file']}", a["type"], a["media_type"], m["files"][a["file"]]["bytes"], m["files"][a["file"]]["sha256"], a["schema"], 0) for a in r["artifacts"]])
        db.executemany("INSERT INTO incident VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                       [(x["id"], r["id"], x["event_ordinal"], x["at_ns"], x["session"], x["partition"], x["seq"], x["state_before"], x["state_after"], x["reason"], x["fixture_ref"])
                        for x in r["incidents"]])


def rebuild(directory: Path, db: sqlite3.Connection) -> dict:
    """Adds every campaign, successful job and result that manifests hold and the catalog lacks."""
    sync(db)
    restored, refused = 0, {}
    for path in sorted((directory / "jobs").glob("*/attempt-*/manifest.json")):
        prefix = path.parent.relative_to(directory).as_posix()
        try:
            m, sha = verify_manifest(path.parent)
        except (StoreError, OSError, ValueError, KeyError) as e:
            refused[prefix] = str(e)
            continue
        c, j = m["campaign"], m["job"]
        if db.execute("SELECT 1 FROM job WHERE id = ?", (j["id"],)).fetchone():
            continue
        for h in m["campaign_hardware"], m["hardware"]:
            _put_hardware(db, h)
        db.execute("INSERT INTO campaign VALUES (:id, :name, :protocol_digest, :source_revision, :hardware_id, :objective, :seed, :memory_limit, :state, :created_at) ON CONFLICT DO NOTHING", c)
        for a in m["assignments"]:
            db.execute("INSERT INTO assignment VALUES (:campaign_id, :dataset_id, :candidate_id, :split, :stage, NULL, NULL) ON CONFLICT DO NOTHING", a | {"campaign_id": c["id"]})
        db.execute("INSERT INTO job (id, actor, idempotency_key, request_digest, request_json, campaign_id, trace_id, state, attempt, done, total, created_at, started_at, finished_at, "
                   "heartbeat_at, exit_code, manifest_digest) VALUES (?, ?, ?, ?, ?, ?, ?, 'succeeded', ?, ?, ?, ?, ?, ?, ?, 0, ?)",
                   (j["id"], j["actor"], j["idempotency_key"], digest(j["request"]), json.dumps(j["request"], sort_keys=True), c["id"], j["trace_id"], m["attempt"], j["total"], j["total"],
                    j["created_at"], m["started_at"], m["finished_at"], m["finished_at"], sha))
        project(db, m, sha, prefix)
        restored += 1
    return {"jobs": restored, "refused": refused}
