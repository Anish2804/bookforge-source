"""P10: journal durability under crashes and faults, and seeks checked against full replay."""

from __future__ import annotations

import json
import random
import shutil
import signal
import subprocess
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from reference import journal

from .common import ARTIFACTS, BUILD, EXIT_USAGE, BfError, evidence, guard, jobs, run
from .recovery import SCENARIOS, arguments, traces
from .testing import build, ctest

TOOL = BUILD / "release/bf_timetravel"
WRITER = BUILD / "release/tests/journal_writer"
CHECKED = ("both-lines-lose", "server-silent", "conflict-on-slow-line", "outage-beyond-window", "restart-with-old-packets", "snapshot-damaged")


def _tool(*args: object, text: str | None = None) -> dict | list[dict]:
    done = subprocess.run([str(TOOL), *map(str, args)], input=text, text=True, capture_output=True, timeout=300, check=False)
    if done.returncode != 0:
        raise BfError(f"bf_timetravel {args[0]}: {done.stdout[-300:]}{done.stderr[-300:]}")
    lines = [json.loads(line) for line in done.stdout.splitlines()]
    return lines if text is not None else lines[0]


def _expected(n: int) -> tuple:
    return n, "datagram", 0, n % 2, n * 10, n, bytes([n % 256]) * (n * 7 % 200)


def _check_contents(directory: Path, at_least: int) -> int:
    records = journal.read(directory)
    for r in records:
        if (r.ordinal, r.kind, r.partition, r.line, r.at_ns, r.attempt, r.data) != _expected(r.ordinal):
            raise BfError(f"{directory}: input {r.ordinal} was altered")
    seen = _tool("info", directory)["inputs"]
    if seen != len(records) or seen < at_least:
        raise BfError(f"{directory}: {at_least} inputs were acknowledged, C++ reads {seen}, Python reads {len(records)}")
    return seen


def _kill_loop(job: tuple[int, Path, tuple[str, ...]]) -> dict:
    """Kills the writer without warning, checks what it had acknowledged, resumes, repeats."""
    seed, root, how = job
    rng, directory = random.Random(f"{seed}{how}"), root / f"killed-{seed}{''.join(how)}"
    acknowledged = kills = torn = 0
    for attempt in range(12):
        resume = ["--resume"] if (directory / "segment-00000000.bfj").exists() else []
        p = subprocess.Popen([str(WRITER), str(directory), "100000000", str(rng.randrange(1, 40)), *resume, *how], stdout=subprocess.PIPE, text=True)
        time.sleep(rng.uniform(0.005, 0.15))
        p.send_signal(signal.SIGKILL)
        out, _ = p.communicate()
        kills += 1
        acks = [int(line.split()[1]) for line in out.splitlines(keepends=True) if line.startswith("ack ") and line.endswith("\n")]
        acknowledged = max([acknowledged, *acks])
        if (directory / "segment-00000000.bfj").exists():
            _check_contents(directory, acknowledged)
            torn += _tool("info", directory)["interrupted_tail_bytes"] > 0
    return {"writer": "background" if how else "direct", "kills": kills, "acknowledged": acknowledged, "runs_ending_in_a_torn_record": torn}


def _full_disk(root: Path, *how: str) -> dict:
    """A file size limit makes write() fail part way, as a full disk does. Nothing real is filled."""
    directory = root / f"full{''.join(how)}"
    done = subprocess.run([str(WRITER), str(directory), "5000", "7", "--file-limit", "9000", *how], capture_output=True, text=True, check=False)
    acks = [int(line.split()[1]) for line in done.stdout.splitlines() if line.startswith("ack ")]
    if done.returncode != 3 or "cannot append" not in done.stderr or not acks:
        raise BfError(f"the full disk was not reported: exit {done.returncode}, {done.stderr!r}")
    kept = _check_contents(directory, acks[-1])
    run([WRITER, directory, "5000", "7", "--resume", *how], capture=True, timeout=30)  # space is back
    return {"error": done.stderr.strip(), "acknowledged": acks[-1], "readable": kept, "after_resume": _check_contents(directory, 5000)}


def journal_faults() -> dict:
    started = time.time()
    unit = ctest("debug", "^unit_replay$")
    build("release")
    ARTIFACTS.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ARTIFACTS) as tmp:
        root = Path(tmp)
        with ThreadPoolExecutor(jobs()) as pool:
            killed = list(pool.map(_kill_loop, [(s, root, how) for how in ((), ("--background",)) for s in range(8)]))
        disk = {"direct": _full_disk(root), "background": _full_disk(root, "--background")}
        lossless = run([WRITER, root / "lossless", "20000", "1000"], capture=True, timeout=30).stdout.splitlines()[-1]
        sampled = run([WRITER, root / "sampled", "2000", "1000", "--sampled"], capture=True, timeout=30).stdout.splitlines()[-1]
        _check_contents(root / "lossless", 20000)
        refused = subprocess.run([str(TOOL), "info", str(root / "sampled")], capture_output=True, text=True, check=False)
    if " dropped 0 " not in lossless or " dropped 0 " in sampled or "sampled journal" not in refused.stderr:
        raise BfError(f"capture modes: {lossless!r} {sampled!r} {refused.stderr!r}")
    kills = sum(k["kills"] for k in killed)
    if not all(any(k["acknowledged"] for k in killed if k["writer"] == w) for w in ("direct", "background")):
        raise BfError("no writer lived long enough to commit")
    report = {"unit": unit, "kills": kills, "kill_runs": killed, "full_disk": disk, "lossless": lossless, "sampled": sampled}
    evidence("P10", "journal-faults", report, started)
    print(f"journal-faults: {kills} kills, {sum(k['acknowledged'] for k in killed)} acknowledged inputs all intact, full disk: {disk['direct']['error']}")
    return report


def _against_live(name: str, seed: int, root: Path) -> dict:
    """Records a run, then compares the journal with the lab's own log and replayed states with the live ones."""
    log, directory = root / f"{name}.jsonl", root / name
    run([BUILD / "release/bf_recoverylab", *traces(seed), *arguments(name, seed)[0], "--log", log, "--journal", directory], capture=True)
    rows = [json.loads(line) for line in log.open() if line[:7] != '{"k":"m']
    sent = [({"d": "datagram", "r": "retransmit", "s": "snapshot"}[r["k"]], r["p"], r["t"], r["x"]) for r in rows if r["k"] in "drs"]
    kept = [(r.kind, r.partition, r.at_ns, r.data.hex()) for r in journal.read(directory) if r.kind in ("datagram", "retransmit", "snapshot")]
    if sent != kept:
        raise BfError(f"{name}: the journal does not hold the inputs the engine received")
    _tool("checkpoint", directory, "--every", 1500)
    live = [r for r in rows if r["k"] == "e"]
    chosen = random.Random(seed).sample(live, 150)
    replayed = _tool("states", directory, text="".join(f"{r['position']}\n" for r in chosen))
    for r, s in zip(chosen, replayed, strict=True):
        p, q = s["partitions"]
        if r["next"] != [p["next"], q["next"]] or r["top"] != [i["top"] for i in (*p["instruments"], *q["instruments"])]:
            raise BfError(f"{name}: position {r['position']} replays differently from the live run")
    seeks = _tool("verify-seeks", directory, "--count", 100, "--seed", seed)
    log.unlink()
    return {"scenario": name, "inputs": len(rows), "live_states_compared": len(chosen), "seeks": seeks}


def _controls(directory: Path) -> dict:
    """Drives the shell as a person would: jump, step back and forth, play, interrupt, continue."""
    p = subprocess.Popen([str(TOOL), "shell", str(directory)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

    def ask(command: str) -> dict:
        p.stdin.write(command + "\n")
        p.stdin.flush()
        while True:  # transitions are printed on the way
            if "partitions" in (reply := json.loads(p.stdout.readline())):
                return reply

    json.loads(p.stdout.readline())
    here = ask("seek 5000")
    back = ask("back 700")
    again = ask("step 700")
    p.stdin.write("play 1\n")  # a hundredth of recorded speed
    p.stdin.flush()
    time.sleep(0.5)
    p.stdin.write("pause\n")
    p.stdin.flush()
    played = json.loads(next(line for line in p.stdout if "partitions" in line))
    paused = json.loads(next(line for line in p.stdout if "partitions" in line))
    resumed = ask("play 100000")
    p.communicate("quit\n", timeout=10)
    virtual_ms = (played["at_ns"] - again["at_ns"]) / 1e6
    ok = back["position"] == 4300 and again == here and played == paused and 5000 < played["position"] < resumed["position"] and 2 < virtual_ms < 6
    if not ok or p.returncode != 0:
        raise BfError(f"shell controls: {[x['position'] for x in (here, back, again, played, paused, resumed)]}, {virtual_ms:.2f} ms played")
    return {"played_ms_of_recording_in_half_a_second_at_1_percent": round(virtual_ms, 2), "paused_at": paused["position"], "resumed_to": resumed["position"]}


def record_burst(directory: Path) -> dict:
    """The 100,000-event demonstration: three instruments, bursts at ten times the normal rate, six faults."""
    from .data import generate

    guard(need_disk=200 << 20)
    traces = [generate("burst", 900 + i, 31_334, "lab")[0] for i in range(3)]
    faults = ["lose:0:ab:9000:3", "lose:1:ab:7000:40", "bogus:0:b:22000", "mute:0:ab:70000000:78000000", "lose:0:a:52000:200", "badsnap:0:crc:1"]
    out = run([BUILD / "release/bf_recoverylab", *traces, "--seed", "7", "--burst", "30", *(x for f in faults for x in ("--fault", f)), "--journal", directory], capture=True).stdout
    r = json.loads(out)
    events = sum(p["next"] - 1 for p in r["partitions"])
    if events < 100_000 or not all(p["state_matches_truth"] and p["state"] == "STOPPED" for p in r["partitions"]):
        raise BfError(f"burst: {events} events, {[(p['state'], p['state_matches_truth']) for p in r['partitions']]}")
    return {"events": events, "faults": faults, "transitions": sum(len(p["transitions"]) for p in r["partitions"])}


def verify_seeks(count: int = 1000) -> dict:
    started = time.time()
    build("release")
    ARTIFACTS.mkdir(parents=True, exist_ok=True)
    traces(1)  # generated once, before the scenarios share them
    with tempfile.TemporaryDirectory(dir=ARTIFACTS) as tmp:
        root = Path(tmp)
        with ThreadPoolExecutor(jobs()) as pool:
            live = list(pool.map(lambda name: _against_live(name, 1, root), CHECKED))
        burst = record_burst(root / "burst")
        intervals = []
        for every in (8000, 2000, 500):  # fewer inputs between checkpoints: more bytes, shorter seeks
            for old in (*(root / "burst").glob("*.bfc"), *(root / "burst").glob("index.bfi")):
                old.unlink()
            info = _tool("checkpoint", root / "burst", "--every", every)
            checked = _tool("verify-seeks", root / "burst", "--count", count if every == 2000 else 200, "--seed", every)
            intervals.append({"every": every, "journal_bytes": info["bytes"], "inputs": info["inputs"], **checked})
        controls = _controls(root / "burst")
        shutil.copytree(root / "both-lines-lose", root / "copy")
        same = _tool("compare", root / "both-lines-lose", root / "copy")
        other = _tool("compare", root / "both-lines-lose", root / "server-silent")
    if same["first_different_input"] is not None or other["first_different_input"] is None or not all(p["books_equal"] for p in other["final"]):
        raise BfError(f"compare: {same} {other}")
    main = next(i for i in intervals if i["every"] == 2000)
    if main["inside_a_gap"] < count // 4:
        raise BfError(f"only {main['inside_a_gap']} seeks landed inside a gap")
    report = {"burst": burst, "intervals": intervals, "live": live, "controls": controls, "compare": {"same_run": same, "different_repairs": other}}
    evidence("P10", "verify-seeks", report, started)
    print(f"live runs: {len(live)} scenarios, {sum(x['live_states_compared'] for x in live)} states equal to the original run")
    for i in intervals:
        print(f"burst, checkpoint every {i['every']:>5}: {i['seeks']} seeks match ({i['inside_a_gap']} inside a gap), p50 {i['seek_ns']['p50'] / 1e6:.2f} ms, "
              f"p99 {i['seek_ns']['p99'] / 1e6:.2f} ms, checkpoints {i['checkpoint_bytes'] / 1e6:.1f} MB beside a {i['journal_bytes'] / 1e6:.1f} MB journal")
    return report


def demo() -> Path:
    """Records the burst session where `replay shell` finds it."""
    directory = ARTIFACTS / "burst"
    if not directory.exists():
        build("release")
        partial = ARTIFACTS / "burst.partial"
        shutil.rmtree(partial, ignore_errors=True)
        record_burst(partial)
        _tool("checkpoint", partial, "--every", 2000)
        partial.rename(directory)
    return directory


def travel(action: str, journals: list[str]) -> int:
    """Hands the terminal to the C++ tool."""
    if len(journals) != 2 if action == "compare" else len(journals) > 1:
        raise BfError(f"replay {action} takes {'two journals' if action == 'compare' else 'one journal'}", EXIT_USAGE)
    return subprocess.run([str(TOOL), action, *(journals or [str(demo())])], check=False).returncode
