"""A running engine as a live view. The engine's observer sends datagrams to a private socket; the newest one goes to every page.

The engine never waits for this process, and a view never decides anything: it is a sample of what the engine published.
"""

from __future__ import annotations

import asyncio
import contextlib
import logging
import socket
from collections.abc import Callable
from pathlib import Path
from typing import Annotated, Literal

from fastapi import WebSocket, WebSocketDisconnect
from pydantic import BaseModel, ConfigDict, Field, ValidationError

LIFETIME_S = 600
LARGEST = 1024
PER_WAKE = 64  # a flood of datagrams must not starve the event loop
log = logging.getLogger("bookforge.live")

Count = Annotated[int, Field(ge=0, lt=2**53)]
Level = tuple[Annotated[int, Field(gt=-(2**53), lt=2**53)], Count]


class LiveView(BaseModel):
    model_config = ConfigDict(extra="forbid", strict=True)
    schema_: Annotated[Literal["bf.live.v1"], Field(alias="schema")]
    engine: Count
    sequence: Count
    sent_ms: Annotated[float, Field(ge=0, allow_inf_nan=False)]
    next: Count
    generation: Count
    state: Annotated[str, Field(pattern=r"^[A-Z]{4,10}$")]
    bid: Level | None
    ask: Level | None
    offered: Count
    dropped: Count
    refused: Count
    ended: bool


class LiveFeed:
    def __init__(self, path: Path, count: Callable[[str], None]):
        self.path, self.count = path, count
        self.latest: str | None = None
        self._changed = asyncio.Event()
        self._socket: socket.socket | None = None

    def open(self) -> None:
        """Belongs to the event loop that calls it. The caller's umask keeps the socket private."""
        s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM | socket.SOCK_NONBLOCK)
        try:
            with contextlib.suppress(FileNotFoundError):
                if self.path.is_socket():
                    self.path.unlink()  # left by a service that was killed; a second service cannot get here, its port is taken
            s.bind(str(self.path))
        except OSError as e:
            s.close()
            log.warning("no live views: the socket cannot be opened", extra={"reason": e.strerror or str(e)})
            return
        self._socket = s
        asyncio.get_running_loop().add_reader(s.fileno(), self._take)

    def close(self) -> None:
        if self._socket:
            asyncio.get_running_loop().remove_reader(self._socket.fileno())
            self._socket.close()
            self.path.unlink(missing_ok=True)
            self._socket = None

    def _take(self) -> None:
        for _ in range(PER_WAKE):
            try:
                data = self._socket.recv(LARGEST + 1)
            except BlockingIOError:
                return
            try:
                view = LiveView.model_validate_json(data)
            except ValidationError:
                self.count("refused")
                continue
            self.latest = view.model_dump_json(by_alias=True)
            changed, self._changed = self._changed, asyncio.Event()
            changed.set()

    async def stream(self, socket: WebSocket, closing: asyncio.Event) -> None:
        async def send() -> None:
            shown = None
            while True:
                changed = self._changed  # taken before the comparison, so no change is missed
                if self.latest is not None and self.latest is not shown:
                    shown = self.latest
                    await socket.send_text(shown)
                    self.count("sent")
                else:
                    await changed.wait()

        async def listen() -> None:
            await socket.receive_text()
            await socket.close(1008, "this view takes no commands")

        async def expire() -> None:
            with contextlib.suppress(asyncio.TimeoutError):
                await asyncio.wait_for(closing.wait(), LIFETIME_S)
            await socket.close(1001, "session time limit or shutdown; connect again")

        tasks = [asyncio.create_task(t()) for t in (send, listen, expire)]
        try:
            done, _ = await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
            with contextlib.suppress(WebSocketDisconnect, RuntimeError):
                for t in done:
                    t.result()
        finally:
            for t in tasks:
                t.cancel()
            await asyncio.gather(*tasks, return_exceptions=True)
