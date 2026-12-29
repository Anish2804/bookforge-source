from tools.bflib.tail import CAUSES, describe, judge, shares

TARGET = {"p50": 500, "p99.9": 10_000}


def run_of(late, messages=1000, p999=10):
    ticks = {"p50": 1, "p95": 2, "p99": 3, "p99.9": p999, "p99.99": 20, "max": 30}
    hole = {"count": 2, "us": 20.0, "longest_us": 12.0}
    return {"messages": messages, "ns": 1e9, "ns_per_tick": 2.0, "late": dict(zip(CAUSES, late, strict=True)), "put_aside_us": 5.0, "allocations": 0, "work_ns": {"mean": 90.0, "slowest_window": 200.0},
            "holes": {"outside": hole, "inside": hole}, "latency": {"ticks": ticks}, "start": {"ticks": ticks}, "rest": {"ticks": ticks}}


def test_the_median_block_decides_and_one_quantile_is_enough_to_miss():
    good, bad = {"p50": 100, "p99.9": 9_000}, {"p50": 100, "p99.9": 200_000}
    assert judge([good, good, bad], TARGET) == "MET"
    assert judge([good, bad, bad], TARGET) == "MISSED"
    assert judge([{"p50": 501, "p99.9": 1}], TARGET) == "MISSED"


def test_late_messages_are_divided_without_a_remainder():
    s = shares([run_of([10, 60, 25, 5]), run_of([0, 0, 0, 0])])
    assert s["late"] == 100 and s["per_million"] == 50_000
    assert s["percent"] == {"start": 10.0, "outside": 60.0, "inside": 25.0, "slow": 5.0}
    assert shares([run_of([0, 0, 0, 0])])["percent"]["slow"] == 0.0


def test_a_description_uses_the_histogram_and_the_time_that_passed():
    d = describe([run_of([1, 0, 0, 0])], [{1: 900, 10: 100}])
    assert (d["ns"]["p75"], d["ns"]["p95"], d["ns"]["mean"]) == (2, 20, 4)  # 1.9 ticks of 2 ns
    assert d["holes_per_s"] == {"outside": 2, "inside": 2} and d["put_aside_us_per_s"] == 5
