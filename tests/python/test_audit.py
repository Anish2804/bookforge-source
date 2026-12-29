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


def test_a_swapped_selection_is_noticed(copy):
    def swap(record):
        record["selection"] = {"other": record["selection"]}
        record["selection_sha256"] = hashlib.sha256(json.dumps(record["selection"], sort_keys=True).encode()).hexdigest()
    assert new(audit.selection, copy, lambda: edit(copy / "evidence/P07/frozen.json", swap)) == ["the evaluated selection is not the frozen one"]


def test_the_undamaged_evidence_has_none_of_these_problems(copy):
    for check in (audit.files_intact, audit.numbers, audit.selection):
        assert list(check(copy)) == []
