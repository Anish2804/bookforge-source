import json
import os
import signal
import subprocess
import sys
import textwrap
import time
import types

import numpy as np
import pytest

from bflib.common import ROOT, BfError
from forge import model, search


def test_cached_result_is_never_a_second_trial(tmp_path):
    j = search.Journal(tmp_path / "j.jsonl")
    calls = []
    work = lambda: calls.append(1) or {"n": len(calls)}
    key = lambda **k: search.Journal.key(**({"trial": 0, "binary": "a"} | k))
    assert j.get(key(), work) == j.get(key(), work) == {"n": 1}
    assert j.get(key(trial=1), work) == {"n": 2}  # a new trial must execute
    assert j.get(key(binary="b"), work) == {"n": 3}  # a rebuilt binary must execute
    assert (j.runs, j.hits) == (3, 1)


def test_torn_record_is_discarded_and_rerun(tmp_path):
    path = tmp_path / "j.jsonl"
    j = search.Journal(path)
    j.get("k1", lambda: {"v": 1})
    j.get("k2", lambda: {"v": 2})
    path.write_bytes(path.read_bytes()[:-9])
    again = search.Journal(path)
    assert again.done == {"k1": {"v": 1}}
    again.get("k2", lambda: {"v": 2})
    assert search.Journal(path).done == {"k1": {"v": 1}, "k2": {"v": 2}}


def test_killed_worker_resumes_without_repeating_completed_work(tmp_path):
    script = textwrap.dedent(f"""
        import sys, time; sys.path[:0] = [{str(ROOT)!r}, {str(ROOT / 'tools')!r}]
        from pathlib import Path
        from forge.search import Journal
        j = Journal(Path({str(tmp_path / 'j.jsonl')!r}))
        for i in range(40):
            j.get(str(i), lambda: time.sleep(0.02) or {{"i": i}})
        print(j.runs, j.hits)
    """)
    victim = subprocess.Popen([sys.executable, "-c", script], stdout=subprocess.PIPE)
    deadline = time.time() + 20
    while time.time() < deadline and not ((p := tmp_path / "j.jsonl").exists() and p.read_bytes().count(b"\n") >= 5):
        time.sleep(0.01)
    os.kill(victim.pid, signal.SIGKILL)
    victim.communicate()
    done = (tmp_path / "j.jsonl").read_bytes().count(b"\n")
    assert 5 <= done < 40
    runs, hits = map(int, subprocess.run([sys.executable, "-c", script], capture_output=True, text=True, check=True).stdout.split())
    assert hits == done and runs == 40 - done
    keys = [json.loads(line)["key"] for line in (tmp_path / "j.jsonl").read_text().splitlines()]
    assert sorted(keys, key=int) == [str(i) for i in range(40)]


def test_search_stages_refuse_the_wrong_split():
    with pytest.raises(BfError):
        search.train("holdout")
    with pytest.raises(BfError):
        search.race("holdout", resume=True)


def test_nonnegative_fit_recovers_known_costs():
    rng = np.random.default_rng(1)
    a = np.column_stack([np.ones(200), rng.uniform(1, 50, 200), rng.uniform(1, 50, 200)])
    c = model.fit(a, a @ np.array([10.0, 2.0, 0.0]))
    assert np.allclose(c, [10, 2, 0], atol=1e-3)


def test_ties_go_to_the_smaller_book():
    noisy = lambda base: [{"ns_per_event": [base * f]} for f in (1.0, 1.05, 0.97, 1.02, 0.99)]
    shuffled = [{"ns_per_event": [100 * f]} for f in (1.04, 0.98, 1.03, 0.97, 1.01)]
    d = search._decide({"L001": noisy(100), "L002": shuffled, "L003": noisy(150)}, search.time_of, {"L001": 9, "L002": 5, "L003": 1}.get)
    assert d["winner"] == "L002" and "L003" not in d["tied"]


def _bare_racer():
    racer = search.Racer.__new__(search.Racer)
    racer.drift, racer.unsettled = {}, []
    racer.journal = types.SimpleNamespace(runs=0)
    return racer


def test_a_drifting_stage_is_measured_again_and_reported():
    racer, offsets = _bare_racer(), []

    def measure(offset):
        offsets.append(offset)
        racer.journal.runs += 1
        racer.drift["final/balanced"] = [30.0, 40.0] if len(offsets) == 1 else [30.0, 31.0]
        return len(offsets)

    assert racer.settled("final", "balanced", measure) == 2
    assert offsets == [0, 100]
    assert racer.drift_report(15)["discarded_attempts"] == [{"stage": "final/balanced", "attempt": 1, "b2_spread_percent": 33.3}]


def test_a_race_that_never_settles_fails():
    racer, offsets = _bare_racer(), []

    def measure(offset):
        offsets.append(offset)
        racer.journal.runs += 1
        racer.drift["final/balanced"] = [30.0, 40.0]

    with pytest.raises(BfError, match="never settled"):
        racer.settled("final", "balanced", measure)
    assert offsets == [0, 100, 200]


def test_replayed_attempts_do_not_use_up_the_limit():
    racer, offsets = _bare_racer(), []

    def measure(offset):
        offsets.append(offset)
        racer.journal.runs += offset >= 300  # the first three come from an interrupted race
        racer.drift["final/balanced"] = [30.0, 40.0 if offset < 300 else 30.5]

    racer.settled("final", "balanced", measure)
    assert offsets == [0, 100, 200, 300] and len(racer.unsettled) == 3
