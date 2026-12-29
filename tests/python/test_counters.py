import shutil
import sys
from pathlib import Path

import pytest

from bflib import counters
from bflib.common import BfError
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
