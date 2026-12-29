import pytest

from tools.bflib.common import BfError
from tools.bflib.io_bench import judge_journal, judge_receive


def journal(longest, stalls=0, content="a"):
    return {"stalls": stalls, "content": content, "ns_per_tick": 0.5, "append": {"ticks": {"max": longest}}}


def test_one_long_append_or_one_full_ring_misses():
    direct = [journal(9e7), journal(9e7)]
    assert judge_journal(direct, [journal(100), journal(1_999_999)], 1e6) == "MET"
    assert judge_journal(direct, [journal(100), journal(2_000_000)], 1e6) == "MISSED"
    assert judge_journal(direct, [journal(100), journal(100, stalls=1)], 1e6) == "MISSED"


def test_journals_that_differ_fail_the_campaign():
    with pytest.raises(BfError, match="differ"):
        judge_journal([journal(1)], [journal(1, content="b")], 1e6)


def test_batches_must_help_under_load_without_hurting_a_quiet_feed():
    r = lambda upper: {"ci95": [0.5, upper]}
    assert judge_receive({1: r(1.05), 32: r(0.99)}) == "MET"
    assert judge_receive({1: r(1.06), 32: r(0.99)}) == "MISSED"
    assert judge_receive({1: r(1.0), 32: r(1.0)}) == "MISSED"
