"""The built page as files in memory. The static server and the local service both send it."""

from __future__ import annotations

from pathlib import Path

from .common import BUILD

SITE = BUILD / "web"
TYPES = {".html": "text/html; charset=utf-8", ".js": "text/javascript", ".mjs": "text/javascript", ".css": "text/css", ".json": "application/json", ".wasm": "application/wasm",
         ".svg": "image/svg+xml", ".csv": "text/csv", ".txt": "text/plain; charset=utf-8", ".md": "text/plain; charset=utf-8", ".sh": "text/plain; charset=utf-8"}
# The policy of the meta element in web/index.html, plus what only a header can say.
POLICY = ("default-src 'none'; script-src 'self' 'wasm-unsafe-eval'; worker-src 'self'; connect-src 'self'; style-src 'self'; img-src 'self' data: blob:; base-uri 'none'; "
          "form-action 'none'; frame-ancestors 'none'")


def files(directory: Path = SITE) -> dict[str, tuple[bytes, str]]:
    """URL path to content and type. Empty when the page is not built. A request can only name one of these keys."""
    if not (directory / "index.html").is_file():
        return {}
    out = {"/" + p.relative_to(directory).as_posix(): (p.read_bytes(), TYPES.get(p.suffix, "application/octet-stream"))
           for p in directory.rglob("*") if p.is_file() and ".vite" not in p.parts}
    return out | {"/": out["/index.html"]}


def cache(path: str) -> str:
    """Names under assets/ contain a content hash."""
    return "public, max-age=31536000, immutable" if path.startswith("/assets/") else "no-cache"
