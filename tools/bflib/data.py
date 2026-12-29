"""P02: lab audit, dataset generation and split integrity."""

from __future__ import annotations

import fcntl
import hashlib
import json
import resource
import struct
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from reference import oracle

from .common import ARTIFACTS, BUILD, DATA, LAB, ROOT, BfError, evidence, guard, jobs, run

SCHEMA = {"stream": "large_string", "sequence": "int64", "timestamp_ns": "int64", "symbol": "large_string",
          "price_ticks": "int64", "quantity": "int64"}
SCENARIOS = ("normal", "high_volatility", "traffic_burst", "out_of_order", "duplicates", "missing_events", "recovery_events")

# What decides the content of a generated trace. A release carries these files, so its datasets have the same names.
GENERATOR = ("src/lab/generator.cpp", "src/book/reference_book.cpp", "src/domain/event_file.cpp")


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while block := f.read(1 << 20):
            h.update(block)
    return h.hexdigest()


def _rows(path: Path):
    """Streams rows in arrival order. Faults are observed as stored, never sorted away."""
    import pyarrow.parquet as pq

    pf = pq.ParquetFile(path)
    actual = {f.name: str(f.type) for f in pf.schema_arrow}
    if actual != SCHEMA:
        raise BfError(f"{path.name}: unexpected schema {actual}")
    for batch in pf.iter_batches(batch_size=8192):
        if any(c.null_count for c in batch.columns):
            raise BfError(f"{path.name}: null values")
        yield from zip(*(c.to_pylist() for c in batch.columns))


def classify(rows) -> dict:
    """What a receiver could observe about each partition's sequence, without hidden truth."""
    seen: dict[str, dict] = {}
    for stream, seq, ts, symbol, price, qty in rows:
        if price <= 0 or qty <= 0 or qty >= 1 << 32 or price >= 1 << 31:
            raise BfError(f"out-of-domain value at {stream}/{seq}")
        s = seen.setdefault(stream, {"rows": 0, "highest": 0, "payload": {}, "symbols": set(), "duplicates": 0,
                                     "conflicting_duplicates": 0, "late": 0, "forward_jumps": 0})
        s["rows"] += 1
        s["symbols"].add(symbol)
        payload = (ts, symbol, price, qty)
        if seq in s["payload"]:
            s["duplicates"] += 1
            s["conflicting_duplicates"] += s["payload"][seq] != payload
            continue
        s["payload"][seq] = payload
        s["late"] += seq < s["highest"]
        s["forward_jumps"] += seq > s["highest"] + 1
        s["highest"] = max(s["highest"], seq)
    return seen


def _summary(seen: dict) -> dict:
    return {p: {k: v for k, v in s.items() if k not in ("payload", "symbols")} | {
        "symbols": sorted(s["symbols"]), "missing_below_highest": s["highest"] - len(s["payload"])} for p, s in sorted(seen.items())}


def _audit_scenario(path: Path) -> tuple[dict, dict]:
    seen = classify(_rows(path))
    truth = {(p, q): payload for p, s in seen.items() for q, payload in s["payload"].items()}
    return _summary(seen), truth


def decode_itch(data: bytes) -> list[dict]:
    """Maps the lab's length-prefixed ITCH A/E/X/U/D messages to normalized events."""
    formats = {b"A": ">QcI8sI", b"E": ">QIQ", b"X": ">QI", b"U": ">QQII", b"D": ">Q"}
    events, at = [], 0
    while at < len(data):
        if at + 2 > len(data):
            raise BfError("truncated ITCH length prefix")
        size = struct.unpack_from(">H", data, at)[0]
        body = data[at + 2:at + 2 + size]
        fmt = formats.get(body[:1])
        if len(body) != size or fmt is None or size != 11 + struct.calcsize(fmt):
            raise BfError(f"malformed or unsupported ITCH message at byte {at}")
        f = struct.unpack_from(fmt, body, 11)
        e = {"seq": len(events) + 1, "order_id": f[0]}
        match body[:1]:
            case b"A": e |= {"kind": "add", "side": {b"B": "bid", b"S": "ask"}[f[1]], "quantity": f[2], "price": f[4]}
            case b"E": e |= {"kind": "reduce", "reason": "execute", "quantity": f[1]}
            case b"X": e |= {"kind": "reduce", "reason": "cancel", "quantity": f[1]}
            case b"U": e |= {"kind": "replace", "new_order_id": f[1], "quantity": f[2], "price": f[3]}
            case b"D": e |= {"kind": "delete"}
        events.append(e)
        at += 2 + size
    return events


def audit() -> dict:
    started = time.time()
    base = LAB / "phase29/datasets/bookforge"
    pinned = json.loads((ROOT / "configs/lab_sources.json").read_text())["sha256"]
    missing = [n for n in pinned if not (base / n).is_file()]
    if missing:
        raise BfError(f"lab originals missing: {missing}")
    changed = [n for n, digest in pinned.items() if sha256(base / n) != digest]
    if changed:
        raise BfError(f"lab originals differ from recorded hashes: {changed}")

    reports, truths = {}, {}
    for name in SCENARIOS:
        reports[name], truths[name] = _audit_scenario(base / f"scenarios/{name}.parquet")

    # Expected faults are derived from the clean trace and compared as exact sets.
    normal = truths["normal"]
    lost = normal.keys() - truths["missing_events"].keys()
    total = lambda name, key: sum(p[key] for p in reports[name].values())
    facts = {
        "clean traces have no duplicates, gaps or late rows": all(
            total(n, k) == 0 for n in ("normal", "high_volatility", "traffic_burst") for k in ("duplicates", "late", "missing_below_highest")),
        "duplicates carry exactly 1000 identical copies": truths["duplicates"] == normal and total("duplicates", "duplicates") == 1000
        and total("duplicates", "conflicting_duplicates") == 0,
        "out_of_order is a permutation of normal": truths["out_of_order"] == normal and total("out_of_order", "late") > 0,
        "recovery_events is exactly the set lost from missing_events": len(lost) == 1000
        and truths["recovery_events"] == {k: normal[k] for k in lost},
        "surviving rows of missing_events are unmodified": all(normal[k] == v for k, v in truths["missing_events"].items()),
    }
    failed = [k for k, ok in facts.items() if not ok]
    if failed:
        raise BfError(f"scenario ground truth violated: {failed}")

    itch = decode_itch((base / "synthetic_itch.bin").read_bytes())
    book = oracle.OracleBook()
    outcomes = {book.apply(e)[0] for e in itch}
    if outcomes != {"applied"} or book.orders:
        raise BfError(f"ITCH fixture does not replay cleanly: {outcomes}, {len(book.orders)} left")

    report = {
        "scenarios": reports, "ground_truth": facts,
        "mapping": {
            "parquet": {"stream": "partition", "sequence": "seq", "timestamp_ns": "exchange_ns (scenario clock)", "symbol": "instrument",
                        "price_ticks": "price", "quantity": "quantity", "kind": "trade",
                        "level3_eligible": False, "rejected_for": "L3 replay and layout benchmarks",
                        "reason": "no side, order identity or order lifecycle; inventing them is prohibited",
                        "used_for": "sequencing, duplicate, gap, reorder and repair tests"},
            "itch": {"messages": len(itch), "level3_eligible": True,
                     "note": "length-prefixed messages without MoldUDP64 framing or a stock directory; at most one order is live"}},
        "peak_rss_mib": round(resource.getrusage(resource.RUSAGE_SELF).ru_maxrss / 1024, 1)}
    evidence("P02", "lab-audit", report, started)
    print(f"audit: {len(SCENARIOS)} scenarios and ITCH fixture verified, {len(facts)} ground-truth facts hold, "
          f"peak RSS {report['peak_rss_mib']} MiB")
    return report


def workload_args(name: str, directory: str = "workloads") -> list[str]:
    path = ROOT / "configs" / directory / f"{name}.json"
    if not path.is_file():
        raise BfError(f"unknown workload {name}")
    spec = json.loads(path.read_text())
    flat = {k: v for k, v in spec.items() if isinstance(v, int) and k != "memory_budget_mib"} | spec["mix"] | {"near": int(spec["price_model"] == "near")}
    return [f"{k}={v}" for k, v in flat.items()]


def generate(workload: str, seed: int, events: int, directory: str = "workloads") -> tuple[Path, dict]:
    """Returns a cached dataset; the key covers the generator sources and every parameter."""
    args = workload_args(workload, directory)
    sources = [ROOT / p for p in GENERATOR]
    key = hashlib.sha256("|".join([*map(sha256, sources), *args, str(seed), str(events)]).encode()).hexdigest()[:16]
    out = DATA / f"{workload}-s{seed}-n{events}-{key}.bfev"
    meta = out.with_suffix(".json")
    if meta.exists() and out.exists():
        return out, json.loads(meta.read_text())
    guard(need_disk=(events + 600_000) * 48)
    out.parent.mkdir(parents=True, exist_ok=True)
    with open(out.with_suffix(".lock"), "w") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)  # two processes writing one trace could record the digest of half a file
        if not (meta.exists() and out.exists()):
            generator = next((p for p in (BUILD / "forge/bf_gen", BUILD / "release/bf_gen") if p.exists()), None)
            if generator is None:
                raise BfError("bf_gen is not built")
            done = run([generator, "--out", out, "--seed", str(seed), "--events", str(events), *args], capture=True)
            partial = meta.with_suffix(".json.partial")
            partial.write_text(json.dumps(json.loads(done.stdout) | {"sha256": sha256(out), "workload": workload, "seed": seed}))
            partial.replace(meta)
    return out, json.loads(meta.read_text())


def check_splits(spec: dict) -> dict:
    """Rejects any (regime, seed) reuse and any reserved regime outside holdout."""
    owner: dict[tuple[str, int], str] = {}
    for split, s in spec["splits"].items():
        for regime in s["regimes"]:
            if split != "holdout" and regime in spec["reserved_regimes"]:
                raise BfError(f"reserved regime {regime} leaks into {split}")
            for seed in s["seeds"]:
                if (regime, seed) in owner:
                    raise BfError(f"{regime}/{seed} is in both {owner[regime, seed]} and {split}")
                owner[regime, seed] = split
    seeds = [set(s["seeds"]) for s in spec["splits"].values()]
    if sum(map(len, seeds)) != len(set().union(*seeds)):
        raise BfError("a seed is shared between splits")
    return {split: sum(1 for v in owner.values() if v == split) for split in spec["splits"]}


def verify(seed: int) -> dict:
    from .testing import build

    started = time.time()
    build("release")
    counts = check_splits(json.loads((ROOT / "configs/splits.json").read_text()))
    names = sorted(p.stem for p in (ROOT / "configs/workloads").glob("*.json"))
    scratch = ARTIFACTS / "verify"
    scratch.mkdir(parents=True, exist_ok=True)

    def one(name: str) -> dict:
        results = []
        for attempt in (seed, seed, seed + 1):
            path = scratch / f"{name}-{len(results)}.bfev"
            # W1: 10k measured events after the workload's opening state.
            done = run([BUILD / "release/bf_gen", "--out", path, "--seed", str(attempt), "--events", "10000", *workload_args(name)], capture=True)
            results.append((sha256(path), json.loads(done.stdout)))
            if len(results) == 1:
                run([BUILD / "release/bf_replay", path], capture=True)  # reader validates checksum and every record
            path.unlink()
        if results[0] != results[1] or results[0][0] == results[2][0]:
            raise BfError(f"{name}: generation is not a deterministic function of the seed")
        return results[0][1] | {"sha256": results[0][0]}

    with ThreadPoolExecutor(jobs()) as pool:
        reports = dict(zip(names, pool.map(one, names)))
    report = {"seed": seed, "events_per_workload": 10000, "splits": counts, "workloads": reports}
    evidence("P02", "generator", report, started)
    print(f"verify: {len(names)} workloads deterministic at seed {seed}; splits disjoint {counts}")
    return report
