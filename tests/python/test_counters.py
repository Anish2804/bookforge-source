import json
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from bflib import counters
from bflib.common import ROOT, BfError
from bflib.data import generate

FAKE = (sys.executable, str(Path(__file__).with_name("fake_perf.py")))
needs_program = pytest.mark.skipif(not counters.PROGRAM.is_file(), reason="built by tools/bf bench counters")


@needs_program
@pytest.mark.parametrize("book", ["B2", "L023", "L167", "L239", "L455"])
def test_only_the_mutations_are_counted_and_divided_by_their_number(book):
    trace, _ = generate("balanced", 73, 10_000)
    per_event, command = counters.count(book, trace, ["cycles", "instructions"], 0, FAKE, ())
    assert per_event["cycles"] == 100 and per_event["instructions"] == 200 and per_event["ns"] > 0
    assert str(Path.home()) not in command


@needs_program
def test_shared_counters_and_missing_events_are_not_turned_into_numbers(monkeypatch):
    trace, _ = generate("balanced", 73, 10_000)
    monkeypatch.setenv("FAKE_MISSING", "LLC-loads")
    assert counters.count("B2", trace, ["cycles", "LLC-loads"], 0, FAKE, ())[0]["LLC-loads"] is None
    monkeypatch.setenv("FAKE_SHARE", "74.10")
    with pytest.raises(BfError, match="estimate"):
        counters.count("B2", trace, ["cycles"], 0, FAKE, ())


@needs_program
def test_without_a_counting_program_there_is_no_result(tmp_path):
    trace, _ = generate("balanced", 73, 10_000)
    with pytest.raises(BfError, match="perf does not listen"):
        counters.count("B2", trace, ["cycles"], 0, (shutil.which("sh"), "-c", 'while [ "$1" != -- ]; do shift; done; shift; exec "$@"', "sh"), ())


def test_output_that_is_not_a_count_is_refused():
    with pytest.raises(BfError, match="did not count"):
        counters.parse("<not counted>,,cycles,0,0.00,,", ["cycles"])
    with pytest.raises(BfError, match="nothing for"):
        counters.parse("12,,cycles,9,100.00,,", ["cycles", "branches"])


def test_the_verdict_needs_the_whole_interval():
    assert counters.decide({"ci95": [0.80, 0.90]}, 0.9) == "MET"
    assert counters.decide({"ci95": [0.85, 0.95]}, 0.9) == "INCONCLUSIVE"
    assert counters.decide({"ci95": [0.91, 0.95]}, 0.9) == "MISSED"


def test_only_perf_is_started_as_root(monkeypatch):
    assert counters.AS_ROOT == ("sudo", "-n", "/usr/bin/perf")
    user = counters.as_user()
    assert user[0] == "/usr/bin/setpriv" and "--no-new-privs" in user and not any(x.endswith("=0") for x in user)


def test_it_refuses_to_run_without_a_terminal(monkeypatch):
    monkeypatch.setattr(counters.subprocess, "run", lambda *_, **__: pytest.fail("sudo was called"))
    monkeypatch.setattr(sys, "stdin", open("/dev/null"))
    with pytest.raises(BfError, match="terminal"):
        counters._permission()


ENGINE_PROTOCOL = json.loads((ROOT / "configs/protocols/engine-counters-v1.json").read_text())


@pytest.mark.skipif(not counters.ENGINE.is_file(), reason="built by tools/bf build --preset release")
@pytest.mark.parametrize("book", ENGINE_PROTOCOL["books"])
@pytest.mark.parametrize("batch", ENGINE_PROTOCOL["batches"])
def test_the_engine_is_counted_per_message_whatever_a_datagram_holds(book, batch):
    trace, _ = generate("balanced", 73, 10_000)
    per_event, command = counters.count_engine(book, batch, trace, ["cycles", "instructions"], 0, FAKE, ())
    assert per_event["cycles"] == 100 and per_event["instructions"] == 200 and per_event["ns"] > 0
    assert f" count --book {book} --batch {batch} " in command and str(Path.home()) not in command


@pytest.mark.skipif(not counters.ENGINE.is_file(), reason="built by tools/bf build --preset release")
def test_counting_the_engine_needs_a_counting_program():
    trace, _ = generate("balanced", 73, 10_000)
    done = subprocess.run([counters.ENGINE, trace, "count", "--cpus", "0"], capture_output=True, text=True)
    assert done.returncode == 2 and "count needs --control and --ack" in done.stderr


def test_engine_ratios_pair_runs_of_the_same_block():
    base = {("engine", 1): 300, ("hand", 1): 400, ("engine", 16): 150, ("hand", 16): 160}
    passes = {"work": ["cycles"], "last level": ["cycles", "LLC-loads"]}
    rows = [{"block": b, "pass": name, "book": s[0], "batch": s[1], "per_event": {"cycles": c * (1 + b), "LLC-loads": None}} for b in range(3) for name in passes for s, c in base.items()]
    s = counters.summarize_engine(rows, ENGINE_PROTOCOL | {"passes": passes})
    assert s["cycles_engine_vs_hand"] == {"1": {"ratio": 0.75, "ci95": [0.75, 0.75], "n": 3}, "16": {"ratio": 0.9375, "ci95": [0.9375, 0.9375], "n": 3}}
    assert s["cycles_many_vs_one"]["engine"]["ratio"] == 0.5
    assert s["per_message"]["hand"]["16"] == {"cycles": 320, "LLC-loads": None}  # the median block, and no number for a missing event
