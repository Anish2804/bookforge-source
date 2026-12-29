"""P13: archives for the browser build, and proof that it computes what the native build computes.

The same commands go to bf_portable and to the WebAssembly module, and the answers must be equal byte
for byte. Real browsers then run the worker. Their timings describe a browser, never the native core.
"""

from __future__ import annotations

import gzip
import hashlib
import json
import os
import random
import re
import shutil
import signal
import struct
import subprocess
import tempfile
import threading
import time
from collections.abc import Callable
from concurrent.futures import ThreadPoolExecutor
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from forge import registry
from reference import oracle, random_trace

from .common import ARTIFACTS, BUILD, EXIT_USAGE, ROOT, BfError, evidence, guard, jobs, run
from .data import workload_args
from .recovery import EVENTS, SCENARIOS, arguments, traces
from .testing import build, ctest

NATIVE = BUILD / "release/bf_portable"
DIST = BUILD / "wasm/wasm"
MODULES = ("bookforge.wasm", "bookforge.mjs", "archive.mjs", "runtime.mjs", "worker.mjs", "client.mjs")
SEEDS = 100
FIRST_VIEW_BUDGET = 5 << 20
BROWSERS = {
    "chromium": ("chromium_headless_shell-*/*/chrome-headless-shell", ["--no-sandbox", "--disable-gpu", "--user-data-dir={profile}"]),
    "firefox": ("firefox-*/firefox/firefox", ["--headless", "--no-remote", "--profile", "{profile}"]),
    "webkit": ("webkit-*/pw_run.sh", ["--headless"]),
}


# ---- Archives ----

def pack(files: dict[str, bytes], output: Path) -> dict:
    """The container wasm/archive.mjs reads. Its header names every file with its SHA-256."""
    from .phases import source_digest

    about = json.loads(_ask(NATIVE, ["describe"], ROOT)[0])
    header = {"format": "bf.archive.v1", **{k: about[k] for k in ("api", "events", "journal")}, "source_digest": source_digest(), "synthetic": True,
              "files": [{"path": path, "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()} for path, data in files.items()]}
    text = json.dumps(header, separators=(",", ":")).encode()
    output.parent.mkdir(parents=True, exist_ok=True)
    partial = output.with_name(output.name + ".partial")
    partial.write_bytes(b"BFARCH01" + struct.pack("<I", len(text)) + hashlib.sha256(text).digest() + text + b"".join(files.values()))
    partial.replace(output)
    return header


def layouts() -> bytes:
    """Every registered layout with the kernel that runs it, or the reason a browser cannot."""
    rows = [{"id": x.id, "policy": x.policy, "kernel": None if x.browser_rejection else x.code_key, "unsupported": x.browser_rejection}
            for x in registry.enumerate_all()]
    native_only = [{"name": "scan_avx2", "unsupported": {"code": "NO_AVX2", "reason": "the vectorized occupancy scan uses AVX2 instructions"}}]
    return json.dumps({"layouts": rows, "native_only": native_only}, separators=(",", ":")).encode()


def export(output: Path, journal: Path | None, trace_files: list[Path]) -> dict:
    from .replay import demo

    build("release")
    journal = journal or demo()
    recorded = sorted(p for p in journal.iterdir() if p.suffix in (".bfj", ".bfc", ".bfi")) if journal.is_dir() else []
    if not any(p.suffix == ".bfj" for p in recorded):
        raise BfError(f"{journal} holds no recorded session", EXIT_USAGE)
    if missing := [str(p) for p in trace_files if not p.is_file()]:
        raise BfError(f"no such trace: {missing}", EXIT_USAGE)
    files = {f"journal/{p.name}": p.read_bytes() for p in recorded} | {f"traces/{p.name}": p.read_bytes() for p in trace_files}
    if len(files) != len(recorded) + len(trace_files):
        raise BfError("two traces have the same file name", EXIT_USAGE)
    header = pack(files | {"layouts.json": layouts()}, output)
    print(f"export: {output}, {len(header['files'])} files, {output.stat().st_size / 1e6:.2f} MB")
    return header


# ---- Parity ----

def _ask(program: Path, lines: list[str], cwd: Path) -> list[str]:
    argv = [program] if program == NATIVE else ["node", ROOT / "tests/wasm/harness.mjs", DIST]
    done = subprocess.run([str(a) for a in argv], input="".join(f"{x}\n" for x in lines), text=True, capture_output=True, cwd=cwd, timeout=300, check=False)
    answers = re.split(r"^\.\n", done.stdout, flags=re.M)[:-1]
    if done.returncode != 0 or len(answers) != len(lines):
        raise BfError(f"{program.name}: exit {done.returncode}, {len(answers)} answers to {len(lines)} commands\n{done.stderr[-1500:]}")
    return answers


def _hashes(directory: Path) -> str:
    return "".join(f"{hashlib.sha256(p.read_bytes()).hexdigest()} {p.name}\n" for p in sorted(directory.iterdir()))


def _compare(name: str, commands: list[str], cwd: Path, *, copied: tuple[str, ...] = (), written: tuple[str, ...] = ()) -> list[str]:
    """Runs the commands on both sides; `written` directories must also hold identical files."""
    native = _ask(NATIVE, commands, cwd)
    wasm = _ask(DIST, [*(f"+{f}" for f in copied), *commands, *(f"#{d}" for d in written)], cwd)[len(copied):]
    for command, a, b in zip([*commands, *written], [*native, *(_hashes(cwd / d) for d in written)], wasm, strict=True):
        if a != b:
            at = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
            raise BfError(f"{name}: `{command}` differs at byte {at}\n  native  {a[max(0, at - 60):at + 80]!r}\n  browser {b[max(0, at - 60):at + 80]!r}")
    return native


def _accepted(name: str, answers: list[str]) -> None:
    if bad := [a for a in answers if a.startswith('{"error"')]:
        raise BfError(f"{name}: {bad[0]}")


def _golden(cwd: Path) -> dict:
    names = []
    for trace in sorted((ROOT / "tests/golden/traces").glob("*.jsonl")):
        shutil.copy(trace, cwd)
        names.append(trace.name)
    answers = _compare("golden", [f"states trace={n} every=1" for n in names], cwd, copied=tuple(names))
    for name, answer in zip(names, answers, strict=True):
        if answer != (ROOT / "tests/golden/traces" / name).with_suffix(".expected").read_text():
            raise BfError(f"golden: {name} does not match the expected states")
    return {"golden_traces": len(names)}


def _random(cwd: Path, seeds: range) -> dict:
    texts = {f"r{seed}.jsonl": random_trace.to_jsonl(random_trace.generate(seed)) for seed in seeds}
    for name, text in texts.items():
        (cwd / name).write_text(text)
    answers = _compare("random traces", [f"states trace={n} every=1" for n in texts], cwd, copied=tuple(texts))
    for (name, text), answer in zip(texts.items(), answers, strict=True):
        if answer.splitlines() != list(oracle.replay(text.splitlines(), oracle.Config(), True)):
            raise BfError(f"{name}: both builds differ from the Python oracle")
    return {"random_traces": len(texts), "states": sum(len(a.splitlines()) for a in answers)}


def _workloads(cwd: Path) -> dict:
    """Generated files must be identical, so a trace made in the page can be repeated natively."""
    names = sorted(p.stem for p in (ROOT / "configs/workloads").glob("*.json"))
    (cwd / "w").mkdir()
    commands = [f"generate out=w/{n}-{seed}.bfev seed={seed} events=3000 {' '.join(workload_args(n))}" for n in names for seed in (1, 2) if n != "large_working_set" or seed == 1]
    # The module's file system starts empty, so the directory is made by copying a file into it.
    (cwd / "w/.made").write_bytes(b"")
    _accepted("workloads", _compare("workloads", commands, cwd, copied=("w/.made",), written=("w",)))
    return {"generated_files": len(commands)}


def _small(workload: str, live: int = 3000) -> str:
    """The workload's flow over a book small enough to audit all kernels completely."""
    small = {"live": live, "max_orders": 4096}
    if workload == "sparse_ids":
        small["id_stride"] = 1024  # a direct id table must still fit the 1 GiB a page may use
    args = dict(a.split("=") for a in workload_args(workload))
    if workload != "empty_transitions":
        args |= {k: str(v) for k, v in small.items()}
    return " ".join(f"{k}={v}" for k, v in args.items())


def _kernels(cwd: Path, workload: str, names: list[str]) -> dict:
    commands = [f"generate out=k.bfev seed=9 events=4000 {_small(workload)}", *(f"kernel name={n} trace=k.bfev" for n in names)]
    answers = _compare(f"kernels on {workload}", commands, cwd)
    _accepted(f"kernels on {workload}", answers)
    if len({json.loads(a)["outcomes_crc32"] for a in answers[1:]}) != 1:
        raise BfError(f"{workload}: kernels disagree on outcomes")
    # An empty book, its first orders, then the busy part of the trace.
    layouts_ = [n for n in names if n.startswith("cand_")]
    observed = [commands[0], *(f"memory name={n} trace=k.bfev at={at}" for n in layouts_ for at in (0, 4, 8, 1000, 3500, *([] if workload == "empty_transitions" else [6500])))]
    _accepted(f"memory on {workload}", _compare(f"memory on {workload}", observed, cwd))
    return {"kernel_runs": len(names), "memory_updates": len(observed) - 1}


def _views(cwd: Path, workload: str) -> dict:
    """What a page shows of a trace. The book must hold the state the reference export has."""
    events = 1503 if workload == "empty_transitions" else 1600
    rng = random.Random(workload)
    walk = [f"book trace=v.bfev at={at} depth=200 tape=50" for at in (0, events, *(rng.randrange(events) for _ in range(12)), 5)]
    commands = [f"generate out=v.bfev seed=3 events=1500 {_small(workload, live=100)}", "states trace=v.bfev every=1", "profile trace=v.bfev", *walk, "heatmap trace=v.bfev from=10 to=1500 columns=60 depth=30",
                "events trace=v.bfev from=1490 count=40", walk[1]]
    answers = _compare(f"views of {workload}", commands, cwd)
    _accepted(f"views of {workload}", answers)
    states = answers[1].splitlines()
    for command, answer in zip(commands, answers):
        if not command.startswith("book") or (at := (shown := json.loads(answer))["at"]) == 0:
            continue
        state = json.loads(states[at - 1])
        for side in ("bids", "asks"):
            expected = [(int(x["price"]), int(x["quantity"]), [(o[0], int(o[1])) for o in x["orders"]]) for x in state["book"][side]][:200]
            if [(x["price"], x["total"], [(o[0], o[1]) for o in x["orders"]]) for x in shown[side]] != expected:
                raise BfError(f"views of {workload}: the book at {at} is not the reference state")
    return {"trace_views": len(walk) + 4}


def _footprints(cwd: Path) -> dict:
    """The C++ memory model against the independent one in the registry."""
    profiles = [{"max_orders": o, "price_span": s, "id_span": i} for o, s, i in ((1, 1, 1), (256, 4096, 8192), (65536, 65536, 1 << 17), (65536, 1048576, 1 << 38), (4096, 63, 64), (524288, 65536, 1 << 41))]
    answers = _compare("footprints", [f"footprints max_orders={p['max_orders']} price_lo=1 price_hi={p['price_span']} id_hi={p['id_span']}" for p in profiles], cwd)
    _accepted("footprints", answers)
    supported = {x.code_key: x.cpp for x in registry.enumerate_all() if not x.browser_rejection}
    for p, answer in zip(profiles, answers, strict=True):
        shown = json.loads(answer)
        for key, cpp in supported.items():
            parts = registry.component_bytes(cpp, p)
            expected = None if max(parts.values()) >= registry.IMPOSSIBLE else list(parts.values())
            if shown[key] != expected:
                raise BfError(f"footprint of {key} for {p}: C++ says {shown[key]}, the registry {expected}")
    return {"footprints": len(profiles) * len(supported)}


def _check_decisions(name: str, answer: str) -> None:
    """The readiness rules, restated: which strategies may act on this state."""
    d = json.loads(answer)
    for s in d["strategies"]:
        used = [d["partitions"][i["partition"]] for i in s["inputs"]]
        ready = all(p["state"] == "READY" for p in used)
        fresh = all(d["at_ns"] - p["heard_ns"] <= 3_000_000 for p in used)
        aligned = len(used) < 2 or max(p["exchange_ns"] for p in used) - min(p["exchange_ns"] for p in used) <= 200_000
        complete = all(p["exchange_ns"] - i["window_ns"] >= p["history_from_ns"] for p, i in zip(used, s["inputs"]) if i["window_ns"])
        trading = all(p["trading"][i["instrument"]] for p, i in zip(used, s["inputs"]))
        for policy, refusal in s["refusal"].items():
            allowed = ready and trading and fresh and aligned and (complete or not policy.endswith("history")) and (not policy.startswith("global") or all(p["state"] == "READY" for p in d["partitions"]))
            if allowed != (refusal == "none"):
                raise BfError(f"{name}: at {d['position']} {s['name']} under {policy} is {refusal}, expected {'none' if allowed else 'a refusal'}")


def _scenario(cwd: Path, name: str) -> dict:
    """A recorded recovery run: report, journal bytes, then navigation through it."""
    files = []
    for i, path in enumerate(traces(1)):
        shutil.copy(path, cwd / f"t{i}.bfev")
        files.append(f"t{i}.bfev")
    faults = arguments(name, 1)[1].split()
    rng = random.Random(name)
    record = f"lab {' '.join(f'trace={f}' for f in files)} seed=1 journal=j {' '.join(f'fault={f}' for f in faults)}"
    _ask(NATIVE, [record], cwd)
    inputs = json.loads(_ask(NATIVE, ["open journal=j"], cwd)[0])["inputs"]
    shutil.rmtree(cwd / "j")
    # Equal answers can be equally wrong, so each step also names the position it must end at.
    walk: list[tuple[str, int | None]] = [("open journal=j", None), ("info", None), (f"inputs from={inputs // 2} count=50", None),
                                          ("step count=100000 until=change", None), ("state books=1", None), ("seek position=0", 0), ("step count=100000", inputs)]
    for _ in range(12):
        at = rng.randrange(inputs + 1)
        walk += [(f"seek position={at}", at), ("digest", at), ("decide", at), (f"input at={min(at, inputs - 1)}", None), ("step count=5", min(inputs, at + 5)), ("state books=1", None)]
    walk += [(f"seek time={rng.randrange(1_000_000, 20_000_000)}", None), ("digest", None), (f"seek position={inputs}", inputs), ("state books=1", inputs), ("digest", inputs), ("close", None)]
    answers = _compare(name, [record, *(c for c, _ in walk), "state"], cwd, copied=tuple(files), written=("j",))[1:]
    _accepted(name, answers[:-1])
    if '"nothing_open"' not in answers[-1]:
        raise BfError(f"{name}: a closed journal still answers")
    # Decisions are most interesting around a fault, so follow every change up to the last one.
    around = [json.loads(line)["position"] for line in answers[6].splitlines()[:-1]]
    follow = ["open journal=j", *(c for at in sorted({p + d for p in around for d in (-1, 0, 3) if 0 <= p + d <= inputs}) for c in (f"seek position={at}", "decide"))]
    decisions = _compare(f"{name} decisions", [record.replace("journal=j", "journal=k"), "open journal=k", *follow[1:]], cwd, copied=tuple(files))[2:]
    for command, answer in [*zip([c for c, _ in walk], answers), *zip(follow[1:], decisions)]:
        if command == "decide":
            _check_decisions(name, answer)
    for (command, position), answer in zip(walk, answers):
        if position is not None and json.loads(answer.splitlines()[-1])["position"] != position:
            raise BfError(f"{name}: `{command}` did not end at {position}")
    first, everything = answers[3].splitlines()[:-1], answers[6].splitlines()[:-1]
    if not first or first != everything[:len(first)] or len(first) == len(everything):
        raise BfError(f"{name}: stepping to the first change and stepping to the end disagree")
    return {"scenarios": 1, "states": 28, "decisions": 12 + (len(follow) - 1) // 2}


def _refusals(cwd: Path) -> dict:
    """Bad commands: the same words, and a session that still works afterwards."""
    (cwd / "bad.bfev").write_bytes(b"BFEV0001" + bytes(100))
    commands = ["", "nonsense", "kernel name=none trace=bad.bfev", "states", "states trace=absent.bfev", "states trace=bad.bfev", "states trace=bad.bfev every=2", "generate out=x seed=1 events=0",
                "generate out=x seed=-1 events=5", "generate out=x seed=1 seed=2 events=5", "generate out=x seed=1 events=5 nope=1", "open journal=absent", "open", "seek position=1", "inputs from=0", "step",
                "decide", "input at=0", "memory name=B2 trace=bad.bfev at=0", "memory name=none trace=bad.bfev at=0", "book trace=bad.bfev at=0", "heatmap trace=absent.bfev from=0 to=1", "footprints max_orders=0 price_lo=1 price_hi=2 id_hi=3",
                "footprints max_orders=1 price_lo=2 price_hi=1 id_hi=3", "profile trace=absent.bfev", "events trace=bad.bfev from=0", "state extra=1", "state books", "lab", "lab trace=bad.bfev"]
    answers = _compare("refusals", [*commands, "describe extra=1"], cwd, copied=("bad.bfev",))
    if accepted := [c for c, a in zip(commands, answers) if not a.startswith('{"error"')]:
        raise BfError(f"accepted without an error: {accepted}")
    return {"refusals": len(answers)}


def _parity() -> dict:
    described = [json.loads(_ask(p, ["describe"], ROOT)[0]) for p in (NATIVE, DIST)]
    if [d.pop("address_bits") for d in described] != [64, 32] or described[0] != described[1]:
        raise BfError("the two builds describe themselves differently")
    kernels = described[0]["kernels"]
    supported = {x.code_key for x in registry.enumerate_all() if not x.browser_rejection}
    if set(kernels) != supported | {"B0", "B2"}:
        raise BfError(f"kernels and registry disagree: {sorted(set(kernels) ^ (supported | {'B0', 'B2'}))[:5]}")
    traces(1)  # generated once, before the scenarios share them
    work: list[tuple[Callable[..., dict], tuple]] = [(_golden, ()), (_workloads, ()), (_refusals, ()), (_footprints, ())]
    work += [(_random, (range(i, min(i + 25, SEEDS + 1)),)) for i in range(1, SEEDS + 1, 25)]
    work += [(_kernels, (w, kernels)) for w in ("balanced", "distant", "sparse_ids", "replace_heavy", "empty_transitions")]
    work += [(_views, (w,)) for w in ("balanced", "distant", "replace_heavy", "execution_heavy", "empty_transitions")]
    work += [(_scenario, (name,)) for name in SCENARIOS]
    total: dict[str, int] = {}
    with tempfile.TemporaryDirectory(dir=ARTIFACTS) as tmp, ThreadPoolExecutor(jobs()) as pool:
        def one(item: tuple[int, tuple[Callable[..., dict], tuple]]) -> dict:
            index, (check, args) = item
            cwd = Path(tmp) / str(index)
            cwd.mkdir()
            return check(cwd, *args)

        for counts in pool.map(one, enumerate(work)):
            for key, n in counts.items():
                total[key] = total.get(key, 0) + n
    return total | {"kernels": len(kernels)}


# ---- Browsers ----

class _Site:
    """Serves the built files to one browser over loopback and counts what it sends."""

    def __init__(self, archive: Path, large: Path, plan: dict):
        types = {".mjs": "text/javascript", ".html": "text/html; charset=utf-8", ".wasm": "application/wasm"}
        pages = {f"/{n}": DIST / n for n in MODULES} | {"/": ROOT / "tests/wasm/page.html", "/page.mjs": ROOT / "tests/wasm/page.mjs", "/archive": archive, "/large": large}
        packed = {url: (gzip.compress(p.read_bytes(), 9, mtime=0), types.get(p.suffix, "application/octet-stream")) for url, p in pages.items()}
        packed["/plan"] = (gzip.compress(json.dumps(plan).encode()), "application/json")
        self.sent: dict[str, int] = {}
        self.result: dict | None = None
        self.done = threading.Event()
        site = self

        class Handler(BaseHTTPRequestHandler):
            def do_GET(self) -> None:
                body, kind = packed.get(self.path, (None, None))
                self.send_response(200 if body is not None else 404)
                body = body if body is not None else gzip.compress(b"")
                self.send_header("Content-Type", kind or "text/plain")
                self.send_header("Content-Encoding", "gzip")
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Content-Security-Policy", "default-src 'none'; script-src 'self' 'wasm-unsafe-eval'; worker-src 'self'; connect-src 'self'")
                self.end_headers()
                self.wfile.write(body)
                site.sent.setdefault(self.path, len(body))

            def do_POST(self) -> None:
                site.result = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
                self.send_response(204)
                self.end_headers()
                site.done.set()

            def log_message(self, *_: object) -> None:
                pass

        self.server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.url = f"http://127.0.0.1:{self.server.server_port}/"

    def __enter__(self) -> _Site:
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        return self

    def __exit__(self, *_: object) -> None:
        self.server.shutdown()
        self.server.server_close()


def _visit(name: str, archive: Path, large: Path, plan: dict, expected: list[str]) -> dict:
    pattern, options = BROWSERS[name]
    cache = Path(os.environ.get("PLAYWRIGHT_BROWSERS_PATH", Path.home() / ".cache/ms-playwright"))
    program = next(iter(sorted(cache.glob(pattern), reverse=True)), None)
    if program is None:
        return {"browser": name, "status": "NOT_INSTALLED"}
    with tempfile.TemporaryDirectory(dir=ARTIFACTS, ignore_cleanup_errors=True) as profile, _Site(archive, large, plan) as site, open(ARTIFACTS / f"browser-{name}.log", "w") as log:
        browser = subprocess.Popen([str(program), *(o.format(profile=profile) for o in options), site.url], stdout=log, stderr=log, start_new_session=True)
        try:
            finished = site.done.wait(90)
        finally:
            os.killpg(browser.pid, signal.SIGTERM)
            try:
                browser.wait(10)
            except subprocess.TimeoutExpired:
                os.killpg(browser.pid, signal.SIGKILL)
                browser.wait()
    if not finished or site.result is None:
        raise BfError(f"{name}: no result within 90 s; it requested {sorted(site.sent)}; see {log.name}")
    r = site.result
    if "failure" in r:
        raise BfError(f"{name}: {r['failure']}")
    if failed := [k for k, ok in r["checks"].items() if not ok]:
        raise BfError(f"{name}: {failed}")
    if [a.removesuffix("\n") for a in r["answers"]] != [a.removesuffix("\n") for a in expected]:
        raise BfError(f"{name}: the worker's answers differ from the native ones")
    runs = [{"kernel": k["kernel"], "ns_per_event": round(sorted(k["pass_ns"])[len(k["pass_ns"]) // 2] / k["measured"], 1)} for k in r["kernels"]]
    return {"browser": name, "status": "PASS", "agent": r["agent"], "checks": len(r["checks"]), "answers_equal_native": len(expected), "timer_resolution_ms": r["timer_resolution_ms"],
            "transferred_bytes": dict(sorted(site.sent.items())), "latency_ms": r["latency_ms"], "browser_kernel_median_of_5_passes": runs}


def _browsers(archive: Path, journal: Path, large: Path, large_journal: Path) -> list[dict]:
    rng = random.Random(13)
    inputs, many = (json.loads(_ask(NATIVE, [f"open journal={j}"], ROOT)[0])["inputs"] for j in (journal, large_journal))
    commands = [c for _ in range(20) for c in (f"seek position={rng.randrange(inputs + 1)}", "digest", "step count=3", "state books=1")]
    expected = _ask(NATIVE, [f"open journal={journal}", *commands], ROOT)[1:]
    plan = {"inputs": inputs, "first_position": inputs // 2, "positions": [rng.randrange(inputs + 1) for _ in range(500)],
            "large": {"inputs": many, "positions": [rng.randrange(many + 1) for _ in range(500)]}, "workload": _small("balanced"),
            "commands": commands, "kernels": ["B0", "B2", "cand_OpenIds_SortedPrices_LinkedQueue_JoinedRecords", "cand_PagedIds_BitmapScan_LinkedQueue_SplitRecords"]}
    return [_visit(name, archive, large, plan, expected) for name in BROWSERS]


def wasm_parity() -> dict:
    started = time.time()
    guard(need_disk=1 << 30, need_mem=1 << 30)
    ARTIFACTS.mkdir(parents=True, exist_ok=True)
    build("release")
    unit = ctest("wasm", "^unit_")
    parity = _parity()
    print(f"parity: {parity}")
    with tempfile.TemporaryDirectory(dir=ARTIFACTS) as tmp:
        from .replay import demo

        small, archive = Path(tmp) / "journal", Path(tmp) / "small.bfa"
        run([BUILD / "release/bf_recoverylab", *traces(1), *arguments("both-lines-lose", 1)[0], "--journal", small], capture=True)
        run([BUILD / "release/bf_timetravel", "checkpoint", small, "--every", "2000"], capture=True)
        export(archive, small, [])
        done = subprocess.run(["node", "--test", str(ROOT / "tests/wasm/archive.test.mjs")], env=os.environ | {"BF_WASM": str(DIST), "BF_ARCHIVE": str(archive)},
                              capture_output=True, text=True, timeout=300, check=False)
        found = re.search(r"^\S+ pass (\d+)$", done.stdout, flags=re.M)
        if done.returncode != 0 or not found or int(found[1]) == 0:
            raise BfError("archive tests:\n" + done.stdout[-4000:])
        print(f"archive and handshake: {found[1]} tests passed")
        export(burst := Path(tmp) / "burst.bfa", None, [])
        browsers = _browsers(archive, small, burst, demo())
    sizes = {n: {"bytes": (DIST / n).stat().st_size, "gzip": len(gzip.compress((DIST / n).read_bytes(), 9, mtime=0))} for n in MODULES}
    for b in browsers:
        if b["status"] != "PASS":
            print(f"{b['browser']}: {b['status']}")
            continue
        m = b["latency_ms"]
        moved = sum(n for url, n in b["transferred_bytes"].items() if url not in ("/plan", "/page.mjs", "/large"))
        b["first_view_bytes"], b["first_view_target_met"] = moved, moved <= FIRST_VIEW_BUDGET
        print(f"{b['browser']}: {b['checks']} checks, {b['answers_equal_native']} answers equal native; first state after {m['start_to_first_state']:.0f} ms and {moved / 1e6:.2f} MB; "
              f"round trip p99 {m['round_trip']['p99']:.2f} ms, burst seek p50 {m['large_seek']['p50']:.1f} p99 {m['large_seek']['p99']:.1f} ms, longest page pause {m['longest_page_pause_while_worker_busy']:.1f} ms")
    if not any(b["status"] == "PASS" for b in browsers):
        raise BfError("no browser is installed, so the worker was not tested")
    total = sum(s["gzip"] for s in sizes.values())
    report = {"unit_tests_as_wasm": unit, "parity": parity, "archive_tests": int(found[1]), "sizes": sizes, "module_gzip_bytes": total, "browsers": browsers,
              "note": "browser timings come from one laptop over loopback and say nothing about native latency"}
    evidence("P13", "wasm-parity", report, started)
    print(f"modules: {total} bytes with gzip")
    return report
