"""What an operator reads when the service cannot start or restore: one line that names the cause, and nothing changed."""

import re
import socket
import subprocess
import sys

import pytest
from conftest import ROOT


def service(*argv):
    return subprocess.run([sys.executable, "-m", "service", *map(str, argv)], cwd=ROOT, capture_output=True, text=True, timeout=30, check=False)


def refused(done, code, *words):
    assert done.returncode == code and "Traceback" not in done.stderr
    last = done.stderr.strip().splitlines()[-1]
    assert all(w in last for w in map(str, words)), last


@pytest.mark.parametrize("port", ["-1", "65536", "http"])
def test_an_impossible_port_is_refused_before_anything_is_made(tmp_path, port):
    refused(service("--data", tmp_path / "d", "run", f"--port={port}"), 2, "--port", port)
    assert not list(tmp_path.iterdir())


def test_a_port_in_use_is_named(tmp_path):
    with socket.socket() as other:
        other.bind(("127.0.0.1", 0))
        other.listen()
        port = other.getsockname()[1]
        refused(service("--data", tmp_path / "d", "run", "--port", port), 1, f"127.0.0.1:{port}", "--port")
    assert not (tmp_path / "d").exists()


def test_a_damaged_catalog_is_named_and_left_alone(tmp_path):
    catalog = tmp_path / "catalog.db"
    catalog.write_bytes(b"not a database" * 100)
    refused(service("--data", tmp_path, "run", "--port", 0), 1, catalog, "not a database")
    assert catalog.read_bytes() == b"not a database" * 100


@pytest.mark.parametrize("backup", ["absent.db", "damaged.db"])
def test_a_useless_backup_is_named_and_makes_no_catalog(tmp_path, backup):
    (tmp_path / "damaged.db").write_bytes(b"not a database" * 100)
    refused(service("--data", tmp_path / "d", "restore", tmp_path / backup), 1, tmp_path / backup)
    assert not (tmp_path / "d").exists()


def test_the_drill_upgrades_to_a_later_version():
    from bflib.common import VERSION
    from bflib.delivery import NEXT

    number = lambda v: tuple(map(int, re.fullmatch(r"(\d+)\.(\d+)\.(\d+)", v).groups()))
    assert number(NEXT) > number(VERSION)


def test_a_backup_may_have_any_file_name(tmp_path):
    """A # once cut the name short: SQLite made an empty file of the shorter name and restored that."""
    from service.store import Store, fingerprint, restore

    store = Store(tmp_path / "d")
    with store.write() as db:
        db.execute("INSERT INTO dataset VALUES ('ds', ?, 1, 'events', '{}', 'o', 'l', 0, 'lab', 'g', 1, 1)", ("0" * 64,))
        expected = fingerprint(db)
    store.close()
    backup = tmp_path / "50% of #1?.db"
    Store.copy(tmp_path / "d/catalog.db", backup)
    assert restore(backup, tmp_path / "again") == expected and expected["dataset"]["rows"] == 1
    assert sorted(p.name for p in tmp_path.iterdir()) == ["50% of #1?.db", "again", "d"]


def test_an_empty_backup_is_not_a_catalog(tmp_path):
    (tmp_path / "empty.db").touch()
    refused(service("--data", tmp_path / "d", "restore", tmp_path / "empty.db"), 1, tmp_path / "empty.db", "no catalog")
    assert not (tmp_path / "d").exists()


def test_a_backup_on_a_read_only_medium_restores(tmp_path):
    from service.store import Store, restore

    Store(tmp_path / "d").close()
    medium = tmp_path / "medium"
    medium.mkdir()
    Store.copy(tmp_path / "d/catalog.db", medium / "backup.db")
    medium.chmod(0o500)
    try:
        assert restore(medium / "backup.db", tmp_path / "again")
    finally:
        medium.chmod(0o700)
