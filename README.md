# BookForge

BookForge answers one question with evidence: **which order-book memory layout should this workload use on this CPU, within this memory budget, and why?** It also aims to rebuild the same book correctly after lost, duplicated or reordered market data.

It is an offline research tool. It does not connect to a brokerage, send orders or claim trading profit.

## Status

In development. [docs/TRACEABILITY.md](docs/TRACEABILITY.md) lists every requirement with its real state and evidence. No performance number is published until it can be reproduced from a committed run.

## Quick start (Ubuntu 24.04, GCC 13, CMake 3.28, Ninja, uv)

```bash
uv sync --locked
tools/bf verify P03     # build, unit, golden and differential gates
```

Replay a trace and watch the queue change event by event:

```bash
build/debug/bf_replay tests/golden/traces/fifo_demo.jsonl --states every
```

`data audit` also needs the private lab fixtures; set `BF_LAB` to their location.
