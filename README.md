# BookForge

BookForge answers one question with evidence: **which order-book memory layout should this workload use on this CPU, within this memory budget, and why?** It also aims to rebuild the same book correctly after lost, duplicated or reordered market data.

It is an offline research tool. It does not connect to a brokerage, send orders or claim trading profit.

## Status

In development. The reference books, 756 valid layouts, measurement harness, layout search, dual-line feed transport, recovery, session replay, the local service, the browser build of the core and the page over all of it work. Releases are built reproducibly and run natively or in containers. There is no public release yet. [docs/TRACEABILITY.md](docs/TRACEABILITY.md) lists every requirement with its state and evidence.

**First held-out result:** on six workload types seen during selection, the chosen layout took 0.33 to 0.94 times as long per update as the best baseline within the same memory budget. On four unseen types the fallback choice never beat the hand-tuned baseline and took up to 1.96 times as long. [Full result and cause](docs/results/selection-holdout-v1.md). Data is synthetic, on one laptop CPU.

## Quick start (Ubuntu 24.04, GCC 13, CMake 3.28, Ninja, uv)

```bash
uv sync --locked
tools/bf verify P03     # build, unit, golden and differential gates
```

Replay a trace and watch the queue change event by event:

```bash
build/debug/bf_replay tests/golden/traces/fifo_demo.jsonl --states every
```

Look at it in a browser. This also needs Node 22 and the [browser toolchain](docs/portable.md#build-and-check):

```bash
tools/bf web build && tools/bf web serve
```

`data audit` also needs the private lab fixtures; set `BF_LAB` to their location.

## Documentation

- [Design decisions](docs/adr/)
- [Recovery and readiness](docs/recovery.md)
- [Journal and time travel](docs/replay.md)
- [Engine, threads and measurement](docs/engine.md)
- [Local service: API, storage, threat model, operation](docs/service.md)
- [The page: modes, structure, tests](docs/web.md)
- [Browser build: worker, archives, parity](docs/portable.md)
- [Operations: release, containers, rollback, alerts](docs/operations.md)
- [Hardening: faults, fuzzing, soak, overload](docs/hardening.md)
- [Wire profile: supported messages and merge rules](docs/wire-profile.md)
- [Contributing: gates and invariants](CONTRIBUTING.md)

## License

[MIT](LICENSE)
