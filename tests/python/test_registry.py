import json

import pytest

from bflib.common import ROOT
from forge import registry
from forge.builder import policy_cover

LAYOUTS = registry.enumerate_all()
PROFILE = {"max_orders": 65536, "price_span": 65536, "id_span": 1 << 20}


def test_exactly_864_unique_entries_are_accounted_for():
    s = registry.summary(LAYOUTS)
    assert s["raw"] == 864 and s["valid"] == 756 and s["structurally_rejected"] == {"NO_PRICE_TO_BIT_MAPPING": 108}
    assert s["distinct_binaries"] == {"level3": 72, "aggregate": 36}


def test_initial_eight_vary_only_three_axes():
    eight = registry.initial_eight(LAYOUTS)
    assert len(eight) == 8
    varying = {k for k in registry.AXES if len({x.policy[k] for x in eight}) > 1}
    assert varying == {"ids", "prices", "records"}


def test_wide_ids_make_direct_windows_ineligible():
    direct = next(x for x in LAYOUTS if x.policy["ids"] == "direct" and not x.rejection)
    assert direct.eligibility(PROFILE, 1 << 30) is None
    assert direct.eligibility(PROFILE | {"id_span": 1 << 36}, 1 << 30)["code"] == "MEMORY_BUDGET"
    assert direct.eligibility(PROFILE | {"id_span": 1 << 50}, 1 << 30)["code"] == "UNBOUNDED_ID_WINDOW"


def test_budget_covers_the_recovery_copy():
    x = registry.initial_eight(LAYOUTS)[0]
    need = x.bytes(PROFILE)
    assert x.eligibility(PROFILE, 2 * need) is None
    assert x.eligibility(PROFILE, 2 * need - 1)["code"] == "MEMORY_BUDGET"


def test_memory_model_matches_hand_arithmetic():
    """262,144 slots of 64 bytes are 16 MiB and 524,288 entries of 16 bytes are 8 MiB."""
    parts = registry.component_bytes(("OpenIds", "SortedPrices", "LinkedQueue", "JoinedRecords"), PROFILE | {"max_orders": 262144})
    assert parts["slots"] == 16 << 20 and parts["ids"] == 8 << 20


def test_policy_cover_uses_every_policy_type():
    layouts = registry.enumerate_all()
    cover = policy_cover(layouts)
    assert {p for x in cover for p in x.cpp} == {p for x in layouts if not x.rejection for p in x.cpp}
    assert len(cover) <= 7


def test_a_browser_runs_each_program_once_and_every_other_layout_has_a_reason():
    supported = [x for x in LAYOUTS if not x.browser_rejection]
    assert len({x.code_key for x in supported}) == 108 == len({x.code_key for x in LAYOUTS if not x.rejection})
    assert all(x.policy["pages"] == "ordinary" and x.policy["prefetch"] == "none" for x in supported)
    assert {x.browser_rejection["code"] for x in LAYOUTS if x.browser_rejection} == {"NO_PRICE_TO_BIT_MAPPING", "NO_PAGE_CONTROL", "NO_PREFETCH"}
