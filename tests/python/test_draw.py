import json

import pytest

from bflib.common import ROOT, BfError
from forge import draw

PROTOCOL = json.loads(draw.PROTOCOL.read_text())
DRAWN = draw.regimes(PROTOCOL)
RANGES = PROTOCOL["draw"]["ranges"]


def test_committed_regimes_are_exactly_the_draw():
    files = {p.stem: json.loads(p.read_text()) for p in (ROOT / "configs" / draw.DIRECTORY).glob("*.json")}
    assert files == DRAWN and len(files) == 24 + 12 + 8


def test_every_regime_is_a_legal_and_steady_workload():
    for name, r in DRAWN.items():
        mix = r["mix"]
        assert sum(mix.values()) == 1000 and min(mix.values()) >= 0, name
        assert mix["add"] == mix["delete"] + mix["cancel_full"] + mix["execute_full"], name
        assert r["live"] + 8 <= r["max_orders"] and 0 < r["half_width"] <= r["price_hi"] // 4, name


def test_beyond_leaves_the_development_ranges_and_the_others_do_not():
    outside = lambda r: not (RANGES["live"][0] <= r["live"] <= RANGES["live"][1] and r["mix"]["replace"] <= RANGES["replace"][1]
                             and r["mix"]["execute_full"] <= RANGES["execute_full"][1])
    of = draw.groups(PROTOCOL)
    assert all(outside(DRAWN[n]) for n in of["beyond"])
    assert not any(outside(DRAWN[n]) for n in [*of["development"], *of["within"]])


def test_development_and_holdout_share_neither_regimes_nor_seeds():
    old = json.loads((ROOT / "configs/splits.json").read_text())
    used = {s for x in old["splits"].values() for s in x["seeds"]}
    dev = {*PROTOCOL["development"]["seeds"], PROTOCOL["development"]["observation_seed"]}
    held = {*PROTOCOL["holdout"]["seeds"], PROTOCOL["holdout"]["observation_seed"]}
    assert len(dev) == len(held) == 3 and not (dev & held or dev & used or held & used)
    assert set(PROTOCOL["holdout"]["known"]) == set(old["reserved_regimes"])
    bodies = [json.dumps(r, sort_keys=True) for r in DRAWN.values()]
    assert len(set(bodies)) == len(bodies)


def test_a_changed_draw_never_replaces_a_committed_regime(tmp_path, monkeypatch):
    path = tmp_path / "configs/generalization/dev01.json"
    path.parent.mkdir(parents=True)
    path.write_text(json.dumps(DRAWN["dev01"] | {"live": 1}))
    monkeypatch.setattr(draw, "ROOT", tmp_path)
    with pytest.raises(BfError, match="differs from its draw"):
        draw.write()
    assert json.loads(path.read_text())["live"] == 1
