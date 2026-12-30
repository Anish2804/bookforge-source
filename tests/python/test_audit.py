"""The audit has to notice what somebody could do to the evidence. Each test damages a copy."""

import hashlib
import json
import shutil

import pytest

from bflib import audit
from bflib.common import ROOT

pytestmark = pytest.mark.skipif(not (ROOT / "evidence/P15/stream/histogram.csv").is_file(), reason="needs the recorded evidence")


@pytest.fixture
def copy(tmp_path):
    for name in ("evidence", "tests/golden"):
        shutil.copytree(ROOT / name, tmp_path / name)
    shutil.copy(ROOT / "requirements.json", tmp_path)
    return tmp_path


def edit(path, change):
    record = json.loads(path.read_text())
    change(record)
    path.write_text(json.dumps(record))


def new(check, copy, damage):
    before = list(check(copy))
    damage()
    return [x for x in check(copy) if x not in before]


def test_a_better_percentile_than_the_raw_data_is_noticed(copy):
    f = copy / "evidence/P04/baseline.json"
    assert "from the raw data" in new(audit.numbers, copy, lambda: edit(f, lambda r: r["stats"]["B2"]["latency_ns"].update({"p99": 60.0})))[0]
    assert "from the trials" in new(audit.numbers, copy, lambda: edit(f, lambda r: r["stats"]["B1"]["vs_B2"]["throughput_time"].update(ratio=1.0)))[0]


def test_changed_removed_and_added_campaign_files_are_noticed(copy):
    d = copy / "evidence/P11/engine-matrix"
    assert new(audit.files_intact, copy, lambda: (d / "summary.md").write_text("Target MET")) == ["engine-matrix/summary.md was changed"]
    assert new(audit.files_intact, copy, lambda: (d / "outcomes.csv").unlink()) == ["engine-matrix/outcomes.csv is missing"]
    assert new(audit.files_intact, copy, lambda: (d / "extra.csv").write_text("x")) == ["engine-matrix/extra.csv was added later"]


def test_a_gate_that_skipped_a_command_or_ran_before_its_basis_is_noticed(copy):
    f = copy / "evidence/P15/verify.json"
    assert "not the ones of the roadmap" in new(audit.gates, copy, lambda: edit(f, lambda r: r["steps"].pop()))[0]
    assert new(audit.gates, copy, lambda: edit(f, lambda r: r.update(recorded_utc="2026-01-01T00:00:00Z")))[0].startswith("P15: older than")
    assert "did not pass" in new(audit.gates, copy, lambda: edit(f, lambda r: r["steps"][0].update(exit_code=1)))[0]


def test_an_empty_or_failed_run_is_noticed(copy):
    assert new(audit.verdicts, copy, lambda: edit(copy / "evidence/P03/differential.json", lambda r: r.update(transitions=0))) == ["P03/differential.json/transitions is zero, so nothing was checked"]
    assert new(audit.verdicts, copy, lambda: edit(copy / "evidence/P15/soak-2h.json", lambda r: r["engine"].update(unchecked=3))) == ["P15/soak-2h.json/engine/unchecked is 3"]


def test_the_audit_does_not_judge_its_own_last_result(copy):
    failed = lambda phase: lambda: edit(copy / f"evidence/{phase}/verify.json", lambda r: r.update(verdict="FAIL"))
    assert new(audit.verdicts, copy, failed("P18")) == []
    assert new(audit.verdicts, copy, failed("P17")) == ["P17/verify.json/verdict is FAIL"]


def test_changed_counts_of_the_engine_are_noticed(copy):
    f = copy / "evidence/P11/engine-counters.json"
    assert new(audit.engine_counters, copy, lambda: edit(f, lambda r: r["cycles_engine_vs_hand"]["1"].update(ratio=0.7)))[0].startswith("engine cycle ratio 0.7 published")
    rows = copy / "evidence/P11/engine-counters/outcomes.csv"
    assert "the engine was counted in 9 blocks" in new(audit.engine_counters, copy, lambda: rows.write_text("".join(x for x in rows.read_text().splitlines(True) if not x.startswith("9,"))))


def test_a_swapped_selection_is_noticed(copy):
    def swap(record):
        record["selection"] = {"other": record["selection"]}
        record["selection_sha256"] = hashlib.sha256(json.dumps(record["selection"], sort_keys=True).encode()).hexdigest()
    assert new(audit.selection, copy, lambda: edit(copy / "evidence/P07/frozen.json", swap)) == ["the evaluated selection is not the frozen one"]


def test_a_changed_rule_timing_or_verdict_is_noticed(copy):
    at = lambda name, change: lambda: edit(copy / f"evidence/P07/{name}.json", change)
    assert new(audit.generalization, copy, at("generalization", lambda r: r["targets"]["p99"]["safe"].update(verdict="MET"))) == ["a published verdict does not follow from the measured ratios"]
    slower = lambda r: [e["times"]["p99"].update(L167=[999.0, 999.0]) for e in r["regimes"].values() if "L167" in e["times"]["p99"]]
    assert new(audit.generalization, copy, at("development-times", slower)) == ["the evaluated rule is not the one that the development timings give"]


def test_the_undamaged_evidence_has_none_of_these_problems(copy):
    for check in (audit.files_intact, audit.numbers, audit.selection, audit.generalization):
        assert list(check(copy)) == []


def test_counter_evidence_must_fit_its_programs_trials_and_interval(tmp_path):
    rows = [f'{b},balanced,work,{book},"{{""cycles"": {c}}}"' for b in range(2) for book, c in (("B2", 100.0), ("L167", 80.0))]
    d = tmp_path / "evidence/P11/book-counters"
    d.mkdir(parents=True)
    (d / "outcomes.csv").write_text("block,regime,pass,book,per_event\n" + "\n".join(rows) + "\n")
    (d / "protocol.json").write_text(json.dumps({"blocks": 2, "target_ratio": 0.9}))
    sha = lambda n: hashlib.sha256((ROOT / "build/forge" / n).read_bytes()).hexdigest() if (ROOT / "build/forge" / n).is_file() else pytest.skip("needs the forge build")
    good = {"program_sha256": sha("bf_bookcounters"), "B2_sha256": sha("b2_hand_ladder"), "declared_regime": "balanced", "verdict": "MET", "regimes": {"balanced": {"cycles_vs_B2": {"ratio": 0.8, "ci95": [0.79, 0.81]}}}}
    record = tmp_path / "evidence/P11/counters.json"
    assert list(audit.counters(tmp_path)) == []  # absent is allowed
    record.write_text(json.dumps(good))
    assert list(audit.counters(tmp_path)) == []
    record.write_text(json.dumps(good | {"verdict": "MISSED", "program_sha256": "0" * 64}))
    assert len(list(audit.counters(tmp_path))) == 2
    record.write_text(json.dumps(good | {"regimes": {"balanced": {"cycles_vs_B2": {"ratio": 0.7, "ci95": [0.69, 0.71]}}}}))
    assert "from 2 blocks" in list(audit.counters(tmp_path))[0]
