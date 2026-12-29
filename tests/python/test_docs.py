import json

import pytest

from bflib import docs
from bflib.common import BfError


@pytest.fixture
def project(tmp_path, monkeypatch):
    (tmp_path / "docs").mkdir()
    (tmp_path / "evidence/P00").mkdir(parents=True)
    monkeypatch.setattr(docs, "ROOT", tmp_path)
    monkeypatch.setattr(docs, "CLAIMS", tmp_path / "docs/claims.json")
    return tmp_path


def record(project, **values):
    (project / "evidence/P00/x.json").write_text(json.dumps(values))


def claim(project, shown, **more):
    c = {"id": "speed", "text": "{a} ns", "values": {"a": ["P00/x", "ns/p99", ".1f"]}, "files": ["docs/a.md"], "shown": shown} | more
    (project / "docs/claims.json").write_text(json.dumps({"claims": [c]}))


def test_a_new_measurement_replaces_the_old_figure_in_the_text(project):
    record(project, ns={"p99": 12.34})
    claim(project, "9.9 ns")
    (project / "docs/a.md").write_text("An update takes 9.9 ns.")
    assert docs.update_claims() == 1
    assert (project / "docs/a.md").read_text() == "An update takes 12.3 ns."
    assert docs.load()[0]["shown"] == "12.3 ns"


def test_a_figure_that_makes_its_sentence_false_is_refused(project):
    record(project, ns={"p99": 12.34})
    claim(project, "9.9 ns", holds={"a": [0, 10]})
    (project / "docs/a.md").write_text("Below ten: 9.9 ns.")
    with pytest.raises(BfError, match="no longer be true"):
        docs.update_claims()
    assert "9.9" in (project / "docs/a.md").read_text()


def test_a_claim_needs_its_evidence_and_its_place(project):
    record(project, ns={})
    claim(project, "9.9 ns")
    (project / "docs/a.md").write_text("9.9 ns")
    with pytest.raises(BfError, match="has no ns/p99"):
        docs.update_claims()
    record(project, ns={"p99": 1})
    (project / "docs/a.md").write_text("somebody edited the sentence")
    with pytest.raises(BfError, match="does not show claim speed"):
        docs.update_claims()


def test_steps_turn_a_ratio_into_a_saving_and_sum_a_level(project):
    record(project, ratio=0.8, targets={"a": {"n": 2_000_000}, "b": {"n": 3_000_000}})
    assert docs.number(["P00/x", "ratio", "less", ".0f"]) == pytest.approx(20)
    assert docs.number(["P00/x", "targets/*/n", "/1e6", ".0f"]) == 5


def test_broken_links_paths_commands_and_tests_are_found():
    text = {"README.md": "[a](docs/nope.md) [b](docs/engine.md#nope) [ok](docs/engine.md#results)\n`src/nope.cpp` `src/net/udp.cpp`\n"
                         "```bash\ntools/bf test nope\ntools/bf test unit\n```\n`test_that_nobody_ever_wrote_down`"}
    assert [x.split(": ", 1)[1] for x in docs.broken_links(text)] == ["docs/nope.md does not exist", "docs/engine.md#nope has no such heading"]
    assert docs.wrong_paths(text) == ["README.md: `src/nope.cpp` does not exist"]
    assert len(docs.wrong_commands(text)) == 1 and "test nope" in docs.wrong_commands(text)[0]
    assert len(docs.wrong_tests({"a.md": "`test_that_" + "nobody_ever_wrote_down_2`"})) == 1
