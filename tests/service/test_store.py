import sqlite3
import threading

import pytest

from service import catalog, store as st


@pytest.fixture
def store(tmp_path):
    s = st.Store(tmp_path / "d")
    with s.write() as db:
        s.hw = catalog.sync(db)
    yield s
    s.close()


def campaign(s, id_="cmp_test0001"):
    with s.write() as db:
        db.execute("INSERT INTO campaign VALUES (?, 'n', 'p', 'r', ?, 'throughput', 1, 1, 'draft', ?)", (id_, s.hw["id"], st.now()))
    return id_


def test_sync_is_idempotent_and_covers_the_registry(store):
    before = st.fingerprint(store.read)
    with store.write() as db:
        catalog.sync(db)
    assert st.fingerprint(store.read) == before
    assert before["candidate"]["rows"] == 864 + 3
    assert store.one("SELECT count(*) n FROM candidate WHERE eligible = 0")["n"] == 108
    assert before["decision"]["rows"] > 0


def test_changed_reference_data_is_an_error(store):
    with store.write() as db:
        db.execute("UPDATE dataset SET digest = ? WHERE id = 'ds-balanced-s101'", ("0" * 64,))
    with pytest.raises(st.StoreError, match="changed"), store.write() as db:
        catalog.sync(db)


def test_old_schema_is_upgraded_with_its_rows_and_a_backup(tmp_path):
    d = tmp_path / "d"
    d.mkdir()
    db = st._connect(d / "catalog.db")
    st.migrate(db, target=1)
    db.execute("INSERT INTO hardware VALUES ('h', 'c', '{}', 1, 'o', 0, 't', 'p')")
    db.close()
    s = st.Store(d)
    assert s.one("SELECT id FROM hardware")["id"] == "h" and s.one("SELECT count(*) n FROM job")["n"] == 0
    s.close()
    old = sqlite3.connect(d / "before-schema-2.db")
    assert old.execute("PRAGMA user_version").fetchone()[0] == 1 and old.execute("SELECT id FROM hardware").fetchone()[0] == "h"


def test_a_failing_migration_leaves_the_previous_version(tmp_path, monkeypatch):
    db = st._connect(tmp_path / "x.db")
    monkeypatch.setattr(st, "_migrations", lambda: [(1, "CREATE TABLE a (x);"), (2, "CREATE TABLE b (x); CREATE TABLE a (x);")])
    with pytest.raises(sqlite3.Error):
        st.migrate(db)
    assert db.execute("PRAGMA user_version").fetchone()[0] == 1
    assert [r[0] for r in db.execute("SELECT name FROM sqlite_master")] == ["a"]


def test_a_newer_database_is_refused(tmp_path):
    db = st._connect(tmp_path / "x.db")
    db.execute("PRAGMA user_version = 99")
    with pytest.raises(st.StoreError, match="schema 99"):
        st.migrate(db)


def test_only_one_owner(store):
    with pytest.raises(st.StoreError, match="owns"):
        st.Store(store.directory)


def test_a_failed_transaction_changes_nothing(store):
    before = st.fingerprint(store.read)
    with pytest.raises(RuntimeError), store.write() as db:
        db.execute("DELETE FROM decision WHERE 0")
        db.execute("INSERT INTO campaign VALUES ('c', 'n', 'p', 'r', ?, 'p99', 1, 1, 'draft', 't')", (store.hw["id"],))
        raise RuntimeError
    assert st.fingerprint(store.read) == before


def test_readers_cannot_write(store):
    with pytest.raises(sqlite3.OperationalError):
        store.read.execute("DELETE FROM dataset")


def test_frozen_decisions_cannot_change(store):
    for sql in ("UPDATE decision SET candidate_id = 'L001'", "DELETE FROM decision"):
        with pytest.raises(sqlite3.IntegrityError, match="frozen"), store.write() as db:
            db.execute(sql)


def test_split_leakage_is_refused_by_the_database(store):
    c = campaign(store)
    with store.write() as db:
        db.execute("UPDATE dataset SET split_group = 'g' WHERE id IN ('ds-balanced-s101', 'ds-balanced-s201')")
        db.execute("INSERT INTO assignment VALUES (?, 'ds-balanced-s101', 'L001', 'train', 'screen', NULL, NULL)", (c,))
    with pytest.raises(sqlite3.IntegrityError, match="leakage"), store.write() as db:
        db.execute("INSERT INTO assignment VALUES (?, 'ds-balanced-s201', 'L001', 'validation', 'screen', NULL, NULL)", (c,))
    with pytest.raises(sqlite3.IntegrityError, match="differs"), store.write() as db:
        db.execute("INSERT INTO assignment VALUES (?, 'ds-narrow-s201', 'L001', 'train', 'screen', NULL, NULL)", (c,))


@pytest.mark.parametrize("value, reason", [(None, None), (1.0, "but there is a value")])
def test_a_metric_is_a_value_or_a_reason(store, value, reason):
    with pytest.raises(sqlite3.IntegrityError), store.write() as db:
        db.execute("PRAGMA defer_foreign_keys = ON")
        db.execute("INSERT INTO metric VALUES ('r', 's', 'n', 'ns', ?, 1, NULL, NULL, 'measured', ?)", (value, reason))


@pytest.mark.parametrize("sql, index", [
    ("SELECT * FROM run WHERE campaign_id = 'x' AND status = 'complete' ORDER BY id DESC LIMIT 5", "run_by_campaign"),
    ("SELECT * FROM metric WHERE name = 'p99' AND run_id > 'x'", "metric_by_name"),
    ("SELECT * FROM incident WHERE run_id = 'x' ORDER BY event_ordinal", "incident_by_run"),
    ("SELECT * FROM job WHERE state = 'queued' ORDER BY id LIMIT 1", "job_by_state"),
    ("SELECT * FROM job_event WHERE job_id = 'x' AND ordinal > 3 ORDER BY ordinal", "PRIMARY KEY"),
])
def test_queries_use_their_index_and_need_no_sort(store, sql, index):
    plan = " ".join(r["detail"] for r in store.read.execute("EXPLAIN QUERY PLAN " + sql))
    assert index in plan and "SCAN" not in plan and "TEMP B-TREE" not in plan, plan


def test_pages_cover_everything_once_while_rows_are_added(store):
    ids = [campaign(store, f"cmp_{i:08d}") for i in range(25)]
    seen, cursor = [], None
    while True:
        p = store.page("campaign", {"state": "draft"}, cursor, 7, newest_first=True)
        seen += [r["id"] for r in p["items"]]
        campaign(store, f"cmp_new{len(seen):05d}")
        if (cursor := p["next_cursor"]) is None:
            break
    assert seen == ids[::-1]


def test_backup_is_consistent_while_a_writer_runs(store, tmp_path):
    stop = threading.Event()

    def write():
        i = 0
        while not stop.is_set():
            with store.write() as db:  # two rows that must always appear together
                for k in "ab":
                    db.execute("INSERT INTO campaign VALUES (?, 'n', 'p', 'r', ?, 'p99', ?, 1, 'draft', 't')", (f"cmp_{k}{i}", store.hw["id"], i))
            i += 1

    t = threading.Thread(target=write)
    t.start()
    try:
        for n in range(5):
            st.Store.copy(store.path, tmp_path / f"{n}.db")
    finally:
        stop.set()
        t.join()
    for n in range(5):
        db = sqlite3.connect(tmp_path / f"{n}.db")
        a, b = (db.execute("SELECT count(*) FROM campaign WHERE id LIKE ?", (f"cmp_{k}%",)).fetchone()[0] for k in "ab")
        assert a == b


def test_restore_matches_and_never_overwrites(store, tmp_path):
    campaign(store)
    st.Store.copy(store.path, tmp_path / "b.db")
    assert st.restore(tmp_path / "b.db", tmp_path / "new") == st.fingerprint(store.read)
    with pytest.raises(st.StoreError, match="already"):
        st.restore(tmp_path / "b.db", tmp_path / "new")


def test_a_damaged_backup_is_not_restored(store, tmp_path):
    st.Store.copy(store.path, tmp_path / "b.db")
    raw = bytearray((tmp_path / "b.db").read_bytes())
    raw[4096 * 3 : 4096 * 6] = b"\xff" * 4096 * 3
    (tmp_path / "b.db").write_bytes(raw)
    with pytest.raises((sqlite3.DatabaseError, st.StoreError)):
        st.restore(tmp_path / "b.db", tmp_path / "new")
    assert not (tmp_path / "new" / "catalog.db").exists()
