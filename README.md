# BookForge

BookForge answers one question with evidence: **which order-book memory layout should this workload use on this processor, within this memory budget, and why?** It also rebuilds the same book after lost, repeated or reordered market data, and says who may act on it.

It is an offline research tool in C++23. It does not connect to an exchange or broker, send orders or claim trading profit. All market data in it is synthetic.

**[Open the demo](https://anish2804.github.io/bookforge-demo/)**. It runs the C++ core in your browser. To see it work: choose **Recovery**, press **Record this session**, then **Next change**.

![Recovery screen: messages 101 to 104 have not arrived. Partition P is suspect and its users are paused, partition Q stays ready.](docs/images/recovery.png)

[Problem](#the-problem) · [Findings](#findings) · [Performance](#performance) · [How it works](#how-it-works) · [Quick start](#quick-start) · [Testing](#testing) · [Repository](#repository) · [Limits](#limits) · [Documentation](#documentation)

## The problem

An exchange sends a stream of small messages: an order was added, reduced, deleted or replaced. A trading firm replays them into its own copy of the order book. That copy can fail in two ways.

- **It is slow.** Each message must find an order, change it, update a price level and keep the best price. How the book lies in memory decides how long that takes.
- **It is wrong.** The messages arrive as datagrams, which can be lost, repeated or reordered. After one lost cancellation the book still shows an order that no longer exists, and nothing looks broken.

BookForge searches for the layout and guards the copy. New words are explained in the [handbook](PROJECT_DEEP_DIVE.md#words-used-here).

## Findings

Measured on one laptop, an i5-1135G7. Ratios compare time per update with the fastest baseline that fits the same memory, picked with hindsight.

- **The choice worked for known workloads.** On unseen sessions of six known kinds, the selected layout took 0.33 to 0.94 times as long.
- **It failed for new ones.** On four kinds never seen before, the fallback never beat the hand-written book and took up to 1.96 times as long. [Why](docs/case-studies/layout-search.md)
- **A second rule carries over for time, not for the slowest 1%.** On 24 further kinds it beat the fastest baseline in 21 on time per update. At p99 it won 13 and lost 10. [Result](docs/results/selection-generalization-v1.md)
- **A repaired book is not a repaired history.** After one lost message, a rule that forgets this let a trade counter act 452 times on incomplete counts. [The run, message by message](docs/case-studies/lost-message.md)
- **The engine** handles 8.9 million messages per second on one core. At half that load, half of the updates are visible within 115 ns and 99% within 0.7 µs. The target for the slowest 0.1% is missed. Over runs ten times as long the 99% point lay between 0.4 and 5.8 µs, against a target of 3 µs.

## Performance

Every limit was fixed before its run. Four of sixteen performance targets are missed.

| Target | Measured | |
|---|---|---|
| Datagram to published view at half load: p99 3 µs, p99.9 10 µs | p50 115 ns, p99 0.7 µs, p99.9 14.5 µs | Missed at p99.9 |
| Local UDP, p99 at most 100 µs | 4.8 µs at 250,000 datagrams/s | Met |
| 1.6 times on two cores, 2.5 times on four | 1.84x on two cores, 2.77x on four | Met |
| 10% fewer cycles per change in the declared workload | The chosen layout needs 35% fewer cycles per change than the hand-written book | Met |
| At most 128 bytes per live order | 125.8 for the engine book, 83.9 for the hand-written book, at 50,000 of 65,536 orders | Met |
| Recovery p99 at most 1 ms | p99 68.7 µs over 4,000 gaps of 1 to 64 messages | Met |
| Return to any moment, p95 below 100 ms | p99 6.1 ms over 1,000 seeks | Met |
| An observer adds at most 2% at p99 | p99 15.0 times higher at half load | Missed |
| Chosen layout within 5% of the best at p99, unseen workloads | In 6 of 10 | Missed |
| Journal takes in 1.25 times 1 M messages/s | 0.48 times on a drive tired from writing, otherwise 1.63 or more | Missed |

[All sixteen with their evidence](docs/TRACEABILITY.md#performance-targets), [before and after](docs/reports/BOOKFORGE-BEFORE-AFTER.md), [what the engine does with its time](docs/engine.md#results).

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

Decisions that shaped it:

- **Layouts are chosen at compile time**, so an update runs without virtual calls or allocations. [ADR 2](docs/adr/0002-compile-time-layouts.md)
- **One thread owns a partition.** Nothing else writes its state, so the hot path needs no lock. [ADR 7](docs/adr/0007-single-writer-engine.md)
- **The journal records inputs, not states.** The same inputs give the same bytes. [ADR 6](docs/adr/0006-record-inputs-not-states.md)
- **The choice is committed before the test data is touched**, and a failed test stays published. [ADR 4](docs/adr/0004-data-and-splits.md)

### The page

| Order book | Memory inspector |
|---|---|
| ![Order book after event 500: ten bid and ten ask levels with their quantities, best bid 2,047, best ask 2,050.](docs/images/book.png) | ![Memory inspector: one execution changes nine fields in five cache lines, one of them shown byte by byte.](docs/images/memory.png) |
| Each price, queue and trade leads back to its event | The bytes one event changes, in any of 108 layout programs |

## Quick start

Ubuntu 24.04 with GCC 13, CMake 3.28, Ninja and [uv](https://docs.astral.sh/uv/). A fresh clone passes the first gate in about a minute.

```bash
uv sync --locked
tools/bf verify P03     # builds, then runs the unit, golden and differential checks
build/debug/bf_replay tests/golden/traces/fifo_demo.jsonl --states every
```

The last line prints the queue after each event.

| To | Run |
|---|---|
| Look into a recorded burst of losses | `tools/bf replay shell` |
| Run the two-line feed over loopback | `tools/bf lab network` |
| Time the hand-written book, on mains power | `tools/bf bench baseline --workload W2` |
| Start the local service with its page | `tools/bf service run` |
| See every command | `tools/bf --help`, or [the list](docs/cli.md) |

The page needs Node 22 and the [browser toolchain](docs/portable.md#build-and-check):

```bash
tools/bf web build && tools/bf web serve     # http://127.0.0.1:8734/
```

`tools/bf data audit` needs lab files that are not part of the repository; `BF_LAB` names their location. Packages, containers and rollback are described in [operations](docs/operations.md).

## Testing

| Check | Scope |
|---|---|
| Two references | A readable C++ book and an independent Python model, compared after every event. Three traces were worked out by hand |
| Recovery | Disturbed runs judged by a separate program: no unsafe decision in 11.8 million checks |
| Coverage | 99.57% of core lines, 89.62% of branches |
| Fuzzing | 921 million inputs to eight parsers, no failure |
| Soak | Two hours with faults and restarts, 737 million messages, every checked state correct |
| Planted defects | 30 of 30 caught |
| Browser | Nine screens in Chromium, Firefox and WebKit, with keyboard and accessibility rules |
| Release | Two clean builds must be identical. A final audit recomputes the results from raw data |

`tools/bf verify PNN` runs the gate of a phase and every earlier one whose sources changed. [What each phase checks](evidence/README.md), [testing in detail](docs/reports/BOOKFORGE-TESTING-REPORT.md)

## Repository

| Path | Content |
|---|---|
| `include/bookforge`, `src` | The core library in C++23 |
| `apps`, `bench` | Native programs, timer kernel and hand-written baselines |
| `forge` | Layout registry, build, race and selection |
| `reference` | The Python reference and the recovery judge. They share no code with the core |
| `service` | API, catalog and job runner |
| `wasm`, `web` | Browser build and the page, in React and TypeScript |
| `tools` | `tools/bf`, one command for building, testing, measuring and releasing |
| `configs` | Workloads, data splits and measurement protocols |
| `tests` | Unit, golden, service and fuzz tests |
| `evidence` | Results with command, commit and machine. [How to read them](evidence/README.md) |
| `deploy` | Containers, monitoring and alerts |
| `docs` | [Documentation](docs/README.md) |

## Supported

| | |
|---|---|
| Processor and system | x86-64 Linux. Tested on one laptop with Ubuntu 24.04 |
| Compilers | GCC 13, Clang 18, Emscripten 7 for the browser |
| Browsers | Chromium, Firefox and WebKit on a desktop. No phone was tested |
| Feed | [The wire profile](docs/wire-profile.md) lists each message |

## Limits

- Synthetic data and one laptop. The numbers describe that machine, the method carries over.
- The network was loopback. No second host, network card timestamps or exchange session.
- Hardware counters were read for the books on six known workloads and for the engine on one. They show what happened, not why.
- Not a certified feed handler and not a trading system.
- The checks for pull requests have not run on a hosted machine. The same steps pass locally in a fresh clone.

[Remaining limitations](docs/reports/BOOKFORGE-REMAINING-LIMITATIONS.md) says what each gap would need.

## Documentation

| For | Read |
|---|---|
| The whole project in one document | [Handbook](PROJECT_DEEP_DIVE.md) |
| Three problems and how they were solved | [The search](docs/case-studies/layout-search.md), [a lost message](docs/case-studies/lost-message.md), [the observer](docs/case-studies/observer.md) |
| How a part works | [Engine](docs/engine.md), [recovery](docs/recovery.md), [replay](docs/replay.md), [service](docs/service.md), [page](docs/web.md), [browser build](docs/portable.md) |
| Whether to believe it | [Requirements and targets](docs/TRACEABILITY.md), [hardening](docs/hardening.md), [final audit](docs/reports/BOOKFORGE-FINAL-AUDIT.md) |
| Everything else | [Index](docs/README.md), [changes](CHANGELOG.md), [release 0.2.2](docs/releases/0.2.2.md) |

## Next

1. A selection that also notices thin books with distant prices, where the second rule is slow at p99. It needs a new draw of test workloads.
2. The slowest 0.1% of updates at half load. They wait mostly for [pauses](docs/results/half-load-pauses.md), and [long runs](docs/engine.md#results) miss the 10 µs limit by a factor of about two.

## About this copy

Development happens in a private repository. This one holds its history up to release 0.2.1, unchanged, and everything after that in one commit, made from development commit 63b2b91. The later commits are left out because their merges carry a private mail address. Commit numbers in `evidence/` that are missing here belong to them. The owner's interview notes are not part of the current files.

The selection was committed before its test data was touched. The unit tests check that against this history. The project was written with Claude, an AI assistant, as the commits say.

## Contributing

[CONTRIBUTING.md](CONTRIBUTING.md) has the setup, the gates and the invariants a change must keep.

## License

[MIT](LICENSE)
