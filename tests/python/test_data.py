import os
import subprocess
import sys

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


def test_processes_that_need_the_same_new_trace_agree_on_it(tmp_path):
    code = "import sys; sys.path[:0] = ['tools', '.']; from bflib.data import generate, sha256; p, m = generate('balanced', 5, 200_000); assert sha256(p) == m['sha256']; print(m['sha256'])"
    for attempt in range(3):
        env = os.environ | {"BF_STATE": str(tmp_path / str(attempt))}
        running = [subprocess.Popen([sys.executable, "-c", code], cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True) for _ in range(6)]
        answers = [p.communicate(timeout=60) for p in running]
        assert not any(p.returncode for p in running), [e[-300:] for _, e in answers if e]
        assert len({out for out, _ in answers}) == 1
