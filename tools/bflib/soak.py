"""P15: hours of live faults against the engine, with the local service working beside it."""

from __future__ import annotations

import json
import re
import shutil
import signal
import statistics
import subprocess
import tempfile
import threading
import time
from pathlib import Path

from .bench import machine, on_mains
from .common import ARTIFACTS, BUILD, ROOT, BfError, evidence, guard
from .testing import build

TOOL = BUILD / "release/bf_soak"
FAULTS = ("bursts", "outages", "lost", "delayed", "duplicated", "truncated", "conflicting", "poisoned", "silences", "abrupt_ends", "requests_ignored", "bad_snapshots", "stalls", "restarts")
LIMITS = {"rss_growth_percent": 5, "longest_drain_ns": 2_000_000_000, "unchecked_percent": 1}
SERVICE_LIVES = 4  # the service is killed and restarted between them


def seconds(text: str) -> int:
    m = re.fullmatch(r"(\d+)([smh])", text)
    if not m or int(m[1]) == 0:
        raise BfError(f"{text}: expected a duration such as 90s, 30m or 2h", 2)
    return int(m[1]) * {"s": 1, "m": 60, "h": 3600}[m[2]]


def growth(samples: list[float]) -> float:
    """Percent between the first and last quarter of what follows the warm-up, a tenth of the run."""
    steady = samples[max(1, len(samples) // 10):]
    quarter = max(1, len(steady) // 4)
    return round(100 * (statistics.median(steady[-quarter:]) / statistics.median(steady[:quarter]) - 1), 2)


def judge(rows: list[dict], summary: dict, wanted_s: int) -> list[str]:
    """Everything that disqualifies a run the program itself called clean."""
    problems = []
    if len(rows) < 8:
        return [f"only {len(rows)} reports, too few to judge a plateau"]
    if summary["seconds"] < wanted_s:
        problems.append(f"ran {summary['seconds']} s of {wanted_s}")
    if (g := growth([r["rss_bytes"] for r in rows])) > LIMITS["rss_growth_percent"]:
        problems.append(f"resident memory grew {g}% at level occupancy")
    if missing := [f for f in FAULTS if summary[f] == 0]:
        problems.append(f"faults that never happened: {missing}")
    if (d := max(r["longest_drain_ns"] for r in rows)) > LIMITS["longest_drain_ns"]:
        problems.append(f"a backlog took {d / 1e9:.1f} s to drain")
    if (b := max(r["peak_backlog"] for r in rows)) > summary["input_queue"]:
        problems.append(f"a backlog of {b} exceeds the queue")
    if summary["unchecked"] * 100 > LIMITS["unchecked_percent"] * (summary["checked"] + summary["unchecked"]):
        problems.append("too many positions could not be checked against the truth")
    if min(summary["full_checks"], summary["replays"], summary["samples"]) == 0:
        problems.append("a kind of check never ran")
    if summary["samples_offered"] - summary["samples_dropped"] - summary["samples"] not in range(4097):  # some may still be queued
        problems.append("observer samples do not reconcile")
    return problems


class Companion(threading.Thread):
    """The local service under steady work, killed without warning a few times."""

    def __init__(self, data: Path, total_s: int):
        super().__init__(daemon=True)
        self.data, self.life_s = data, total_s / SERVICE_LIVES
        self.pause_s = max(5, total_s / 360)  # each job keeps about 5 MB, so a longer run spaces them out
        self.over = threading.Event()
        self.lives: list[dict] = []
        self.error: str | None = None

    def run(self) -> None:
        try:
            self._work()
        except Exception as e:  # reported by the main thread, which owns the verdict
            self.error = f"{type(e).__name__}: {e}"

    def _work(self) -> None:
        from .service import Server, _rss_kib

        server = Server(self.data)
        done: list[str] = []
        try:
            while not self.over.is_set():
                until, rss = time.monotonic() + self.life_s, []
                while time.monotonic() < until and not self.over.is_set():
                    job = server.finish(server.submit(f"soak-{len(done):08d}")["id"])
                    if job["state"] != "succeeded":
                        raise BfError(f"job {len(done)} ended as {job['state']}")
                    done.append(job["run_ids"][0])
                    rss.append(_rss_kib(server.process.pid))
                    self.over.wait(self.pause_s)
                self.lives.append({"jobs": len(rss), "rss_kib": [rss[0], max(rss), rss[-1]], "rss_growth_percent": growth(rss) if len(rss) >= 20 else None})
                if not self.over.is_set():
                    server.stop(signal.SIGKILL)
                    server.start()
                    if (n := server.http.get("/api/v1/runs?limit=1").json()["total"]) != len(done):
                        raise BfError(f"{n} of {len(done)} finished runs survived a kill")
        finally:
            server.stop()


def _asleep_s() -> float:
    return time.clock_gettime(time.CLOCK_BOOTTIME) - time.clock_gettime(time.CLOCK_MONOTONIC)


def soak(duration: str) -> dict:
    with machine(exclusive=False):  # a timing campaign would otherwise starve the service's jobs
        return _soak(duration)


def _soak(duration: str) -> dict:
    wanted, started = seconds(duration), time.time()
    guard(need_disk=2 << 30, need_mem=1 << 30)
    build("release")
    before, mains = _asleep_s(), on_mains()
    rows: list[dict] = []
    with tempfile.TemporaryDirectory(dir=ARTIFACTS, prefix="soak-") as tmp:
        companion = Companion(Path(tmp) / "service", wanted)
        companion.start()
        errors = open(Path(tmp) / "stderr", "w+")
        engine = subprocess.Popen([TOOL, "--seconds", str(wanted), "--dir", str(Path(tmp) / "engine")], cwd=ROOT, stdout=subprocess.PIPE, stderr=errors, text=True)
        try:
            for line in engine.stdout:
                rows.append(json.loads(line))
                if len(rows) % 30 == 0 and "at_s" in rows[-1]:
                    r = rows[-1]
                    print(f"{r['at_s'] / 60:.0f} min: {r['applied']:,} messages, {r['invalidations']:,} recoveries, {r['rss_bytes'] >> 20} MiB, {r['checked']:,} checks", flush=True)
                    guard()
                if companion.error:
                    break
        finally:
            if engine.poll() is None and companion.error:
                engine.terminate()
            code = engine.wait(60)
            companion.over.set()
            companion.join(90)
        errors.seek(0)
        message = errors.read().strip()
        errors.close()
        disk = shutil.disk_usage(ROOT).free
    summary = rows.pop() if rows and rows[-1].get("summary") else None
    if companion.error:
        raise BfError(f"soak: the service failed: {companion.error}")
    if code != 0 or summary is None:
        raise BfError(f"soak: {message or f'the engine ended with status {code}'}")
    problems = judge(rows, summary, wanted)
    for i, life in enumerate(companion.lives):
        if (life["rss_growth_percent"] or 0) > LIMITS["rss_growth_percent"]:
            problems.append(f"the service grew {life['rss_growth_percent']}% in life {i + 1}")
    gaps = [round(b["at_s"] - a["at_s"], 1) for a, b in zip(rows, rows[1:], strict=False) if b["at_s"] - a["at_s"] > 12]
    curve = rows[:: max(1, len(rows) // 48)]
    settled = summary["ready_ns"] / (summary["ready_ns"] + summary["uncertain_ns"])
    record = {"requested_s": wanted, "ran_s": summary["seconds"], "slept_s": round(_asleep_s() - before, 1), "report_gaps_s": gaps, "on_mains": [mains, on_mains()], "problems": problems, "limits": LIMITS,
              "rss_growth_percent": growth([r["rss_bytes"] for r in rows]), "rss_mib": [round(f(r["rss_bytes"] for r in rows) / 2**20, 1) for f in (min, max)],
              "peak_backlog": max(r["peak_backlog"] for r in rows), "longest_drain_ms": round(max(r["longest_drain_ns"] for r in rows) / 1e6, 1),
              "longest_uncertain_ms": round(max(r["longest_uncertain_ns"] for r in rows) / 1e6, 1), "ready_percent": round(100 * settled, 2),
              "engine": summary, "service": companion.lives, "free_disk_gib": round(disk / 2**30, 1), "curve": [[r["at_s"], r["rss_bytes"], r["applied"], r["peak_backlog"]] for r in curve]}
    evidence("P15", f"soak-{duration}", record, started)
    if problems:
        raise BfError("soak: " + "; ".join(problems))
    print(f"soak {duration}: {summary['applied']:,} messages in {summary['sessions']:,} sessions, {summary['invalidations']:,} recoveries, {summary['checked']:,} positions and {summary['full_checks']:,} whole books equal to the truth, "
          f"{summary['replays']} journals replayed; memory {record['rss_growth_percent']:+}%, {sum(x['jobs'] for x in companion.lives)} service jobs over {len(companion.lives) - 1} kills")
    return record
