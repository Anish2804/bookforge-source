"""Local session: who may call the service, and from which page.

The service listens on loopback, which other programs and any web page in the user's browser can also
reach. A random token in a private file identifies the user. The Host and Origin checks keep a
foreign page, including one behind a rebound DNS name, from using the browser's cookie.
"""

from __future__ import annotations

import hashlib
import hmac
import json
import os
import secrets
import threading
import time
from pathlib import Path

COOKIE = "bookforge_session"
LIFETIME_S = 12 * 3600


def session_path(port: int) -> Path:
    base = os.environ.get("XDG_RUNTIME_DIR") or f"/run/user/{os.getuid()}"
    return Path(base) / "bookforge" / f"session-{port}.json"


class Session:
    def __init__(self, lifetime_s: float = LIFETIME_S):
        self._token = secrets.token_urlsafe(32)
        self.expires = time.time() + lifetime_s
        self._scrape = secrets.token_urlsafe(32)  # reads /metrics and nothing else
        self._paths: list[Path] = []

    def publish(self, path: Path, scrape_path: Path | None = None) -> None:
        """Called once the port and the data directory are ours, so a second instance cannot replace this file."""
        self._write(path, json.dumps({"token": self._token, "expires_unix": int(self.expires)}))
        if scrape_path:
            self._write(scrape_path, self._scrape)

    def _write(self, path: Path, text: str) -> None:
        path.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
        path.unlink(missing_ok=True)
        fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o600)
        with os.fdopen(fd, "w") as f:
            f.write(text)
        self._paths.append(path)

    def valid(self, token: str | None) -> bool:
        return token is not None and time.time() < self.expires and hmac.compare_digest(token.encode(), self._token.encode())

    @property
    def csrf(self) -> str:
        """Bound to the session but useless as one, so a page may hold it."""
        return hashlib.sha256(b"csrf:" + self._token.encode()).hexdigest()

    def valid_csrf(self, value: str | None) -> bool:
        return value is not None and hmac.compare_digest(value.encode(), self.csrf.encode())

    def valid_scrape(self, token: str | None) -> bool:
        return token is not None and time.time() < self.expires and hmac.compare_digest(token.encode(), self._scrape.encode())

    def end(self) -> None:
        self.expires = 0
        for path in self._paths:
            path.unlink(missing_ok=True)


class Bucket:
    """Token bucket: `burst` at once, refilled at `rate` per second."""

    def __init__(self, rate: float, burst: int):
        self._rate, self._burst = rate, burst
        self._level, self._at = float(burst), time.monotonic()
        self._lock = threading.Lock()

    def take(self) -> bool:
        with self._lock:
            t = time.monotonic()
            self._level = min(self._burst, self._level + (t - self._at) * self._rate)
            self._at = t
            if self._level < 1:
                return False
            self._level -= 1
            return True
