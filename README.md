# BookForge

BookForge answers one question with evidence: **which order-book memory layout should this workload use on this processor, within this memory budget, and why?** It also rebuilds the same book after lost, repeated or reordered market data, and says who may act on it.

It is an offline research tool. It does not connect to an exchange or broker, send orders or claim trading profit. All market data in it is synthetic.

**[Open the demo](https://anish2804.github.io/bookforge-demo/)**. It runs the C++ core in your browser. To see it work: choose **Recovery**, press **Record this session**, then **Next change**.

![Recovery screen: messages 101 and 102 are missing on both feed lines. Partition P is rebuilding from a snapshot, partition Q stays ready.](docs/images/recovery.png)

## Findings

Measured on one laptop, an i5-1135G7. Ratios compare time per update with the fastest baseline that fits the same memory, picked with hindsight.

- **The choice worked for known workloads.** On unseen sessions of six known kinds, the selected layout took 0.33 to 0.94 times as long.
- **It failed for new ones.** On four kinds never seen before, the fallback never beat the hand-written book and took up to 1.96 times as long. [Why](docs/case-studies/layout-search.md)
- **A second rule carries over for time, not for the slowest 1%.** On 24 further kinds it beat the fastest baseline in 21 on time per update. At p99 it won 13 and lost 10. [Result](docs/results/selection-generalization-v1.md)
- **A repaired book is not a repaired history.** After one lost message, a rule that forgets this let a trade counter act 452 times on incomplete counts. [The run, message by message](docs/case-studies/lost-message.md)
- **The engine** handles 9.0 million messages per second on one core. At half that load, half of the updates are visible within 115 ns and 99% within 0.6 µs. The target for the slowest 0.1% is missed. Over runs ten times as long the 99% point lay between 0.4 and 5.8 µs, against a target of 3 µs.

Four of sixteen performance targets are missed. The chosen layout needs 35% fewer cycles per change than the hand-written book. [All of them](docs/TRACEABILITY.md#performance-targets). [Final audit](docs/reports/BOOKFORGE-FINAL-AUDIT.md), [before and after](docs/reports/BOOKFORGE-BEFORE-AFTER.md)

## How it works

```mermaid
flowchart LR
  W[Workload and memory budget] --> F[756 valid layouts, checked and raced]
  F -->|frozen choice| P
  A[Line A] --> M[Merge by sequence] --> P[Book and state]
  B[Line B] --> M
  P --> R[Who may act]
  P --> J[Journal: go back to any moment]
```

| Part | What it does |
|---|---|
| Layout search | Generates layouts, checks each against a readable reference, races them, freezes a choice, tests it once |
| Feed and recovery | MoldUDP64 framing, a documented subset of ITCH 5.0, two lines, retransmission, snapshots, readiness per consumer |
| Time travel | Records every input. Any past state can be rebuilt byte for byte, also in the middle of a gap |
| Service and page | Local job runner with an API; nine screens over recorded evidence and the browser build |

## Quick start

Ubuntu 24.04 with GCC 13, CMake 3.28, Ninja and [uv](https://docs.astral.sh/uv/).

```bash
uv sync --locked
tools/bf verify P03     # builds, then runs the unit, golden and differential checks
build/debug/bf_replay tests/golden/traces/fifo_demo.jsonl --states every
```

The last line prints the queue after each event. For the page you also need Node 22 and the [browser toolchain](docs/portable.md#build-and-check):

```bash
tools/bf web build && tools/bf web serve
```

`tools/bf data audit` needs lab files that are not part of the repository; `BF_LAB` names their location.

## Supported

| | |
|---|---|
| Processor and system | x86-64 Linux. Tested on one laptop with Ubuntu 24.04 |
| Compilers | GCC 13, Clang 18, Emscripten 7 for the browser |
| Browsers | Chromium, Firefox and WebKit on a desktop. No phone was tested |
| Feed | [The wire profile](docs/wire-profile.md) lists each message |

## Limits

- Synthetic data and one laptop. The numbers describe that machine, the method carries over.
- Hardware counters were read for six known workloads only. They show what happened, not why.
- Not a certified feed handler and not a trading system.
- The checks for pull requests have not run on a hosted machine. The same steps pass locally in a fresh clone.

## Documentation

- [Handbook](PROJECT_DEEP_DIVE.md): the whole project, from the problem to interview questions
- Case studies: [the search](docs/case-studies/layout-search.md), [a lost message](docs/case-studies/lost-message.md), [the observer](docs/case-studies/observer.md)
- Subsystems: [engine](docs/engine.md), [recovery](docs/recovery.md), [replay](docs/replay.md), [service](docs/service.md), [page](docs/web.md), [browser build](docs/portable.md)
- Reference: [commands](docs/cli.md), [HTTP API](docs/api.md), [wire profile](docs/wire-profile.md), [decisions](docs/adr/)
- Assurance: [requirements and targets](docs/TRACEABILITY.md), [hardening](docs/hardening.md), [layout results](docs/results/selection-holdout-v1.md)
- Running it: [operations](docs/operations.md), [changes](CHANGELOG.md), [release 0.2.1](docs/releases/0.2.1.md)
- [Contributing](CONTRIBUTING.md)

## Next

1. A selection that also notices thin books with distant prices, where the second rule is slow at p99. It needs a new draw of test workloads.
2. The slowest 0.1% of updates at half load. They wait mostly for [pauses](docs/results/half-load-pauses.md), and [long runs](docs/engine.md#results) miss the 10 µs limit by a factor of about two.
3. Hardware counters for the complete engine. So far they cover the book alone.

## License

[MIT](LICENSE)
