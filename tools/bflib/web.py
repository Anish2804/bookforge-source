"""P14: the product page. Builds it from the evidence and the browser module, serves it, tests it."""

from __future__ import annotations

import csv
import gzip
import json
import shutil
import sys
import tempfile
import threading
import time
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from forge import registry

from .common import ARTIFACTS, CONTAINER, ROOT, BfError, evidence, guard, run
from .data import workload_args
from .portable import DIST, MODULES
from .recovery import SCENARIOS, arguments
from .site import POLICY, SITE, cache, files
from .testing import build

WEB, PUBLIC = ROOT / "web", ROOT / "web/public"
EVIDENCE = ROOT / "evidence"
SCHEMA = "bf.web.v1"
JS_BUDGET, FIRST_SCENARIO_BUDGET = 250 << 10, 5 << 20


# ---- Data ----

def _load(path: str) -> dict:
    file = EVIDENCE / path
    if not file.is_file():
        raise BfError(f"evidence/{path} is missing; run the phase that records it")
    return json.loads(file.read_text())


def _source(path: str, record: dict) -> dict:
    """Where a number comes from. Every record the page shows carries this."""
    return {"file": f"evidence/{path}", "command": " ".join(["tools/bf", *record["command"][1:]]), "recorded_utc": record["recorded_utc"], "commit": record["source"]["commit"][:12],
            "uncommitted_changes": record["source"]["dirty"]}


def _summary() -> dict:
    baseline, calibration, holdout = _load("P04/baseline.json"), _load("P04/calibration.json"), _load("P07/holdout.json")
    tail, io, second, counters = _load("P11/tail.json"), _load("P11/io.json"), _load("P07/generalization.json"), _load("P11/counters.json")
    whole = _load("P11/engine-counters.json")
    recovery, pause, seeks, matrix = _load("P09/recovery.json"), _load("P09/compare-pause.json"), _load("P10/verify-seeks.json"), _load("P11/matrix.json")
    faults, load, parity, differential = _load("P10/journal-faults.json"), _load("P12/load.json"), _load("P13/wasm-parity.json"), _load("P03/differential.json")
    generator, audit = _load("P02/generator.json"), _load("P02/lab-audit.json")
    environment = calibration["environment"]
    objectives = lambda r: {k: {x: o.get(x) for x in ("selected", "policy", "strongest_eligible_baseline", "ratio", "verdict", "vs_B2_ignoring_budget")} | {"regret_percent": o.get("subset", {}).get("regret_percent")}
                            for k, o in r["objectives"].items()}
    requirements = json.loads((ROOT / "requirements.json").read_text())["requirements"]
    return {
        "schema": SCHEMA,
        "machine": {k: environment[k] for k in ("cpu_model", "governor", "kernel", "caches", "hardware_counters", "on_ac_power")},
        "workloads": {p.stem: {"args": " ".join(workload_args(p.stem)), **{k: v for k, v in json.loads(p.read_text()).items() if k in ("description", "live", "max_orders", "price_lo", "price_hi", "id_stride", "mix", "memory_budget_mib")}}
                      for p in sorted((ROOT / "configs/workloads").glob("*.json"))},
        "instrument": " ".join(workload_args("instrument", "lab")),
        "splits": json.loads((ROOT / "configs/splits.json").read_text()),
        "scenarios": {name: arguments(name, 1)[1].split() for name in SCENARIOS},
        "calibration": {"source": _source("P04/calibration.json", calibration), "ns_per_tick": calibration["ns_per_tick"][0], "empty_bracket_ns": calibration["empty_bracket_ns"]["p50"][0]},
        "baseline": {"source": _source("P04/baseline.json", baseline), "campaign": baseline["campaign"], "stats": baseline["stats"]},
        "holdout": {"source": _source("P07/holdout.json", holdout), "selection": holdout["selection_sha256"][:12], "protocol": holdout["protocol"], "findings": holdout["findings"],
                    "regimes": {k: {"seen": r["seen_in_validation"], "trials": r["trials"], "median": r["median"], "objectives": objectives(r)} for k, r in holdout["regimes"].items()}},
        "recovery": {"source": _source("P09/recovery.json", recovery), **{k: recovery[k] for k in ("runs", "scenarios", "evaluations", "allowed", "unsafe_allows", "native")}},
        "pause": {"source": _source("P09/compare-pause.json", pause), "window_ms": pause["window_ms"], "table": pause["table"]},
        "seeks": {"source": _source("P10/verify-seeks.json", seeks), "intervals": seeks["intervals"]},
        "journal": {"source": _source("P10/journal-faults.json", faults), "kills": faults["kills"], "full_disk": faults["full_disk"]},
        "engine": {"source": _source("P11/matrix.json", matrix), **{k: matrix[k] for k in ("capacity", "view", "load_curve", "observer", "scaling", "udp", "journal", "memory", "idle")}},
        "tail": {"source": _source("P11/tail.json", tail), "rate": tail["rate"], "verdict": tail["target"], "limit_ns": json.loads((ROOT / "configs/protocols/tail-v1.json").read_text())["view_target_ns"],
                 "subjects": {k: v["ns"] for k, v in tail["subjects"].items()}, "causes": tail["subjects"]["engine"]["causes"]["percent"]},
        # Judged over all gate runs. The latest one alone would call a tired drive cured.
        "drive_verdict": next(t["result"] for t in json.loads((ROOT / "requirements.json").read_text())["targets"] if t["scope"] == "Journal drain"),
        "io": {"source": _source("P11/io.json", io), "journal": {"append_max_ns": {k: io["journal"][k]["append"]["max"] for k in ("direct", "ring")},
                                                                  "durable_p50_ns": {"direct": io["journal"]["direct"]["commit"]["p50"], "ring": io["journal"]["ring"]["until_durable"]["p50"]}},
               "receive": io["receive"]},
        "generalization": {"source": _source("P07/generalization.json", second), "targets": {o: {k: v["verdict"] for k, v in t.items()} for o, t in second["targets"].items()},
                           "regimes": {k: {"group": r["group"], "objectives": {o: {"layout": x["answer"], "opponent": x["strongest_baseline"], "ratio": x["vs_strongest"]} for o, x in r["objectives"].items()}} for k, r in second["regimes"].items()}},
        "counters": {"source": _source("P11/counters.json", counters), "regimes": {k: {"layout": r["layout"], "cycles": r["cycles_vs_B2"], "events": {s: {e: r["per_mutation"][s][e] for e in ("cycles", "instructions", "branch-misses", "L1-dcache-load-misses", "LLC-load-misses")}
                                                                                                                                                for s in ("B2", r["layout"])}} for k, r in counters["regimes"].items()}},
        "engine_counters": {"source": _source("P11/engine-counters.json", whole), "cycles_engine_vs_hand": whole["cycles_engine_vs_hand"],
                            "per_message": {b: {n: {e: v[e] for e in ("cycles", "instructions", "branch-misses", "L1-dcache-load-misses", "LLC-load-misses", "L1-icache-load-misses")} for n, v in r.items()} for b, r in whole["per_message"].items()}},
        "service": {"source": _source("P12/load.json", load), "target": load["target"], "cells": load["cells"]},
        "browser": {"source": _source("P13/wasm-parity.json", parity), "parity": parity["parity"], "browsers": [{k: b.get(k) for k in ("browser", "status", "latency_ms", "timer_resolution_ms")} for b in parity["browsers"]]},
        "differential": {"source": _source("P03/differential.json", differential)} | {k: differential[k] for k in ("seeds", "transitions", "mismatches")},
        "datasets": {"generator": _source("P02/generator.json", generator), "workloads": generator["workloads"], "audit": _source("P02/lab-audit.json", audit), "lab": audit["scenarios"], "mapping": audit["mapping"],
                     "ground_truth": audit["ground_truth"]},
        "requirements": [{k: r[k] for k in ("id", "requirement", "status", "limitation", "evidence")} for r in requirements],
    }


def _race() -> dict:
    race, train = _load("P06/race.json"), _load("P06/train.json")
    keep = ("accounting", "model", "semifinalists", "finalists", "selected", "wall_s")
    return {"schema": SCHEMA, "source": _source("P06/race.json", race), "protocol": race["protocol"], "drift": race["drift"], "runs": race["runs"],
            "training": {"source": _source("P06/train.json", train), "observations": train["observations"], "leave_one_regime_out": train["leave_one_regime_out"]},
            "regimes": {k: {x: r[x] for x in keep} | {"screen": r["screen"], "predicted_ns": r.get("predicted_ns")} for k, r in race["regimes"].items()}}


def _runs() -> dict:
    frozen, directory = _load("P07/frozen.json"), EVIDENCE / "P04/baseline-w2"
    manifest = json.loads((directory / "manifest.json").read_text())
    histogram: dict[str, list[list[int]]] = defaultdict(list)
    with open(directory / "histogram.csv", newline="") as f:
        for row in csv.DictReader(f):
            histogram[row["subject"]].append([int(row["upper_tick"]), int(row["count"])])
    trials = []
    with open(directory / "outcomes.csv", newline="") as f:
        for row in csv.DictReader(f):
            number = lambda k: float(row[k]) if row[k] else None
            trials.append({"block": int(row["block"]), "position": int(row["position"]), "subject": row["subject"], "mode": row["mode"], "ns_per_event": number("ns_per_event"),
                           "p50": number("p50_ns"), "p99": number("p99_ns"), "p99.9": number("p99.9_ns")})
    return {"schema": SCHEMA, "campaign": manifest["campaign"], "source": manifest["source"], "histogram": histogram, "trials": trials,
            "pareto": {"frozen_utc": frozen["frozen_utc"], "selection": frozen["selection_sha256"][:12], "regimes": frozen["pareto"], "policies": frozen["policies"]}}


def _layouts() -> dict:
    return {"schema": SCHEMA, "axes": registry.AXES, "eight": [x.id for x in registry.initial_eight(registry.enumerate_all())],
            "layouts": [{"id": x.id, "policy": list(x.policy.values()), "code": "" if x.rejection else x.code_key, "rejection": x.rejection, "browser": x.browser_rejection} for x in registry.enumerate_all()]}


def bundle() -> None:
    out = PUBLIC / "evidence"
    shutil.rmtree(out, ignore_errors=True)
    (out / "baseline-w2").mkdir(parents=True)
    for name, make in (("summary", _summary), ("race", _race), ("runs", _runs), ("layouts", _layouts)):
        (out / f"{name}.json").write_text(json.dumps(make(), separators=(",", ":")))
    for name in ("histogram.csv", "outcomes.csv", "manifest.json", "protocol.json", "commands.txt", "summary.md", "reproduce.sh", "environment.redacted.json", "checksums.sha256"):
        shutil.copy(EVIDENCE / "P04/baseline-w2" / name, out / "baseline-w2" / f"{name}.txt" if name.endswith("sha256") else out / "baseline-w2" / name)


# ---- Build ----

def install() -> None:
    """Exactly the lockfile. npm verifies every package against its recorded hash; install scripts never run."""
    lock, stamp = WEB / "package-lock.json", WEB / "node_modules/.bf-lock"
    if stamp.is_file() and stamp.read_text() == lock.read_text():
        return
    run(["npm", "ci", "--prefer-offline", "--ignore-scripts", "--no-audit", "--no-fund"], cwd=WEB)
    stamp.write_text(lock.read_text())


def _packed(path: Path) -> int:
    return len(gzip.compress(path.read_bytes(), 9, mtime=0))


def _initial_scripts() -> list[Path]:
    """The entry script and everything it imports statically."""
    manifest = json.loads((SITE / ".vite/manifest.json").read_text())
    pending, seen = [k for k, v in manifest.items() if v.get("isEntry")], set()
    while pending:
        key = pending.pop()
        if key not in seen:
            seen.add(key)
            pending += manifest[key].get("imports", [])
    return [SITE / manifest[k]["file"] for k in sorted(seen)]


def _licences() -> str:
    """The notices that the bundled code asks to be kept with every copy."""
    emscripten = ROOT / ".tools/emsdk/upstream/emscripten"
    parts = {"BookForge": ROOT / "LICENSE", "React": WEB / "node_modules/react/LICENSE", "React DOM": WEB / "node_modules/react-dom/LICENSE", "Scheduler": WEB / "node_modules/scheduler/LICENSE", "Emscripten": emscripten / "LICENSE",
             "musl": emscripten / "system/lib/libc/musl/COPYRIGHT", "libc++": emscripten / "system/lib/libcxx/LICENSE.TXT", "libc++abi": emscripten / "system/lib/libcxxabi/LICENSE.TXT", "compiler-rt": emscripten / "system/lib/compiler-rt/LICENSE.TXT"}
    return "\n\n".join(f"{'=' * 78}\n{name}\n{'=' * 78}\n\n{path.read_text().strip()}" for name, path in parts.items()) + "\n"


def web_build() -> None:
    started = time.time()
    guard(need_disk=1 << 30)
    build("wasm")
    install()
    bundle()
    engine = PUBLIC / "engine"
    shutil.rmtree(engine, ignore_errors=True)
    engine.mkdir()
    for name in MODULES:
        shutil.copy(DIST / name, engine)
    (PUBLIC / "licenses.txt").write_text(_licences())
    run([WEB / "node_modules/.bin/tsc", "--noEmit"], cwd=WEB)
    run([WEB / "node_modules/.bin/vite", "build", "--manifest", "--logLevel", "warn"], cwd=WEB)
    scripts = {p.name: _packed(p) for p in _initial_scripts()}
    initial = sum(scripts.values()) + _packed(SITE / "theme.js")
    styles = sum(_packed(p) for p in SITE.glob("assets/*.css"))
    module = sum(_packed(SITE / "engine" / n) for n in MODULES)
    first = initial + styles + module + _packed(SITE / "index.html") + _packed(SITE / "evidence/summary.json")
    site = [p for p in SITE.rglob("*") if p.is_file() and ".vite" not in p.parts]
    report = {"initial_javascript_gzip": initial, "javascript_budget": JS_BUDGET, "initial_scripts": scripts, "styles_gzip": styles, "module_gzip": module, "first_scenario_gzip": first,
              "first_scenario_budget": FIRST_SCENARIO_BUDGET, "files": len(site), "site_bytes": sum(p.stat().st_size for p in site),
              "verdict": "PASS" if initial <= JS_BUDGET and first <= FIRST_SCENARIO_BUDGET else "FAIL"}
    evidence("P14", "build", report, started)
    print(f"web build: {initial / 1024:.1f} KiB initial JavaScript, {first / 1e6:.2f} MB to the first scenario, {len(site)} files in {SITE.relative_to(ROOT)}")
    if report["verdict"] != "PASS":
        raise BfError("the page exceeds its size budget")


# ---- Static server ----

class Site(ThreadingHTTPServer):
    """What a static host does: files, compression, headers. Nothing else, so the page has to work without a backend."""

    daemon_threads = True

    def __init__(self, port: int = 0):
        self.files = {path: (gzip.compress(content, 9, mtime=0), kind) for path, (content, kind) in files().items()}
        if not self.files:
            raise BfError("the page is not built; run tools/bf web build")
        super().__init__(("0.0.0.0" if CONTAINER else "127.0.0.1", port), _Handler)
        self.url = f"http://127.0.0.1:{self.server_port}/"


class _Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server: Site

    def do_GET(self) -> None:
        path = self.path.partition("?")[0]
        body, kind = self.server.files.get(path, (gzip.compress(b"not found"), "text/plain"))
        self.send_response(200 if path in self.server.files else 404)
        for name, value in (("Content-Type", kind), ("Content-Encoding", "gzip"), ("Content-Length", str(len(body))), ("Content-Security-Policy", POLICY), ("X-Content-Type-Options", "nosniff"),
                            ("Referrer-Policy", "no-referrer"), ("Cache-Control", cache(path))):
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_: object) -> None:
        pass


def web_serve(port: int) -> None:
    site = Site(port=port)
    print(f"serving {SITE.relative_to(ROOT)} at {site.url} until interrupted", flush=True)
    site.serve_forever()


# ---- Tests ----

BROWSERS = ("chromium", "firefox", "webkit")
FLOWS = ("recovery", "sessions", "race", "shell", "keyboard", "narrow")
LAYOUT_PARTS = 4
SHOTS = ARTIFACTS / "screenshots"


def _suite(plan: dict) -> dict:
    r = run(["node", WEB / "tests/run.mjs", json.dumps(plan)], capture=True, check=False, timeout=240, cwd=WEB)
    try:
        return json.loads(r.stdout)
    except json.JSONDecodeError:
        raise BfError(f"{plan['browser']} {plan['suite']}: no result; {(r.stderr or r.stdout)[-1500:]}") from None


def test_browser() -> None:
    """All suites in all three engines, four processes at a time. Nothing here is a timing measurement."""
    started = time.time()
    guard(need_mem=2 << 30)
    if not (SITE / "index.html").is_file():
        raise BfError("the page is not built; run tools/bf web build")
    build("release")
    install()
    shutil.rmtree(SHOTS, ignore_errors=True)
    SHOTS.mkdir(parents=True)
    with tempfile.TemporaryDirectory(dir=ARTIFACTS) as scratch, Site() as site:
        threading.Thread(target=site.serve_forever, daemon=True).start()
        archive = Path(scratch) / "session.bfa"
        run([ROOT / "tools/bf", "export", archive], capture=True)
        plans: list[dict] = []
        for b in BROWSERS:
            plans += [{"browser": b, "suite": "layout", "url": site.url, "part": i, "parts": LAYOUT_PARTS, "shots": str(SHOTS)} for i in range(LAYOUT_PARTS)]
            plans += [{"browser": b, "suite": "flows", "url": site.url, "group": g} for g in FLOWS]
            plans.append({"browser": b, "suite": "failures", "url": site.url, "archive": str(archive)})
            plans.append({"browser": b, "suite": "live", "command": [str(ROOT / "tools/bf"), "service", "--data", f"{scratch}/{b}", "run", "--session-file", f"{scratch}/{b}.json"]})
        with ThreadPoolExecutor(4) as pool:
            results = list(pool.map(_suite, plans))
        site.shutdown()
    browsers = {b: {"version": next(r["version"] for r in results if r["browser"] == b), "passed": sum(r["passed"] for r in results if r["browser"] == b), "failed": sum(len(r["failed"]) for r in results if r["browser"] == b)}
                for b in BROWSERS}
    failed = [{"browser": r["browser"], "suite": r["suite"], **f} for r in results for f in r["failed"]]
    flows = sorted({n for r in results if r["suite"] != "layout" for n in r["names"] if not n.startswith("no ")})
    review = sorted({x for r in results if r["suite"] == "layout" and r["detail"] for x in r["detail"]["needs_review"]})
    evidence("P14", "browser", {"browsers": browsers, "layout": {"screens": 9, "modes": 2, "widths_px": [320, 360, 390, 640, 768, 1280, 1440], "axe_undecided_rules": review}, "interactions": flows, "failed": failed,
                                "limits": "headless desktop engines; no phone, no screen reader", "verdict": "FAIL" if failed else "PASS"}, started)
    for b, r in browsers.items():
        print(f"browser: {b} {r['version']}: {r['passed']} checks passed, {r['failed']} failed")
    for f in failed:
        print(f"  {f['browser']} {f['suite']}: {f['name']}: {f['why']}", file=sys.stderr)
    if failed:
        raise BfError(f"{len(failed)} browser checks failed")


# ---- Audit ----

def web_audit() -> None:
    started = time.time()
    guard(need_mem=2 << 30)
    install()
    with Site() as site:
        threading.Thread(target=site.serve_forever, daemon=True).start()
        r = json.loads(run(["node", WEB / "tests/audit.mjs", json.dumps({"url": site.url, "runs": 5})], capture=True, timeout=580, cwd=WEB).stdout)
        site.shutdown()
    pages = {(p["page"], p["form"]): p["median"] for p in r["lighthouse"]}
    desktop, phone = r["playback"]
    interaction = max(p["interaction_ms"]["p98"] for p in r["playback"])
    checks = [
        ("performance score, desktop median", min(m["performance"] for (_, f), m in pages.items() if f == "desktop"), ">=", 95),
        ("performance score, mobile median", min(m["performance"] for (_, f), m in pages.items() if f == "mobile"), ">=", 90),
        ("accessibility score", min(m["accessibility"] for m in pages.values()), ">=", 100),
        ("largest contentful paint, ms", max(m["lcp_ms"] for m in pages.values()), "<=", 2500),
        ("cumulative layout shift", max(m["cls"] for m in pages.values()), "<=", 0.1),
        ("interaction to next paint while playing, ms", interaction, "<=", 200),
        ("frame time p95 on a desktop, ms", desktop["frame_ms"]["p95"], "<=", 16.8),
        ("frames per second, processor slowed four times", phone["frames_per_s"], ">=", 30),
        ("view age p95, ms", max(p["view_age_p95_ms"] for p in r["playback"]), "<=", 250),
    ]
    rows = [{"target": name, "measured": value, "bound": f"{op} {bound}", "met": value >= bound if op == ">=" else value <= bound} for name, value, op, bound in checks]
    ok = all(row["met"] for row in rows)
    evidence("P14", "audit", {"targets": rows, **r, "limits": "headless Chromium with software rendering on the development laptop; mobile is simulated by throttling; no field data; the interaction value is the 98th percentile of one scripted run",
                              "verdict": "PASS" if ok else "FAIL"}, started)
    for row in rows:
        print(f"audit: {row['target']}: {row['measured']} ({row['bound']}) {'met' if row['met'] else 'MISSED'}")
    if not ok:
        raise BfError("the page misses a target")
