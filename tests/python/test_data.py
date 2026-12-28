import copy
import json

import pytest

from bflib.common import ROOT, BfError
from bflib.data import check_splits, classify, decode_itch

SPLITS = json.loads((ROOT / "configs/splits.json").read_text())


def test_committed_splits_are_disjoint():
    assert check_splits(SPLITS)["holdout"] == 20


def test_split_leakage_is_rejected():
    for mutate in (lambda s: s["splits"]["train"]["seeds"].append(301), lambda s: s["splits"]["train"]["regimes"].append("replace_heavy")):
        spec = copy.deepcopy(SPLITS)
        mutate(spec)
        with pytest.raises(BfError):
            check_splits(spec)


def test_classifier_names_each_fault():
    row = lambda seq, qty=1: ("P", seq, 1, "ALFA", 10, qty)
    got = classify([row(1), row(3), row(2), row(3), row(3, 9), row(6)])["P"]
    assert (got["duplicates"], got["conflicting_duplicates"], got["late"], got["forward_jumps"]) == (2, 1, 1, 2)
    with pytest.raises(BfError):
        classify([row(1, 0)])


@pytest.mark.parametrize("data", [b"\x00", b"\x00\x05A", b"\x00\x01Z", b"\x00\x13D" + b"\0" * 17])
def test_malformed_itch_is_rejected(data):
    with pytest.raises(BfError):
        decode_itch(data)
