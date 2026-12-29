import io
import json
import tarfile

import pytest

from tools.bflib import package, release
from tools.bflib.common import BfError


@pytest.fixture
def tree(tmp_path):
    d = tmp_path / "tree"
    (d / "sub").mkdir(parents=True)
    (d / "sub/a").write_text("a")
    (d / "SHA256SUMS").write_text(f"{package.sha(d / 'sub/a')}  sub/a\n")
    return d


def test_sums_find_changed_missing_and_added_files(tree):
    assert release.check_sums(tree) == 1
    (tree / "extra").write_text("x")
    with pytest.raises(BfError, match="added"):
        release.check_sums(tree)
    (tree / "extra").unlink()
    (tree / "sub/a").write_text("b")
    with pytest.raises(BfError, match="differ"):
        release.check_sums(tree)
    (tree / "sub/a").unlink()
    with pytest.raises(BfError, match="missing"):
        release.check_sums(tree)


def test_an_archive_depends_on_contents_only(tree, tmp_path):
    first = package.pack(tree, tmp_path / "1.tar.gz", "x", 7)
    (tree / "sub/a").touch()
    assert package.pack(tree, tmp_path / "2.tar.gz", "x", 7) == first
    (tree / "sub/a").write_text("c")
    assert package.pack(tree, tmp_path / "3.tar.gz", "x", 7) != first


def test_an_archive_cannot_write_outside_its_directory(tmp_path):
    evil = tmp_path / "evil.tar.gz"
    with tarfile.open(evil, "w:gz") as tar:
        info = tarfile.TarInfo("../../escaped")
        info.size = 1
        tar.addfile(info, io.BytesIO(b"x"))
    with pytest.raises(BfError, match="cannot be unpacked"):
        release.install(evil, tmp_path / "deep/root")
    assert not list(tmp_path.rglob("escaped")) and release.current(tmp_path / "deep/root") is None
    with pytest.raises(BfError, match="another digest"):
        release.install(evil, tmp_path / "deep/root", "0" * 64)


def test_there_is_nothing_to_return_to_at_first(tmp_path):
    with pytest.raises(BfError, match="no earlier release"):
        release.rollback(tmp_path)


def test_a_path_of_this_machine_is_found_in_a_binary(tree):
    from pathlib import Path

    assert package.leaks_of_this_machine(tree) == []
    (tree / "sub/a").write_bytes(b"\0" + str(Path.home()).encode() + b"/x\0")
    assert package.leaks_of_this_machine(tree) == ["sub/a"]


def test_the_bill_lists_runtime_packages_with_hashes_and_no_time():
    bill = package.bill_of_materials("c")
    names = {c["name"] for c in bill["components"]}
    assert {"fastapi", "pyarrow", "react", "react-dom", "emscripten-runtime"} <= names and "pytest" not in names and "vite" not in names
    assert all(c["licenses"] for c in bill["components"]) and "timestamp" not in json.dumps(bill)
    assert bill == package.bill_of_materials("c")
