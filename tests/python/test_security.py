import random
import string
import subprocess

import pytest

from tools.bflib.common import ROOT
from tools.bflib.security import dangerous_calls, leaks, lock_problems, workflow_problems

GOOD = "on:\n  push:\npermissions:\n  contents: read\njobs:\n  a:\n    runs-on: x\n    timeout-minutes: 3\n    steps:\n      - uses: actions/checkout@" + "a" * 40 + "\n"


def test_the_committed_workflows_and_a_pinned_one_pass():
    assert workflow_problems("w", GOOD) == []
    for path in (ROOT / ".github/workflows").glob("*.yml"):
        assert workflow_problems(path.name, path.read_text()) == []


@pytest.mark.parametrize("old,new", [("permissions:\n  contents: read\n", ""), ("contents: read", "contents: write"), ("push:", "pull_request_target:"), ("a" * 40, "v4"), ("    timeout-minutes: 3\n", ""),
                                     ("runs-on: x", "runs-on: x\n    env: {T: '${{ secrets.T }}'}"), ("runs-on: x", "runs-on: x\n    name: ${{ github.event.issue.title }}")])
def test_a_workflow_an_outsider_could_use_is_named(old, new):
    assert workflow_problems("w", GOOD.replace(old, new))


def test_dangerous_calls():
    assert dangerous_calls("a.py", "run(x)\nsubprocess.run(x, shell=True)")[0].startswith("a.py:2")
    assert dangerous_calls("a.cpp", "sprintf(b, s);") and not dangerous_calls("a.cpp", "std::snprintf(b, n, s); encode_system('O');")
    assert dangerous_calls("a.tsx", "<p dangerouslySetInnerHTML={x} />") and not dangerous_calls("a.md", "eval(")


def test_lock_entries_need_a_digest_the_registry_and_a_licence():
    good = {"integrity": "sha512-x", "resolved": "https://registry.npmjs.org/a", "license": "MIT"}
    assert lock_problems({"": {}, "a": good}) == []
    for change in ({"integrity": ""}, {"resolved": "https://example.com/a"}, {"license": "SSPL-1.0"}, {"license": ""}):
        assert len(lock_problems({"a": good | change})) == 1


def test_a_secret_stays_found_after_it_was_deleted(tmp_path):
    git = lambda *a: subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@localhost", *a], cwd=tmp_path, check=True, capture_output=True)
    git("init", "-q")
    (tmp_path / "a").write_text("nothing")
    git("add", "a"), git("commit", "-qm", "a")
    assert not leaks(tmp_path)
    token = "ghp_" + "".join(random.Random(4).choices(string.ascii_letters + string.digits, k=36))
    (tmp_path / "a").write_text(f"token = '{token}'")
    git("commit", "-qam", "b")
    (tmp_path / "a").write_text("nothing")
    git("commit", "-qam", "c")
    assert leaks(tmp_path)
