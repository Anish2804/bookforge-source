import pytest

from bflib.common import BfError
from forge import select


def test_pareto_keeps_only_undominated_points():
    assert select.pareto({"a": [1, 9], "b": [5, 5], "c": [9, 1], "d": [6, 6], "e": [1, 10]}) == ["a", "b", "c"]


def test_evaluation_refuses_other_splits():
    with pytest.raises(BfError):
        select.evaluate("validation")


def test_evaluation_requires_an_intact_frozen_selection(tmp_path, monkeypatch):
    frozen = tmp_path / "frozen.json"
    monkeypatch.setattr(select, "FROZEN", frozen)
    monkeypatch.setattr(select, "RESULT", tmp_path / "result.json")
    with pytest.raises(BfError, match="intact"):
        select.evaluate("holdout")
    frozen.write_text('{"selection": {"swapped": true}, "selection_sha256": "0"}')
    with pytest.raises(BfError, match="intact"):
        select.evaluate("holdout")


def test_reserved_regime_uses_first_eligible_fallback():
    rule = {"by_regime": {"balanced": "L111"}, "fallback": ["L001", "L217"]}
    wide = [{"max_orders": 1 << 16, "price_span": 1 << 16, "id_span": 1 << 50}]
    small = [{"max_orders": 256, "price_span": 4096, "id_span": 4096}]
    assert select._choose(rule, "balanced", wide) == "L111"
    assert select._choose(rule, "replace_heavy", small) == "L001"
    assert select._choose(rule, "replace_heavy", wide) != "L001"
