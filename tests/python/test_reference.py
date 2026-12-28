import pytest

from bflib.common import redact
from bflib.testing import minimize
from reference import oracle, random_trace


def test_generator_is_deterministic_and_seed_sensitive():
    assert random_trace.generate(7) == random_trace.generate(7)
    assert random_trace.generate(7) != random_trace.generate(8)


def test_oracle_detects_a_seeded_fault():
    """Losing one cancel must be visible. A later `clear` can legitimately erase the damage from the
    final state, so the comparison is on the state at every following event, not only the last."""
    events = random_trace.generate(3)
    lost = next(e["seq"] for e in events if e["kind"] == "delete" and e["order_id"] != (1 << 64) - 1)
    history = lambda es: {line.split('"', 4)[3]: line for line in oracle.replay(random_trace.to_jsonl(es).splitlines(), oracle.Config(), True)}
    clean, damaged = history(events), history([e for e in events if e["seq"] != lost])
    assert clean[str(lost + 1)] != damaged[str(lost + 1)]


def test_minimizer_finds_the_single_culprit():
    events = [{"seq": i} for i in range(100)]
    assert minimize(events, lambda es: any(e["seq"] == 42 for e in es)) == [{"seq": 42}]


@pytest.mark.parametrize("qty,expected", [(0, "zero_quantity"), (11, "over_reduction"), (10, "applied")])
def test_reduce_boundaries(qty, expected):
    book = oracle.OracleBook()
    book.apply({"kind": "add", "order_id": 1, "side": "bid", "price": 5, "quantity": 10})
    assert book.apply({"kind": "reduce", "order_id": 1, "quantity": qty})[0] == expected


def test_redaction_removes_host_paths():
    from pathlib import Path
    assert str(Path.home()) not in str(redact({"a": [str(Path.home() / "x")]}))
