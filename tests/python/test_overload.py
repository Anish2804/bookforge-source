from tools.bflib.overload import digest, required_capacity, shape


def test_a_burst_and_its_drain_follow_the_queue():
    s = shape(8_000_000, 0.5, 10, 2, 1.5)
    assert (s["messages"], s["burst_rate"], s["rate"]) == (160_000, 80_000_000, 4_000_000)
    assert (s["expected_backlog"], s["expected_drain_ms"]) == (144_000, 36.0)  # 72 M/s surplus for 2 ms, then 4 M/s of headroom
    assert s["every"] == 160_000 + 2.5 * 144_000


def test_required_capacity_empties_the_queue_in_time():
    need = required_capacity(160_000, 2, 4_000_000, 36)
    assert abs(need - 8_000_000) < 1  # the inverse of the case above
    assert required_capacity(160_000, 2, 4_000_000, 1) > 5 * need


def test_a_burst_that_never_drained_is_counted_not_averaged():
    s = shape(8_000_000, 0.5, 2, 1, 1)
    rows = [{"peak_backlog": 9, "longest_wait_ns": 5e6, "drain_ns": d} for d in (2e6, None, 4e6)]
    r = digest(rows, s)
    assert (r["undrained"], r["drain_ms"], r["bursts"]) == (1, [3.0, 4.0], 3)
    assert digest(rows[1:2], s)["drain_ms"] is None
