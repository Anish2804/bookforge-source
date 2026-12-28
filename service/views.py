"""A recorded run as a live view: the time-travel tool drives it, a socket carries it.

Every frame is a complete view, so a slow client loses frames, never correctness. It learns how many
from `dropped` and can resume elsewhere with `refresh`, the position the frame shows.
"""

from __future__ import annotations

import asyncio
import json
import time
from pathlib import Path
from typing import Annotated, Literal

from fastapi import WebSocket, WebSocketDisconnect
from pydantic import BaseModel, ConfigDict, Field, TypeAdapter, ValidationError

from bflib.common import BUILD

FRAMES_PER_SECOND = 20
LIFETIME_S = 600
REPLY_S = 5
SCHEMA = "bf.view.v1"


class Play(BaseModel):
    model_config = ConfigDict(extra="forbid")
    type: Literal["play"]
    percent: Annotated[float, Field(gt=0, le=10_000, allow_inf_nan=False)] = 100


class Pause(BaseModel):
    model_config = ConfigDict(extra="forbid")
    type: Literal["pause"]


class Seek(BaseModel):
    model_config = ConfigDict(extra="forbid")
    type: Literal["seek"]
    position: Annotated[int, Field(ge=0, lt=2**53)]


class Step(BaseModel):
    model_config = ConfigDict(extra="forbid")
    type: Literal["step"]
    count: Annotated[int, Field(ge=-1000, le=1000)] = 1


COMMAND = TypeAdapter(Annotated[Play | Pause | Seek | Step, Field(discriminator="type")])


class Player:
    """One time-travel process. Commands are built from validated numbers only."""

    def __init__(self, process: asyncio.subprocess.Process):
        self._process = process
        self._lock = asyncio.Lock()

    @classmethod
    async def open(cls, journal: Path) -> tuple[Player, dict]:
        process = await asyncio.create_subprocess_exec(str(BUILD / "release/bf_timetravel"), "shell", str(journal), stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE,
                                                       stderr=asyncio.subprocess.DEVNULL, limit=1 << 20)
        player = cls(process)
        try:
            return player, await player._reply()
        except BaseException:
            await player.close()
            raise

    async def _reply(self) -> dict:
        while True:
            line = await asyncio.wait_for(self._process.stdout.readline(), REPLY_S)
            if not line or line.startswith(b"error"):
                raise RuntimeError("the replay tool refused a command")
            if "partitions" in (state := json.loads(line)):  # step also prints the transitions it passed
                return state

    async def ask(self, command: str) -> dict:
        async with self._lock:
            self._process.stdin.write(command.encode() + b"\n")
            await self._process.stdin.drain()
            return await self._reply()

    async def close(self) -> None:
        if self._process.returncode is None:
            self._process.kill()
        await self._process.wait()


async def stream(socket: WebSocket, journal: Path, inputs: int, end_ns: int, start: int, count) -> None:
    """Runs until the client leaves, the lifetime ends or the replay tool fails."""
    player, state = await Player.open(journal)
    try:
        if start:
            state = await player.ask(f"seek {min(start, inputs)}")
        await _serve(socket, player, state, inputs, end_ns, count)
    except (WebSocketDisconnect, RuntimeError, asyncio.TimeoutError) as e:
        if not isinstance(e, WebSocketDisconnect):
            await _close(socket, 1011, "replay failed")
    finally:
        await player.close()


async def _close(socket: WebSocket, code: int, reason: str) -> None:
    try:
        await asyncio.wait_for(socket.close(code, reason), 2)
    except (RuntimeError, asyncio.TimeoutError, WebSocketDisconnect):
        pass  # already gone


async def _serve(socket: WebSocket, player: Player, state: dict, inputs: int, end_ns: int, count) -> None:
    percent, latest, sequence, dropped = 0.0, state, 0, 0
    virtual: float | None = None  # playback clock; None restarts it from the current view
    fresh, deadline = asyncio.Event(), time.monotonic() + LIFETIME_S
    fresh.set()

    def show(new: dict) -> None:
        nonlocal latest, dropped, sequence
        if fresh.is_set():
            dropped += 1
            count("dropped")
        latest = new
        sequence += 1
        fresh.set()

    async def send() -> None:
        while True:
            await fresh.wait()
            fresh.clear()
            await socket.send_json({"schema": SCHEMA, "source": "recorded", "clock": "session_receive_ns", "sequence": sequence, "dropped": dropped, "refresh": latest["position"], "inputs": inputs, "playing": percent > 0, "percent": percent, "view": latest})
            count("sent")

    async def play() -> None:
        nonlocal percent
        nonlocal virtual
        last = time.monotonic()
        while True:
            await asyncio.sleep(1 / FRAMES_PER_SECOND)
            t = time.monotonic()
            if percent == 0:
                last = t
                continue
            virtual = (float(latest["at_ns"]) if virtual is None else virtual) + (t - last) * 1e9 * percent / 100
            last = t
            new = await player.ask(f"time {int(min(virtual, end_ns + 1e9))}")
            if new["position"] >= inputs:
                percent = 0.0
            if new["position"] != latest["position"]:
                show(new)
            elif percent == 0:
                show(new)

    async def listen() -> None:
        nonlocal percent, virtual
        while True:
            text = await socket.receive_text()
            try:
                command = COMMAND.validate_json(text)
            except ValidationError:
                await _close(socket, 1008, "invalid command")
                return
            virtual = None
            if isinstance(command, Play):
                percent = command.percent
            elif isinstance(command, Pause):
                percent = 0.0
                show(latest)
            else:
                percent = 0.0
                target = command.position if isinstance(command, Seek) else latest["position"] + command.count
                show(await player.ask(f"seek {max(0, min(target, inputs))}"))

    async def expire() -> None:
        await asyncio.sleep(deadline - time.monotonic())
        await _close(socket, 1001, "session time limit; reconnect with refresh")

    tasks = [asyncio.create_task(t()) for t in (send, play, listen, expire)]
    try:
        done, _ = await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
        for t in done:
            t.result()
    finally:
        for t in tasks:
            t.cancel()
        await asyncio.gather(*tasks, return_exceptions=True)
