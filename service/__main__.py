"""Starts the service on loopback, and maintains its data directory while it is stopped."""

from __future__ import annotations

import argparse
import json
import logging
import os
import socket
import sqlite3
import sys
from pathlib import Path
from typing import Any

sys.path[:0] = [str(Path(__file__).resolve().parents[1] / "tools"), str(Path(__file__).resolve().parents[1])]

import uvicorn  # noqa: E402
from bflib.common import ARTIFACTS, CONTAINER, BfError  # noqa: E402

from service import catalog  # noqa: E402
from service.app import create_app  # noqa: E402
from service.security import Session, session_path  # noqa: E402
from service.store import Store, StoreError, now, restore  # noqa: E402

DEFAULT_PORT = 8733
SEND_BUFFER = 128 << 10  # per connection; bounds how many stale frames queue for a client that stopped reading
LOG_FIELDS = ("request_id", "trace_id", "job_id", "run_id", "method", "route", "status", "ms", "state", "reason", "attempt", "runs")


class JsonLines(logging.Formatter):
    """Only known fields are written, so a request value cannot reach the log by accident."""

    def format(self, r: logging.LogRecord) -> str:
        out: dict[str, Any] = {"at": now(), "level": r.levelname.lower(), "logger": r.name, "message": r.getMessage()}
        out |= {k: v for k in LOG_FIELDS if (v := getattr(r, k, None)) is not None}
        if r.exc_info:
            out["exception"] = self.formatException(r.exc_info)
        return json.dumps(out)


class Server(uvicorn.Server):
    """Tells open streams to finish as soon as a signal arrives; otherwise shutdown would wait for them."""

    def handle_exit(self, sig: int, frame: Any) -> None:
        self.closing()
        super().handle_exit(sig, frame)

    def closing(self) -> None:
        self.config.app.state.service.closing.set()


def serve(directory: Path, port: int, session_file: Path | None, bind: str, names: tuple[str, ...], scrape_file: Path | None) -> None:
    handler = logging.StreamHandler(sys.stderr)
    handler.setFormatter(JsonLines())
    logging.basicConfig(level=logging.INFO, handlers=[handler], force=True)
    os.umask(0o077)
    # The protocol is explicit because asyncio disables Nagle only on sockets that name it. Without
    # that, a reply waits about 40 ms for the client's delayed acknowledgement.
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM, socket.IPPROTO_TCP)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, SEND_BUFFER)
    listener.bind((bind, port))
    port = listener.getsockname()[1]
    session = Session()
    app = create_app(directory, session, port, names)
    path = session_file or session_path(port)
    session.publish(path, scrape_file)
    config = uvicorn.Config(app, log_config=None, access_log=False, server_header=False, proxy_headers=False, timeout_graceful_shutdown=8, timeout_keep_alive=15, ws_max_size=4096,
                            ws_ping_interval=20, ws_ping_timeout=20, ws_per_message_deflate=False)
    print(json.dumps({"url": f"http://127.0.0.1:{port}", "session_file": str(path)}), flush=True)
    Server(config).run(sockets=[listener])


def parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(prog="tools/bf service")
    p.add_argument("--data", type=Path, default=ARTIFACTS / "service", help="data directory")
    sub = p.add_subparsers(dest="action", required=True)
    r = sub.add_parser("run", help="serve API v1 on 127.0.0.1 until interrupted")
    r.add_argument("--port", type=int, default=DEFAULT_PORT, help="0 picks a free port")
    r.add_argument("--session-file", type=Path, help="where to write the private session token")
    r.add_argument("--scrape-token-file", type=Path, help="where to write a token that can only read /metrics")
    r.add_argument("--also-host", action="append", default=[], metavar="NAME", help="accept this name in the Host header, for a monitor in another container")
    b = sub.add_parser("backup", help="copy the catalog; works while the service runs")
    b.add_argument("target", type=Path)
    x = sub.add_parser("restore", help="create a data directory's catalog from a backup")
    x.add_argument("backup", type=Path)
    sub.add_parser("rebuild", help="add results that manifests hold and the catalog lacks, for example after a restore")
    return p


def main(argv: list[str]) -> int:
    args = parser().parse_args(argv)
    try:
        if args.action == "run":
            serve(args.data, args.port, args.session_file, "0.0.0.0" if CONTAINER else "127.0.0.1", tuple(args.also_host), args.scrape_token_file)
        elif args.action == "backup":
            Store.copy(args.data / "catalog.db", args.target)
            print(f"backup: {args.target}")
        elif args.action == "restore":
            print(json.dumps(restore(args.backup, args.data), indent=2))
        else:
            store = Store(args.data)
            try:
                with store.write() as db:
                    print(json.dumps(catalog.rebuild(args.data, db), indent=2))
            finally:
                store.close()
    except (StoreError, BfError, OSError, sqlite3.Error) as e:
        print(f"service: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
