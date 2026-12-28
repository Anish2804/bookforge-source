import math
import random

import pytest

from bflib.bench import paired_ratio, quantile


def test_nearest_rank_quantiles():
    hist = {v: 1 for v in range(1, 1001)}
    assert [quantile(hist, q) for q in (50_000, 99_000, 99_900, 99_990)] == [500, 990, 999, 1000]


def test_paired_ratio_recovers_a_known_effect_and_cancels_drift():
    rng = random.Random(1)
    drift = [1 + i / 10 for i in range(10)]
    b = [100 * d * rng.uniform(0.99, 1.01) for d in drift]
    a = [120 * d * rng.uniform(0.99, 1.01) for d in drift]
    r = paired_ratio(a, b)
    assert r["ci95"][0] < 1.2 < r["ci95"][1] and r["ci95"][1] - r["ci95"][0] < 0.05


def test_single_block_has_no_finite_interval():
    assert math.isinf(paired_ratio([2.0], [1.0])["ci95"][1])


def test_unpaired_input_is_rejected():
    with pytest.raises(ValueError):
        paired_ratio([1.0, 2.0], [1.0])
