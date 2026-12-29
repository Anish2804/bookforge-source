"""The catalog database: migrations, one writer, bounded reads, backup and restore.

Durability: WAL with synchronous=FULL, so a committed change survives power loss as far as the disk
honours a sync. Results can also be rebuilt from their manifests; drafts and job history cannot, which
is what backups are for.
"""

from __future__ import annotations

import base64
import binascii
import contextlib
import fcntl
import hashlib
import json
import os
import re
import sqlite3
import threading
import time
from collections.abc import Iterator
from pathlib import Path
from typing import Any

MIGRATIONS = Path(__file__).parent / "migrations"
BUSY_MS = 5000
TABLES = ("dataset", "hardware", "candidate", "campaign", "assignment", "decision", "job", "job_event", "run", "metric", "artifact", "incident")


class StoreError(Exception):
    pass


class BadCursor(Exception):
    pass


def now() -> str:
    t = time.time_ns() // 1_000_000
    return time.strftime("%Y-%m-%dT%H:%M:%S", time.gmtime(t // 1000)) + f".{t % 1000:03d}Z"


def new_id(prefix: str) -> str:
    """Sortable by creation time, so listing order needs no second column."""
    return f"{prefix}_{time.time_ns() // 1000:014x}{os.urandom(5).hex()}"


def canonical(value: Any) -> str:
    return json.dumps(value, sort_keys=True, separators=(",", ":"), allow_nan=False)


def digest(value: Any) -> str:
    return hashlib.sha256(canonical(value).encode()).hexdigest()


def _migrations() -> list[tuple[int, str]]:
    found = sorted((int(m[1]), p.read_text()) for p in MIGRATIONS.glob("*.sql") if (m := re.match(r"(\d{4})_", p.name)))
    if [v for v, _ in found] != list(range(1, len(found) + 1)):
        raise StoreError("migration files are not numbered consecutively")
    return found


def _connect(path: Path, *, read_only: bool = False) -> sqlite3.Connection:
    db = sqlite3.connect(path, timeout=BUSY_MS / 1000, isolation_level=None, check_same_thread=False)
    db.row_factory = sqlite3.Row
    db.execute("PRAGMA foreign_keys = ON")
    db.execute("PRAGMA trusted_schema = OFF")
    if read_only:
        db.execute("PRAGMA query_only = ON")
    else:
        db.execute("PRAGMA journal_mode = WAL")
        db.execute("PRAGMA synchronous = FULL")
    return db


def migrate(db: sqlite3.Connection, target: int | None = None) -> int:
    """Applies each missing migration in its own transaction. Refuses a database from a newer version."""
    steps = _migrations()
    version = db.execute("PRAGMA user_version").fetchone()[0]
    if version > len(steps):
        raise StoreError(f"the catalog has schema {version}; this version knows {len(steps)}")
    for number, sql in steps[version : target or len(steps)]:
        try:
            db.executescript(f"BEGIN IMMEDIATE;\n{sql}\nPRAGMA user_version = {number};\nCOMMIT;")
        except sqlite3.Error:
            if db.in_transaction:
                db.execute("ROLLBACK")
            raise
    return db.execute("PRAGMA user_version").fetchone()[0]


def check(db: sqlite3.Connection) -> None:
    if (r := db.execute("PRAGMA integrity_check").fetchone()[0]) != "ok":
        raise StoreError(f"integrity check: {r}")
    if (r := db.execute("PRAGMA foreign_key_check").fetchone()) is not None:
        raise StoreError(f"broken reference in {r[0]}")


def fingerprint(db: sqlite3.Connection) -> dict[str, dict]:
    """Row count and content digest of every table."""
    out = {}
    for t in TABLES:
        columns = [r["name"] for r in db.execute("SELECT name, pk FROM pragma_table_info(?)", (t,))]
        h, n = hashlib.sha256(), 0
        for row in db.execute(f"SELECT * FROM {t} ORDER BY {', '.join(columns)}"):  # names come from TABLES and the schema
            h.update(canonical(list(row)).encode() + b"\n")
            n += 1
        out[t] = {"rows": n, "sha256": h.hexdigest()}
    return out


class Store:
    """Exactly one process may own a data directory; the lock is held for the store's lifetime."""

    def __init__(self, directory: Path):
        self.directory = directory
        directory.mkdir(parents=True, exist_ok=True, mode=0o700)
        self.path = directory / "catalog.db"
        self._lock_file = open(directory / "owner.lock", "w")  # noqa: SIM115
        try:
            fcntl.flock(self._lock_file, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            self._lock_file.close()
            raise StoreError("another service owns this data directory") from None
        existing = self.path.exists()
        self._writer = _connect(self.path)
        version = self._writer.execute("PRAGMA user_version").fetchone()[0]
        if existing and 0 < version < len(_migrations()):
            self.copy(self.path, directory / f"before-schema-{version + 1}.db")
        migrate(self._writer)
        self._write_lock = threading.Lock()
        self._local = threading.local()
        self._readers: list[sqlite3.Connection] = []

    @contextlib.contextmanager
    def write(self) -> Iterator[sqlite3.Connection]:
        with self._write_lock:
            self._writer.execute("BEGIN IMMEDIATE")
            try:
                yield self._writer
            except BaseException:
                self._writer.execute("ROLLBACK")
                raise
            self._writer.execute("COMMIT")

    @property
    def read(self) -> sqlite3.Connection:
        """One read-only connection per thread."""
        db = getattr(self._local, "db", None)
        if db is None:
            db = self._local.db = _connect(self.path, read_only=True)
            with self._write_lock:
                self._readers.append(db)
        return db

    def one(self, sql: str, *args: Any) -> sqlite3.Row | None:
        return self.read.execute(sql, args).fetchone()

    def all(self, sql: str, *args: Any) -> list[sqlite3.Row]:
        return self.read.execute(sql, args).fetchall()

    def page(self, table: str, where: dict[str, Any], cursor: str | None, limit: int, *, newest_first: bool) -> dict:
        """Rows after the cursor in id order. Table and column names come from code, never from a request."""
        clauses, args = [], []
        for column, value in where.items():
            if value is not None:
                clauses.append(f"{column} = ?")
                args.append(value)
        total = self.read.execute(f"SELECT count(*) FROM {table}" + (" WHERE " + " AND ".join(clauses) if clauses else ""), args).fetchone()[0]
        scope = digest([table, {k: v for k, v in where.items() if v is not None}])[:16]
        if cursor is not None:
            clauses.append("id < ?" if newest_first else "id > ?")
            args.append(_decode_cursor(cursor, scope))
        sql = f"SELECT * FROM {table}" + (" WHERE " + " AND ".join(clauses) if clauses else "") + f" ORDER BY id {'DESC' if newest_first else 'ASC'} LIMIT ?"
        rows = self.read.execute(sql, [*args, limit + 1]).fetchall()
        more = len(rows) > limit
        return {"items": rows[:limit], "total": total, "next_cursor": _encode_cursor(rows[limit - 1]["id"], scope) if more else None}

    @staticmethod
    def copy(path: Path, target: Path) -> None:
        """A consistent backup, safe while the service runs, published only when it is complete and sound."""
        if not path.is_file():
            raise StoreError("there is no catalog to back up")
        partial = target.with_suffix(".partial")
        partial.unlink(missing_ok=True)
        source = _connect(path, read_only=True)
        copy = sqlite3.connect(partial)
        try:
            source.backup(copy)
            check(copy)
            copy.execute("PRAGMA journal_mode = DELETE")  # one plain file, so that it also opens where nothing can be written
        finally:
            copy.close()
            source.close()
        with open(partial, "rb") as f:
            os.fsync(f.fileno())
        partial.replace(target)

    def close(self) -> None:
        with self._write_lock:
            for db in self._readers:
                db.close()
            self._writer.close()
        self._lock_file.close()


def restore(backup: Path, directory: Path) -> dict[str, dict]:
    """Rebuilds a data directory's catalog from a backup. Never overwrites an existing catalog."""
    target = directory / "catalog.db"
    if target.exists():
        raise StoreError("the target already holds a catalog")
    source = sqlite3.connect(f"{backup.absolute().as_uri()}?mode=ro", uri=True)
    try:
        if source.execute("PRAGMA user_version").fetchone()[0] == 0:
            raise StoreError(f"{backup} holds no catalog")
        directory.mkdir(parents=True, exist_ok=True, mode=0o700)
        partial = directory / "catalog.partial"
        partial.unlink(missing_ok=True)
        copy = _connect(partial)
        try:
            source.backup(copy)
            migrate(copy)
            check(copy)
            result = fingerprint(copy)
            copy.execute("PRAGMA journal_mode = DELETE")  # folds the log into the file before it is renamed
        finally:
            copy.close()
    finally:
        source.close()
    partial.replace(target)
    return result


def _encode_cursor(last: str, scope: str) -> str:
    return base64.urlsafe_b64encode(canonical([1, scope, last]).encode()).decode().rstrip("=")


def _decode_cursor(text: str, scope: str) -> str:
    try:
        version, found, last = json.loads(base64.b64decode(text + "=" * (-len(text) % 4), altchars=b"-_", validate=True))
    except (ValueError, binascii.Error, TypeError, RecursionError):
        raise BadCursor("the cursor is malformed") from None
    if version != 1 or found != scope or not isinstance(last, str):
        raise BadCursor("the cursor belongs to another listing")
    return last
