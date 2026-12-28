import pytest

from tools.bflib.common import BfError
from tools.bflib.soak import FAULTS, growth, judge, seconds


def run(**changes):
    rows = [{"rss_bytes": 100 << 20, "longest_drain_ns": 5_000_000, "peak_backlog": 400} for _ in range(60)]
    summary = {"seconds": 600.2, "input_queue": 8192, "unchecked": 0, "checked": 1000, "full_checks": 5, "replays": 2, "samples": 90, "samples_offered": 100, "samples_dropped": 10, **dict.fromkeys(FAULTS, 3)}
    return rows, summary | changes


def test_a_clean_run_passes():
    assert judge(*run(), 600) == []


def test_growth_ignores_the_warm_up_and_sees_a_slow_leak():
    assert growth([50, 80, 95] + [100] * 57) == 0
    assert 5 < growth([100 + i * 0.15 for i in range(60)]) < 10
    rows, summary = run()
    for i, r in enumerate(rows):
        r["rss_bytes"] += i * 200_000
    assert "grew" in judge(rows, summary, 600)[0]


@pytest.mark.parametrize("change,word", [({"seconds": 300}, "ran"), ({"poisoned": 0}, "poisoned"), ({"unchecked": 50}, "checked"), ({"replays": 0}, "never ran"), ({"samples": 5000}, "reconcile"), ({"samples_offered": 9000}, "reconcile")])
def test_each_shortcoming_is_named(change, word):
    problems = judge(*run(**change), 600)
    assert len(problems) == 1 and word in problems[0]


def test_backlogs_and_short_runs():
    rows, summary = run()
    rows[30]["longest_drain_ns"] = 3_000_000_000
    rows[31]["peak_backlog"] = 9000
    assert len(judge(rows, summary, 600)) == 2
    assert "too few" in judge(rows[:3], summary, 600)[0]


def test_durations():
    assert [seconds(x) for x in ("90s", "30m", "2h")] == [90, 1800, 7200]
    for bad in ("", "2", "0h", "2d"):
        with pytest.raises(BfError):
            seconds(bad)
