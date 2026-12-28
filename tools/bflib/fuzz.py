"""P15: coverage-guided fuzzing of every parser, the books and the recovery engine, in resumable shards."""

from __future__ import annotations

import contextlib
import hashlib
import json
import re
import shutil
import subprocess
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from .common import ARTIFACTS, BUILD, ROOT, BfError, evidence, git, guard, run, write_json
from .testing import build

# Longest input per target: enough for its format, short enough to stay fast.
TARGETS = {"wire": 1500, "event_json": 400, "event_file": 2048, "book": 4096, "snapshot": 2048, "recovery": 2048, "journal": 24576, "command": 512}
SECONDS = {"smoke": 60, "release": 1800}
SHARD = 300
WORKERS = 4
LIMITS = ["-rss_limit_mb=900", "-malloc_limit_mb=600", "-timeout=20", "-print_funcs=0", "-print_final_stats=1"]
KEPT = ROOT / "tests/fuzz/regressions"
HOME = ARTIFACTS / "fuzz"


def _digest() -> str:
    """Everything the targets are compiled from. Time spent on other code does not count."""
    names = git("ls-files", "-co", "--exclude-standard", "src", "include", "tests/fuzz", "cmake", "CMakeLists.txt", "tests/CMakeLists.txt").splitlines()
    return hashlib.sha256("".join(f"{n}\0{hashlib.sha256((ROOT / n).read_bytes()).hexdigest()}" for n in sorted(names)).encode()).hexdigest()[:16]


def _records(segment: bytes) -> list[tuple[int, bytes]]:
    """(kind, payload) of every record; the layout is described in src/replay/journal.cpp."""
    at, out = 29 + int.from_bytes(segment[21:25], "big"), []
    while at + 40 <= len(segment):
        size = int.from_bytes(segment[at + 4:at + 8], "big")
        out.append((segment[at + 8], segment[at + 36:at + 36 + size]))
        at += 40 + size
    return out


def _seeds() -> dict[str, list[bytes]]:
    """Real files of each format. Random bytes would spend the whole budget on the first length check."""
    out: dict[str, list[bytes]] = {t: [] for t in TARGETS}
    with tempfile.TemporaryDirectory(dir=ARTIFACTS) as tmp:
        root = Path(tmp)
        shape = "live=6 max_orders=16 half_width=8 near=4 price_lo=1 price_hi=60 add=400 delete=200 execute_full=100 cancel_full=100 reduce=100 replace=100"
        commands = [f"generate out={root}/{i}.bfev seed={i} events=30 {shape}" for i in range(3)]
        faults = {"clean": "", "loss": "fault=lose:0:ab:20:2", "damage": "fault=bogus:0:ab:30", "restart": "fault=restart:0:40"}
        commands += [f"lab trace={root}/0.bfev trace={root}/1.bfev trace={root}/2.bfev journal={root}/{name} {fault}" for name, fault in faults.items()]
        answers = subprocess.run([BUILD / "release/bf_portable"], input="\n".join(commands) + "\n", text=True, capture_output=True, check=True).stdout
        if '"error"' in answers:
            raise BfError(f"fuzz seeds: {answers[:400]}")
        out["event_file"] = [p.read_bytes() for p in sorted(root.glob("*.bfev"))]
        for name in faults:
            run([BUILD / "release/bf_timetravel", "checkpoint", root / name, "--every", "60"], capture=True)
            segment = (root / name / "segment-00000000.bfj").read_bytes()
            checkpoint = sorted((root / name).glob("*.bfc"))[0].read_bytes()
            for c in (b"", checkpoint):
                if len(segment) < 0x10000:
                    out["journal"].append(bytes([0]) + len(segment).to_bytes(2, "big") + bytes(2) + len(c).to_bytes(2, "big") + segment + c)
            for kind, payload in _records(segment):
                if kind in (1, 2):
                    out["wire"].append(payload)
                if kind == 3:
                    out["snapshot"].append(payload[:-4])
    for trace in sorted((ROOT / "tests/golden/traces").glob("*.jsonl")):
        out["event_json"] += [line.encode() for line in trace.read_text().splitlines()]
    out["command"] = [b"describe", b"open journal=j\ninfo\nseek position=40\nstep count=20 until=change\nstate books=1\ndecide\ndigest", b"open journal=j\nseek time=2000000\ninputs from=0 count=9\ninput at=3\nclose",
                      b"open journal=j\nseek partition=0 session=D1 sequence=9", b"book trace=t at=50 depth=5 tape=5\nevents trace=t from=3 count=4\nheatmap trace=t from=0 to=90 columns=7 depth=3",
                      b"profile trace=t\nstates trace=t every=1", b"footprints max_orders=64 price_lo=1 price_hi=500 id_hi=900", b"kernel name=B2 trace=t reps=1\nmemory name=L167 trace=t at=30",
                      b"generate out=o seed=3 events=50 live=5 max_orders=9 half_width=4 near=2 price_lo=1 price_hi=30 add=1"]
    # These two read their input as decisions, so any bytes are a valid start.
    out["book"] = out["recovery"] = [hashlib.shake_256(bytes([i])).digest(200 * (i + 1)) for i in range(6)]
    missing = [t for t, s in out.items() if not s]
    if missing:
        raise BfError(f"no fuzz seeds for {missing}")
    return out


def _target(name: str, *args: object, wait: float = 300) -> subprocess.CompletedProcess[str]:
    command = [BUILD / f"fuzz/tests/fuzz_{name}", *LIMITS, f"-max_len={TARGETS[name]}", *args]
    return run(command, capture=True, check=False, timeout=wait)


def _replay(name: str) -> int:
    """Every input that ever broke something must stay harmless."""
    kept = sorted((KEPT / name).glob("*"))
    if kept and (done := _target(name, *kept)).returncode != 0:
        raise BfError(f"fuzz {name}: a kept regression fails again\n{done.stderr[-2500:]}")
    return len(kept)


def _keep_failure(name: str, home: Path, done: subprocess.CompletedProcess[str]) -> BfError:
    found = sorted((home / "failures").glob("*"), key=lambda p: p.stat().st_mtime)
    why = re.search(r"(property broken: .*|ERROR: .*|runtime error: .*)", done.stderr)
    where = "no input was saved"
    if found:
        small = home / f"minimal-{found[-1].name}"
        with contextlib.suppress(BfError):  # out of time: whatever it got to is on disk
            _target(name, "-minimize_crash=1", "-max_total_time=5", f"-exact_artifact_path={small}", found[-1], wait=60)
        where = str(small if small.is_file() else found[-1])
    return BfError(f"fuzz {name}: {why[1] if why else f'exit {done.returncode}'}\n  input {where}\n{done.stderr[-2500:]}")


def _shard(name: str, home: Path, seconds: int) -> dict:
    done = _target(name, f"-max_total_time={seconds}", f"-artifact_prefix={home / 'failures'}/", home / "corpus", wait=seconds + 300)
    if done.returncode != 0:
        raise _keep_failure(name, home, done)
    last = re.findall(r"cov: (\d+) ft: (\d+) corp: (\d+)", done.stderr)[-1]
    count = re.search(r"number_of_executed_units: (\d+)", done.stderr)
    return {"seconds": seconds, "executions": int(count[1]) if count else 0, "edges": int(last[0]), "features": int(last[1])}


def _fuzz(name: str, seeds: list[bytes], seconds: int, digest: str) -> dict:
    home = HOME / name
    for d in ("corpus", "failures"):
        (home / d).mkdir(parents=True, exist_ok=True)
    for s in seeds:
        (home / "corpus" / hashlib.sha1(s).hexdigest()).write_bytes(s)
    ledger = home / "ledger.json"
    record = json.loads(ledger.read_text()) if ledger.is_file() else {}
    if record.get("source") != digest:
        record = {"source": digest, "shards": []}
    replayed = _replay(name)
    while (spent := sum(s["seconds"] for s in record["shards"])) < seconds:
        record["shards"].append(_shard(name, home, min(SHARD, seconds - spent)))
        write_json(ledger, record)
        print(f"fuzz {name}: {spent + record['shards'][-1]['seconds']} of {seconds} s, {record['shards'][-1]['edges']} edges", flush=True)
    small = home / "merged"
    shutil.rmtree(small, ignore_errors=True)
    small.mkdir()
    if _target(name, "-merge=1", small, home / "corpus").returncode != 0:
        raise BfError(f"fuzz {name}: the corpus does not merge")
    shutil.rmtree(home / "corpus")
    small.rename(home / "corpus")
    files = sorted(p.name for p in (home / "corpus").iterdir())
    shards = record["shards"]
    return {"seconds": sum(s["seconds"] for s in shards), "executions": sum(s["executions"] for s in shards), "edges_by_shard": [s["edges"] for s in shards], "features": shards[-1]["features"],
            "corpus_inputs": len(files), "corpus_sha256": hashlib.sha256("\n".join(files).encode()).hexdigest(), "regressions_replayed": replayed}


def fuzz(profile: str, resume: bool, only: str | None = None) -> dict:
    """At least SECONDS[profile] of fuzzing per target on the present source. Nothing found is bounded evidence, not proof."""
    started = time.time()
    guard(need_disk=1 << 30, need_mem=3 << 30)
    build("release")
    build("fuzz")
    HOME.mkdir(parents=True, exist_ok=True)
    names = [only] if only else list(TARGETS)
    if not resume:
        for name in names:
            (HOME / name / "ledger.json").unlink(missing_ok=True)
    seeds, digest = _seeds(), _digest()
    with ThreadPoolExecutor(WORKERS) as pool:
        futures = {name: pool.submit(_fuzz, name, seeds[name], SECONDS[profile], digest) for name in names}
        results, failures = {}, []
        for name, f in futures.items():
            try:
                results[name] = f.result()
            except BfError as e:
                failures.append(str(e))
    if failures:
        raise BfError("\n".join(failures))
    report = {"profile": profile, "sanitizers": ["address", "undefined"], "seconds_per_target": SECONDS[profile], "source": digest, "targets": results}
    if not only:
        evidence("P15", f"fuzz-{profile}", {k if k != "source" else "fuzzed_source": v for k, v in report.items()}, started)
    for name, r in results.items():
        print(f"fuzz {name:<11} {r['executions']:>12,} runs in {r['seconds']} s, {r['edges_by_shard'][-1]} edges, {r['corpus_inputs']} corpus inputs, 0 failures")
    return report
