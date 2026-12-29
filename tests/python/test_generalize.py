import json
import math

import pytest

from bflib.common import BfError
from forge import generalize as g

SMALL = {"max_orders": 1024, "price_span": 4096, "id_span": 1 << 16}
SPARSE = SMALL | {"id_span": 1 << 22}  # a direct table of 16 MiB
DIRECT, OPEN = "L167", "L455"


def development(sparse_ratio: float) -> dict:
    """B2 needs 100 ns everywhere. The direct layout is best on small tables."""
    regime = lambda declared, direct: {"declared": declared, "times": {o: {"B2": [100.0, 100.0], DIRECT: [direct, direct], OPEN: [90.0, 90.0]} for o in g.METRICS}}
    return {"a": regime(SMALL, 60.0), "b": regime(SMALL, 70.0), "c": regime(SPARSE, 100.0 * sparse_ratio)}


def test_a_growing_table_is_trusted_only_where_it_won():
    lost, won = g.fit(development(1.3))["p99"], g.fit(development(0.8))["p99"]
    assert lost["largest_id_table"]["direct"] == 4 << 16 and won["largest_id_table"]["direct"] == 4 << 22
    assert g.answer(lost, [SMALL], 64 << 20, True) == DIRECT
    assert g.answer(lost, [SPARSE], 64 << 20, True) == OPEN
    assert g.answer(won, [SPARSE], 64 << 20, True) == DIRECT


def test_nothing_larger_than_the_largest_table_tried_is_trusted():
    rule = g.fit(development(0.8))["throughput"]
    assert g.answer(rule, [SMALL | {"id_span": 1 << 23}], 512 << 20, True) == OPEN


def test_every_session_and_the_budget_must_fit():
    rule = g.fit(development(0.8))["throughput"]
    assert g.answer(rule, [SMALL, SMALL | {"id_span": 1 << 23}], 512 << 20, True) == OPEN
    assert g.answer(rule, [SMALL], 1 << 20, True) == "B2"  # two books on huge pages need more
    assert g.answer(rule, [SMALL], 1 << 20, False) is None


def test_the_hand_written_book_answers_when_no_layout_should_beat_it():
    rule = {"order": [[OPEN, 1.02]], "largest_id_table": {}}
    assert g.answer(rule, [SMALL], 64 << 20, True) == "B2"
    assert g.answer(rule, [SMALL], 64 << 20, False) == OPEN


def entry(group, strongest, low, earlier=0.8, best=1.01, pick="L167"):
    ratio = lambda x, lo=None: {"ratio": x, "ci95": [lo or x, x], "n": 10}
    return {"group": group, "answer": pick, "vs_strongest": ratio(strongest), "vs_reference": ratio(max(low, 1), low), "vs_earlier": ratio(earlier), "earlier_answer": "L527", "vs_best": ratio(best)}


def test_verdicts_follow_the_protocol():
    good = {"in1": entry("within", 0.8, 0.9), "in2": entry("within", 0.82, 0.9), "x1": entry("beyond", 1.0, 1.04), "x2": entry("known", 0.9, 0.9, 0.79)}
    assert {k: v["verdict"] for k, v in g.verdicts(good).items()} == dict.fromkeys(("safe", "useful", "better_than_before", "regret"), "MET")
    assert g.verdicts(good | {"x3": entry("beyond", 1.0, 1.06)})["safe"] == {"unsafe_regimes": ["x3"], "verdict": "MISSED"}
    assert g.verdicts(good | {"x3": entry("beyond", 1.0, 0.9, pick=None)})["safe"]["unsafe_regimes"] == ["x3"]
    assert g.verdicts(good | {"in3": entry("within", 2.0, 0.9)})["useful"]["verdict"] == "MISSED"
    assert g.verdicts({r: e | {"vs_best": {"ratio": 1.2, "ci95": [1, 2], "n": 10}} for r, e in good.items()})["regret"] == {"median_percent": 20.0, "max_percent": 20.0, "verdict": "MISSED"}


def test_the_freeze_refuses_holdout_data_that_already_exists(tmp_path, monkeypatch):
    times = tmp_path / "times.json"
    times.write_text(json.dumps({"regimes": development(1.3)}))
    for name, value in (("TIMES", times), ("FROZEN", tmp_path / "rule.json"), ("RESULT", tmp_path / "result.json"), ("DATA", tmp_path)):
        monkeypatch.setattr(g, name, value)
    (tmp_path / "in01-s401-n500000-0.bfev").touch()
    with pytest.raises(BfError, match="before the freeze"):
        g.freeze()
    (tmp_path / "in01-s401-n500000-0.bfev").unlink()
    first = g.freeze()
    (tmp_path / "result.json").write_text("{}")
    times.write_text(json.dumps({"regimes": development(0.8)}))
    assert g.freeze()["rules_sha256"] == first["rules_sha256"]


def test_evaluation_needs_a_committed_rule(tmp_path, monkeypatch):
    monkeypatch.setattr(g, "RESULT", tmp_path / "result.json")
    monkeypatch.setattr(g, "FROZEN", tmp_path / "rule.json")
    with pytest.raises(BfError, match="intact"):
        g.evaluate()
    (tmp_path / "rule.json").write_text(json.dumps({"rules": {"changed": 1}, "rules_sha256": "0"}))
    with pytest.raises(BfError, match="intact"):
        g.evaluate()


def test_group_interval_is_over_regimes():
    three = {f"in{i}": entry("within", x, 0.9) for i, x in enumerate((0.5, 0.8, 1.28))} | {"x": entry("known", 1, 1)} | {"y": entry("known", 1, 1)}
    useful = g.verdicts(three)["useful"]
    assert useful["n"] == 3 and math.isclose(useful["ratio"], 0.8, rel_tol=1e-3) and useful["verdict"] == "MISSED"
