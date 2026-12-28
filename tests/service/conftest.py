from __future__ import annotations

import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT)]

from bflib.service import Server  # noqa: E402


@pytest.fixture
def server(tmp_path):
    s = Server(tmp_path / "data")
    yield s
    s.stop()


@pytest.fixture(scope="module")
def recorded(tmp_path_factory):
    """One server with one finished recovery run, shared by read-only tests."""
    s = Server(tmp_path_factory.mktemp("recorded") / "data")
    j = s.finish(s.submit("recorded-0001")["id"])
    assert j["state"] == "succeeded", j
    s.run_id, s.job_id = j["run_ids"][0], j["id"]
    yield s
    s.stop()
