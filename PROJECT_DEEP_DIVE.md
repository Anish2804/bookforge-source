# BookForge handbook

The whole project in one document, from the business problem to interview preparation. Sections A to L can be read alone. Reference details live in [docs](docs/) and are linked instead of repeated.

All market data in this project is synthetic. All native timings come from one laptop. The figures are copied from `evidence/` by `tools/bf docs render` and checked by `tools/bf docs verify`.

## A. Overview and context

### The problem

An exchange sends a stream of small messages: an order was added, reduced, deleted, replaced. A trading firm replays them into its own copy of the order book. Two things can go wrong.

- **The copy is slow.** Each message must find an order, change it, update a price level and keep the best price. How the book lies in memory decides how long that takes.
- **The copy is wrong.** The stream arrives as datagrams, which can be lost, repeated or reordered. If one cancellation is lost, the local book still shows an order that no longer exists. Nothing looks broken.

### What BookForge does

1. It generates 756 valid memory layouts for the same book, checks each against a readable reference, measures them and freezes a choice per workload and memory budget.
2. It rebuilds the book from two unreliable feed lines, says for each consumer whether it may act, and can return to any past moment.

It is a research tool. It connects to no exchange or broker and sends no orders.

### Words used here

| Word | Meaning |
|---|---|
| Bid, ask | Offer to buy, offer to sell. The best bid is the highest, the best ask the lowest |
| Tick | Smallest price step. Prices are whole numbers of ticks |
| Level | All orders at one price |
| Level 2, level 3 | Totals per price; or every single order, with its place in the queue |
| FIFO | First in, first out: at one price, the oldest order trades first |
| Partition | One independently numbered stream. It can carry several instruments |
| Line A, line B | Two copies of the same partition over different paths |
| Gap | A sequence number that should have arrived and has not |
| Snapshot | The complete book at a stated message number |
| p99 | 99% of updates were at least this fast. The slowest 1% were slower |
| Regime | One kind of synthetic workload, for example sparse order IDs |

### Where it would sit in a firm

Between the network and the strategies. The first half helps someone who tunes a feed handler: it answers which layout to deploy on this processor, within this memory, and why. The second half helps whoever runs it: it answers whether the book can be trusted now, and if not, who must wait.

## B. Research and alternatives

### Sources

| Source | Used for |
|---|---|
| [MoldUDP64 V 1.00](https://nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/moldudp64.pdf) | Packet framing, sequence numbers, retransmission requests |
| [TotalView-ITCH 5.0](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHSpecification_5.0.pdf) | Message layouts. Checked on 28 December 2026 |
| [Data Calculator, Harvard](https://stratos.seas.harvard.edu/) | The idea of choosing data structures from hardware costs |
| [Public order-book benchmark](https://github.com/magnuls/lob-latency-research) | A related comparison of book designs |
| [Deterministic feed recovery](https://github.com/hungtruongOwolf/deterministic-feed-recovery), [ITCH feed handler](https://github.com/kapoorkanav/feed-handler) | Existing recovery and parsing projects |

### What is not new

Order-book benchmarks, ITCH parsers, dual-line merging and layout tuning all existed before. BookForge claims none of them as an invention and makes no claim of being the only one of its kind.

### What it adds together

- One written contract that every layout must meet, tested against two independent references.
- A selection that is frozen before the test data is touched, with its failure published.
- Readiness per consumer, including the history a consumer needs, and not only per book.
- Recorded evidence behind every number, including the missed targets.

### Alternatives that were rejected

| Alternative | Why not |
|---|---|
| Tune one book by hand | Gives a fast book and no answer to "for which workload" |
| Trust a cost model | Its first choice was 4% to 7% slower than the measured best. [ADR 12](docs/adr/0012-measured-search-over-model.md) |
| Use real exchange data | Needs a licence. The seven lab scenarios have no order identity, so inventing it would fabricate evidence. [ADR 4](docs/adr/0004-data-and-splits.md) |
| Pause everything on any gap | Safe, and stops consumers that are not affected |
| Rewrite the core in TypeScript for the page | A second implementation to verify. [ADR 9](docs/adr/0009-browser-build.md) |

### Role evidence

Two public job descriptions shaped the scope: a [low-latency role](https://www.janestreet.com/join-jane-street/position/6254435002/) that asks for hardware profiling and an [execution role](https://www.imc.com/in/careers/jobs/4983375101) that joins market data with execution. They show what such teams value. They promise nothing. [The career map](docs/career.md) links each skill to code and evidence.

## C. The story without technology

### Two shelves

A shop keeps parcels sorted by price. If all prices are close together, one shelf per price is ideal: walk straight to it. If prices are spread over a whole city, most shelves stand empty and the walk gets long. A short list of the shelves in use is then better, although each parcel needs a search.

No arrangement is best everywhere. BookForge tries all the sensible ones on the kind of day the shop expects, and picks one.

### A day with four parcels

Prices are in ticks. A is an order to buy 70 at 100, B is an order to buy 40 at 100.

| Message | Queue at 100 | Total |
|---|---|---:|
| Add A, 70 | A 70 | 70 |
| Add B, 40 | A 70, B 40 | 110 |
| Execute 30 of A | A 40, B 40 | 80 |
| Cancel 10 of B | A 40, B 30 | 70 |
| Delete A | B 30 | 30 |

B is first in the queue now, because A is gone. A book that keeps only totals would show 30 and could not say who is first.

### A lost message

Two scoreboards show two games. The first one misses a goal message. Viewers of the second game can go on watching.

Someone then reads out the current score of game one. Its viewers know who leads. A viewer who counts goals of the last five minutes still does not know the answer, because the score does not say when the goals fell. That viewer has to wait five full minutes.

BookForge treats strategies the same way. The run with real message numbers is in [the case study](docs/case-studies/lost-message.md).

## D. Design

### System

```mermaid
flowchart LR
  subgraph offline [Offline search]
    W[Workload and memory budget] --> G[Registry: 864 combinations]
    G --> V[Check against the reference]
    V --> R[Race and freeze]
    R --> H[One evaluation on unseen sessions]
  end
  subgraph engine [Engine, one thread per partition]
    A[Line A] --> M[Merge by sequence]
    B[Line B] --> M
    M --> P[Partition: book and state]
    P --> Q[Readiness per consumer]
  end
  R -- chosen layout --> P
  P --> J[Journal of inputs]
  J --> T[Time travel]
  P -. samples, may drop .-> O[Observer]
  H --> E[(Evidence files)]
  E --> S[Static page]
  T --> S
```

### Components and what each owns

| Component | Owns | Guarantees |
|---|---|---|
| `include/bookforge/book/contract.hpp` | Meaning of every event | All books accept, refuse and report alike |
| `include/bookforge/book/layout/` | Memory of one book | No allocation after the start |
| `include/bookforge/feed/line_merger.hpp` | Next expected message, waiting messages | Delivery in order, at most once |
| `include/bookforge/recovery/partition.hpp` | Books, state, deadlines of one partition | READY only when nothing known is missing |
| `include/bookforge/recovery/readiness.hpp` | Declared needs of each consumer | A reason for every refusal |
| `include/bookforge/concurrent/` | Hand-over to other threads | The writer never waits |
| `include/bookforge/replay/` | Journal, checkpoints, index | The same inputs give the same state, byte for byte |
| `service/` | Jobs, catalog, API | A finished result survives a crash |
| `web/` | The page | No number without its source |

### Classes

```mermaid
classDiagram
  class Partition {
    +on_datagram(line, bytes, now)
    +on_timer(now)
    +next_timer()
    +begin_session(session, first, now)
    +save(writer)
    -settle(now)
  }
  class LineMerger {
    next expected sequence
    ring of waiting messages
  }
  class Book~Ids, Prices, Queue, Records~ {
    +apply(event) Outcome
    +top()
    +validate()
  }
  class ReadinessGate {
    declared inputs
    generations
  }
  class Published~T~ {
    +store(value)
    +try_load(out)
  }
  Partition *-- LineMerger
  Partition *-- "2 per instrument" Book
  ReadinessGate ..> Partition : reads its view
  Partition ..> Published : view after each datagram
```

### A normal message

```mermaid
sequenceDiagram
  participant A as Line A
  participant B as Line B
  participant M as Merger
  participant P as Partition
  participant V as View
  A->>M: 105
  M->>P: 105, in order
  P->>P: apply to the book
  P->>V: publish, next is 106
  B->>M: 105 again
  M->>M: compare with the kept copy, drop
```

### A gap that the server repairs

```mermaid
sequenceDiagram
  participant L as Lines A and B
  participant P as Partition
  participant S as Retransmission server
  participant C as Consumers
  L->>P: 102, but 101 never came
  P->>C: SUSPECT, new generation
  Note over P: the book stays at 100, 102 waits
  P->>S: send 101
  S->>P: 101
  P->>P: apply 101, then 102
  P->>C: READY, new generation
```

### A gap that nobody repairs

```mermaid
sequenceDiagram
  participant P as Partition
  participant S as Server
  participant C as Consumers
  P->>S: request 101, three times
  Note over S: no answer
  P->>S: snapshot, please
  S->>P: complete book at 140
  P->>P: check it, load the second book, apply 141 onward
  P->>C: READY for the best price
  P->>C: trade counter waits until its window is complete
```

### States of a partition

```mermaid
stateDiagram-v2
  [*] --> COLD
  COLD --> WARMING: first packet
  WARMING --> READY: nothing missing
  READY --> SUSPECT: gap or silence
  SUSPECT --> READY: the other line fills it
  SUSPECT --> REPAIRING: request
  REPAIRING --> READY: repaired
  REPAIRING --> REBUILDING: three attempts failed
  READY --> REBUILDING: the book refused a message
  REBUILDING --> READY: snapshot joins the stream
  REBUILDING --> FAILED: three snapshots failed
  FAILED --> REBUILDING: operator
  READY --> STOPPED: end of session
```

### Threads

```mermaid
flowchart LR
  subgraph core1 [Core 1]
    E1[Partition P: receive, decode, apply, publish]
  end
  subgraph core2 [Core 2]
    E2[Partition Q: the same loop]
  end
  E1 --> L1[(Latest view)]
  E2 --> L2[(Latest view)]
  L1 --> S[Strategy thread reads both]
  L2 --> S
  E1 -. ring, drops when full .-> O[Observer thread]
  E2 -. ring, drops when full .-> O
```

One thread owns one partition from the socket to the view, so the book needs no lock. More capacity means more partitions. [ADR 7](docs/adr/0007-single-writer-engine.md) explains why there is no queue in between.

### Replay

```mermaid
flowchart LR
  I[Every input with its receive time] --> J[(Journal, synced twice per commit)]
  J --> K[(Checkpoints every 2,000 inputs)]
  X[Go to input 48,213] --> N[Nearest checkpoint before it]
  K --> N
  N --> Y[Replay the rest]
  J --> Y
  Y --> Z[Same bytes as the live state]
```

### Search

```mermaid
flowchart TB
  A[864 raw combinations] -->|108 impossible| B[756 valid]
  B -->|over the memory budget| C[Eligible for this workload]
  C --> D[Screen all once]
  D -->|best third and one challenger| E[Longer runs]
  E --> F[Five paired blocks for the finalists]
  F --> G[Freeze in a commit]
  G --> H[Evaluate once on unseen sessions]
```

### Deployment

```mermaid
flowchart TB
  C[A commit] --> B1[Clean clone 1] & B2[Clean clone 2]
  B1 --> Q{Same bytes?}
  B2 --> Q
  Q -->|yes| P[Package with digests and component list]
  P --> N[Native install beside earlier releases]
  P --> D[Container image, no compiler, no network]
  P --> W[Static page]
  W --> G[Public repository with built files only]
  G --> U[Visitors]
```

Exported pictures of these diagrams are in `docs/diagrams`.

## E. Technology

| Technology | What it does here | Alternative | Its cost | If it were removed |
|---|---|---|---|---|
| C++23 | The core. Layout policies are template parameters, so the compiler builds one straight program per layout | Rust: safer by default, less common in this field's existing code | Long compile times, manual lifetimes | Nothing else reaches the same control over memory with this tool support |
| CMake and Ninja | Builds for debug, release, sanitizers, coverage, browser, LTO and PGO | Bazel, Meson | A language of its own | Each compiler and preset would need its own script |
| Python 3.12 | Controls experiments, second reference, reports, tests | Shell: weak at data. C++: slow to change | A second language | The independent reference would have to be C++ too |
| PyArrow, Parquet | Reads the lab files, stores events of a job in columns | CSV: large and untyped | A big dependency | The lab data could not be read |
| FastAPI and Uvicorn | HTTP API, checks every request against a schema | The standard library: no validation, no WebSocket | Dependencies to watch | Validation and streams by hand |
| SQLite | Catalog of jobs and runs in one file | PostgreSQL: a server for one user | One writer at a time | Files alone cannot answer a filtered, paged list |
| Emscripten, WebAssembly | Runs the same C++ in a browser | A TypeScript port | 450 KB to download | The page could only show recorded pictures |
| React and TypeScript | Nine screens with shared state | Plain JavaScript | A build step | State and accessibility handling by hand |
| Docker and Compose | The service with few rights; a monitor beside it | Only native | An image to keep current | The restricted deployment would go |
| Prometheus | Reads counters and raises five alerts | Reading logs | One more process | Nobody would notice a stopped service |
| Playwright | Drives three real browser engines | Tests in a simulated page | Slow, large | Layout and keyboard errors would be missed |
| libFuzzer | Creates inputs nobody wrote | Hand-written bad inputs | Hours of processor time | One memory-exhaustion defect would still be there |

### How the important ones work inside

- **Templates.** `Book<Ids, Prices, Queue, Records>` is a pattern. The compiler writes a separate class for each combination, so no `if` or virtual call decides the layout while messages are applied.
- **WebAssembly.** Compiled code for a small abstract machine. The browser checks it, translates it to the processor and gives it one block of memory. It cannot reach the page or the disk by itself.
- **Write-ahead log in SQLite.** A change goes to a side file first. Readers continue on the old pages. A sync at each commit keeps an acknowledged job after a power cut, if the disk honours syncs.
- **Sanitizers.** The compiler adds checks around every memory access. They run about two to ten times slower and find reads after free, races and undefined arithmetic at the moment they happen.

## F. Algorithms

### Costs

N orders, L price levels, S span of prices.

| Operation | Method | Cost |
|---|---|---|
| Find an order | Direct table | O(1), memory grows with the ID range |
| | Hash with linear probing | O(1) expected, O(cluster) at worst |
| Find a level | Ladder, one entry per tick | O(1), memory grows with S |
| | Sorted list | O(L) to insert, short in practice near the touch |
| Next best price | Bitmap | O(empty ticks / 64) |
| | Tree of bitmaps | O(log64 S) |
| Append to or leave a queue | Linked slots | O(1) |
| Queue position | Walk | O(orders ahead) |
| Merge one message | Ring | O(1) |
| Rebuild from a snapshot | Load all orders | O(N) |
| Go to a past moment | Checkpoint and replay | O(state + distance) |

### Finding the best price with bits

One bit per tick says whether the level holds orders. Prices 64 to 127 share word 1. To find the next ask after the best one empties, mask the bits below it and count trailing zeros. One instruction looks at 64 prices.

A vector version that looks at 256 prices at once was built and measured. It is slower, 3.4% on the balanced workload, because the next level is usually near. It stays out of the engine.

### Slots and generations

Every order gets a slot from a pool. Links are slot numbers and not pointers: half the size, and easy to check. Each release of a slot raises its generation, so an old handle to a reused slot fails.

### Memory order

`Published` hands the newest view to other threads without a lock.

1. The writer makes the version odd, writes the data, makes the version even.
2. The reader reads the version, the data, and the version again. Odd or changed means: try again.

The data are atomic words, because reading ordinary memory during a write is undefined in C++, even if the result is thrown away. Each word is stored with *release* and loaded with *acquire*. A reader that sees one new word is then sure to see the odd version too.

`SpscRing` connects one writer and one reader. The slot is filled first, then its index is stored with release. The reader loads the index with acquire. Without that order, another processor type could show the index before the content.

### Network

UDP sends separate datagrams and promises nothing. Sequence numbers make loss visible, but only once something later arrives. If the last message is lost, a heartbeat with the next number shows it. Silence alone proves nothing: it makes a partition SUSPECT and no more.

### Processor

A core reads memory in lines of 64 bytes. A line from the first cache costs about a nanosecond, one from main memory about a hundred. That is why the hot part of an order, 16 bytes, is stored apart from the cold part. Four orders then share a line. This explains the *direction* of the results. [Hardware counters](evidence/P11/book-counters/summary.md) agree with the direction, but they do not separate this choice from the others.

### Market structure

- A replacement joins the back of the queue, as in ITCH, where it gets a new number.
- An execution removes size and counts as a trade. A cancellation removes size only.
- A trade report without a displayed order changes no book.
- A halted instrument keeps its book, and its consumers may not act.

## G. The code

### Directories

| Path | Content |
|---|---|
| `include/bookforge`, `src` | The core library |
| `apps` | Small native programs: replay, benchmark, feed laboratory, soak |
| `reference` | The Python reference and the recovery judge. They share no code with the core |
| `forge` | Registry, build, race, selection |
| `bench` | Timer kernel and the hand-written baselines |
| `service` | API, catalog, job runner |
| `wasm`, `web` | Browser build and the page |
| `tools/bflib` | One module per kind of check, behind `tools/bf` |
| `configs` | Workloads, splits and measurement protocols |
| `tests` | Unit, golden, service, fuzz and browser tests |
| `evidence` | Results with command, commit and machine |
| `deploy` | Container, monitor, alerts |

### Walkthrough 1: applying a message

`Partition::deliver` in `include/bookforge/recovery/partition.hpp` gets each message once, in order.

1. If the partition is *poisoned*, it returns. The books stay at the last verified message.
2. It decodes the bytes. An unknown type poisons, because an unknown message could have changed the book.
3. It looks up the instrument. Others on the same partition may be ignored.
4. It applies the event. A refusal poisons: if a correct stream asks for something impossible, the book is wrong.
5. It records executions for the history window, then moves `next` on.

Refusing is as important as applying here. Each `poison` call names a cause that ends up in the view, the log and the page.

### Walkthrough 2: deciding the state

`Partition::settle` is the only place that decides READY. It compares what is known to exist with what has been applied. A late packet, a retransmission and a snapshot all go through it. If each path set its own flag, two of them could disagree.

### Walkthrough 3: generated layouts

`forge/registry.py` lists seven choices. `forge/builder.py` writes a type alias such as `Book<DirectIds, BitmapScan, LinkedQueue, SplitRecords>` and compiles it. Page size and prefetch distance are set at the start of a run, so 756 layouts need 108 programs. The engine uses layout L167, written out in `include/bookforge/engine/engine_book.hpp`.

### Lives of things

- **Book memory:** mapped and touched once at the start, unmapped at the end. Two books per instrument, so a rebuild cannot fail for lack of memory.
- **Datagram bytes:** borrowed during `on_datagram`. What must wait is copied into the ring.
- **A job:** row `queued`, then a worker process, then files with a manifest, then one transaction that publishes. A crash at any step leaves a state from which the start can continue.
- **A release:** installed beside the others, checked, started once on empty data, then made current by replacing one link.

## H. Measurements

### Setting

Lenovo laptop, Intel i5-1135G7, four cores, Ubuntu 24.04, GCC 13.3, powersave governor, mains power, idle machine. Synthetic data. Every timed run checks its final book. No sample is ever dropped. [ADR 3](docs/adr/0003-measurement-rules.md) has the rules.

### The baselines

| Book | Time per update | p50 | p99 | p99.9 |
|---|---:|---:|---:|---:|
| B0, sorted maps and lists | 152 ns | 152 ns | 392 ns | 646 ns |
| B1, sorted arrays | 90.2 ns | 102 ns | 242 ns | 470 ns |
| B2, hand-written bitmap ladder | 31.2 ns | 49 ns | 114 ns | 287 ns |

10 million timed updates each, one book, already decoded events. Single times include about 12 ns for the timer.

### The engine

- 9.0 million messages per second with one message per datagram, decoding and publishing included.
- From scheduled arrival to visible view at half load: p50 115 ns, p99 0.6 µs, p99.9 12.7 µs.
- 10% less time per message than the same engine with the hand-written book.
- Two partitions reach 1.84 times one, four reach 2.80 times.
- 100 million messages in one engine without slowing down.

### Targets

[Traceability](docs/TRACEABILITY.md#performance-targets) lists all sixteen with their evidence. These were missed:

| Target | Result |
|---|---|
| View tail, p99.9 at most 10 µs | Missed in every gate run |
| Journal drain, 1.25 times 1 M messages/s | Missed once the drive has written a few gigabytes ([a tired drive](docs/results/journal-drive.md)) |
| Observers cost at most 2% at p99 | Missed. Any second active core costs several times that. [Case study](docs/case-studies/observer.md) |
| Selection within 5% of the best baseline at p99 | Missed in 4 of 10 regimes. [Case study](docs/case-studies/layout-search.md) |

### Negative findings

- The first fallback for unknown workloads lost to the hand-written book. The [second](docs/results/selection-generalization-v1.md) wins on time per update and missed three of four targets at p99.
- The vector bitmap scan is slower than the plain one.
- A page that plays a recording on the same laptop raises p99 at half load several times.
- Link-time optimization saves the engine 13% of its time per message. The release preset uses it. [ADR 11](docs/adr/0011-one-reproducible-package.md)

### Reproduce a number

```bash
uv sync --locked
tools/bf bench calibrate
tools/bf bench baseline --workload W2      # evidence/P04
tools/bf bench matrix --profile native     # evidence/P11
```

Another machine gives other numbers. The method is what transfers.

## I. What went wrong

Real cases from this repository, with the commit that fixed them.

| What happened | Cause | Lesson |
|---|---|---|
| A layout looked 37% faster than the baseline | Its prefetch hints ran outside the timer (commit `8214d08`) | Time everything the candidate does, and give the baseline the same tools |
| p99 at 25% load was worse than at 50% | Interrupts on the chosen core (commit `78b7579`) | Measure the machine before the program |
| The observer seemed to cost a lot | No control: any second active core does it (commit `3cd92c1`) | Change one thing at a time |
| Browser and native made different data from one seed | C++ leaves the order of function arguments open. GCC and Clang differ (commit `f3cbc22`) | Compare bytes between compilers early |
| A damaged journal could ask for any amount of memory | Its header was believed (commit `e11e0fb`) | A size from a file is input, not fact |
| 4 of 28 planted defects survived all tests | Three checks were missing, one defect was harmless (commit `f389e20`) | Covered lines are not checked lines |
| A failed clean checkout | Processes that started together wrote the same new dataset (commit `3264f86`) | A cache hides start-up races |
| The first package could not start | Three source files that name the datasets were missing (commit `779014b`) | Install and run a package before believing it |

**A rejected hypothesis.** The ring between engine and observer was suspected of slowing the engine. Seven conditions showed that an unrelated process has the same effect.

**An open question.** The observer effect is about six microseconds at p99, and the longer timer pauses explain about half of one. The rest is unknown.

## J. Quality and limits

### Gates

`tools/bf verify PNN` runs the gate of a phase and every earlier gate whose sources changed. A gate that skips a test fails.

| Kind of check | What it covers |
|---|---|
| Two references | A readable C++ book and an independent Python model, compared after every event on small traces |
| Unit tests | 171 native tests, 153 of them also as WebAssembly |
| Coverage | 99.57% of core lines, 89.62% of branches |
| Planted defects | 30 of 30 found |
| Fuzzing | 895 million inputs to eight parsers, no failure |
| Soak | Two hours with faults and restarts, 738 million messages, every checked state correct |
| Sanitizers and Valgrind | Memory, undefined behaviour, races |
| Browsers | Nine screens in Chromium, Firefox and WebKit, seven widths, keyboard, accessibility rules |
| Security | Known vulnerabilities, secrets, workflow rules, access tests |
| Delivery | Two identical builds, container rights, rollback, clean checkout |

### Guarantees

- READY means that nothing known is missing. It cannot mean that nothing is missing: a lost last message is unknown until a heartbeat comes.
- An acknowledged journal commit survives the death of the process. Power loss relies on the disk honouring syncs and was not tested by cutting power.
- A refused event changes nothing.
- The page and the native tools give the same answers, byte for byte, for the traces compared.

### Limits

- Synthetic data. No claim about any exchange session or profit.
- One x86-64 laptop. No ARM, server, second host, network card timestamps or exchange network.
- A documented subset of ITCH 5.0, not a certified feed handler.
- One user, one machine. The API is not meant for the open internet.
- No screen reader and no phone was used in testing.
- The hosted checks have not run. Their steps pass locally in a fresh clone.

## K. Operation

- **Cost.** Nothing was spent. The demo uses free static hosting. No paid interface, cloud machine or metered service is involved.
- **Install, upgrade, return.** `tools/bf release install` and `tools/bf release rollback`. A release that does not start is not made current. A rollback took 5 seconds in the test and kept all finished results.
- **Monitoring.** Five alerts, each with a cause and a first step in [operations](docs/operations.md).
- **Backup and restore.** `tools/bf service backup` works while the service runs. Results are files with manifests, so the catalog can be rebuilt from them.
- **Publishing.** `tools/bf publish --dry-run` rehearses. The real step needs the target's name typed by a person. [ADR 14](docs/adr/0014-private-source-public-page.md)
- **Dependencies.** Locked with hashes. The package carries a component list to search when an advisory appears.

### Trouble

| Sign | Look at |
|---|---|
| A timing command refuses to run | Mains power, free memory, another timing run |
| p99 is suddenly ten times higher | A second active program. Even a terminal that redraws is enough |
| A partition stays in FAILED | Three snapshots were refused. The cause is in its transitions; `rebuild` starts again |
| The page says the engine stopped | A trap in the module. The page restarts it and records the session again |
| A book differs from the reference | `build/forge/<layout> verify TRACE --checkpoint 100` names the first different event |

### Larger scale

More partitions on more cores works today, to 2.80 times on four cores. For several machines: give each a set of partitions, let workers rent jobs for a limited time and check results by digest before accepting them. [Operations](docs/operations.md) sketches this. It is not built.

## L. Interview preparation

Everything here can be checked in the repository. Say "in this project" and "on my laptop" where that is the truth.

### Scripts

**30 seconds.** An exchange feed has to be turned into an order book, fast and correctly. BookForge generates 756 memory layouts for that book, checks all of them against a reference and picks one for a workload and memory budget. It also rebuilds the book after lost messages and tells each strategy whether it may act. The most useful result is a failure: the choice did not carry over to new kinds of workload, and I can show why. A second rule repaired the average, but not the slowest 1%.

**60 seconds.** Add: The search freezes its choice in a commit before it sees the test data. On six known workloads the chosen layouts took 0.33 to 0.94 times as long as the best baseline. On four new ones they never won, because my fallback rule filtered by memory limits that did not apply there. A second rule, tested on 24 newly drawn workloads, was faster than the best baseline in 21 on average time, and lost 10 of 24 at p99. The engine handles about 9.0 million messages per second on one laptop core.

**2 minutes.** Add recovery: Two lines carry the same messages. If one is lost on both, the partition stops, asks for it again, and after three tries loads a snapshot. The interesting part is that a snapshot repairs the book but not the history. A strategy that counts trades must wait longer. In one recorded run, ignoring this allowed 452 decisions on wrong counts.

**5 minutes.** Add evidence: how a paired block works, why open-loop latency, the prefetch mistake, the observer case with its control. Then open the page and lose message 101.

**10 minutes.** Add design: templates instead of run-time switches, one writer per partition, journal of inputs, the same sources in the browser. Then the missed targets and what to do next.

### Demonstration

1. Open the page. Say that the data are synthetic.
2. Go to **Recovery**, press **Record this session**, then **Next change** until P is SUSPECT.
3. Show that GAMMA may still act and why the trade counter waits longer.
4. Press **Compare book P with an undisturbed run**: it shows that the repaired book is identical.
5. Go to **Evidence lab** and show the workloads where the choice lost.

**If the network fails:** `tools/bf web build && tools/bf web serve` shows the same page from the laptop. **If the browser fails:** `build/debug/bf_replay tests/golden/traces/fifo_demo.jsonl --states every` prints the queue after each event. Both are deterministic.

### Questions and answers

**C++**

1. *Why templates and not virtual functions?* The layout never changes during a run. A virtual call would cost an indirect jump per operation and stop inlining. The price is one program per layout.
2. *Where is `noexcept` important here?* In `apply`. A failure is a value, not an exception, so a refused event cannot leave half a change.
3. *What does RAII mean in this code?* The memory mapping, sockets and files belong to objects that release them when they end, also after an error.
4. *Common mistake:* passing an element of a vector to `assign` on the same vector. It happened in a test here and showed only with another standard library.

**Memory and cache**

5. *Why split hot and cold fields?* A reduction needs 16 bytes of an order. Stored together, four orders fit in one line. An add writes both parts, so the gain depends on the message mix.
6. *What do huge pages change?* One address-translation entry covers 2 MiB instead of 4 KiB, so random access misses the table less often. The code records whether it really got them. A request is not a guarantee.
7. *Follow-up: did you prove the cache effect?* Partly. On the balanced workload the chosen layout has 1.20 branch misses per change against 1.73, and asks the last cache level 0.61 times against 1.08. It also uses huge pages and prefetching, which the hand-written book does not, so the counters do not say how much each choice contributes. [Counts](evidence/P11/book-counters/summary.md)

**Allocators**

8. *Why no `malloc` in the loop?* Its cost varies, and it can enter the kernel. All slots exist from the start. A full pool is a defined refusal.
9. *How do you know nothing allocates?* The benchmark replaces the allocation functions with counting ones. The count during timed work is 0.

**Algorithms**

10. *Why backward-shift deletion in the hash table?* Orders come and go all day. Markers for deleted entries would lengthen every search until a rebuild, and a rebuild is a pause.
11. *When does the direct table lose?* With sparse IDs. Its memory follows the range of IDs and not the number of orders.
12. *Is a hash lookup O(1)?* Expected, not guaranteed. A long cluster makes it slower.

**Concurrency**

13. *Why is the sequence lock's data atomic?* A plain read during a write is a data race, which C++ leaves undefined.
14. *Why release and acquire and not sequential consistency?* Only one order matters: content before index. The weaker rule states exactly that. On x86 it costs nothing extra; on ARM the stronger rule would.
15. *Can the reader starve?* Yes, if the writer never pauses. It then gives up and tries again. The writer is never held up.
16. *Common mistake:* "It works on x86, so the order is right." ThreadSanitizer checks the written rule and not the processor, for the ring's plain slots.

**Operating system and network**

17. *Why did a second active core matter?* Timer interrupts lasted longer and the clock fell slightly. An unrelated process had the same effect.
18. *What does UDP not give you?* Delivery, order, or a sign that something is missing. Sequence numbers and heartbeats add that.
19. *How do you tell kernel loss from network loss?* The socket reports its own drop counter. The laboratory records it beside the gaps.

**Feed recovery**

20. *Two copies of one message differ. Which is right?* Neither can be trusted. Before delivery both are held back and a repair is requested. After delivery the book is rebuilt.
21. *A decision was made, the feed failed and recovered. Is the decision still valid?* No. The generation changed. Checking only the state would miss it.
22. *Why does BETA stop when ALFA lost a message?* Nobody knows yet whose message it was.
23. *Why is READY computed and not set?* Several paths lead to it. One function cannot contradict itself.

**Market structure**

24. *Why does a replacement lose its place?* In ITCH it is a new order with a new number. Other venues keep priority when size falls; that would need another profile.
25. *Who uses queue position?* A strategy that posts orders wants to know how much must trade before its own. Totals per price cannot tell.

**API and storage**

26. *Why an idempotency key?* A client that lost the answer can repeat the request and gets the same job, not a second one.
27. *What if the service dies after the work and before the database write?* The manifest is there. The next start checks and publishes it without repeating the work.
28. *Is a service on 127.0.0.1 safe without a login?* No. Any web page in the same browser can send requests to it. Hence the token, Host and Origin checks and the CSRF token.

**Scaling**

29. *A hundred times the load?* This engine would fall behind. In a projection, half a millisecond at that rate leaves 447,000 messages waiting and needs 75 ms to clear. First more partitions on more cores, then batches, then kernel bypass. If one partition alone exceeds one core, its instruments must be split at the source.
30. *What would unlimited hardware change?* An isolated core, a network card with hardware timestamps, a second host as sender, and counters. The method would stay. The numbers would not.

**Performance method**

31. *Why not average p99 over runs?* The average of quantiles is not the quantile of all samples. I pool the histograms or compare runs in pairs.
32. *What is coordinated omission?* Sending the next message only after the last one is done hides waiting. Here arrivals follow a fixed schedule and latency starts at the scheduled time.
33. *How was a counter collected?* Allocations, samples and drops are counted by the program. Cycles, branches and cache misses come from `perf`, switched on for the mutation loop only. Only `perf` had root, and an event that had to share its counter would have failed the run.
34. *What would invalidate the result?* A timer that costs different amounts for different layouts, a candidate that skips work, test data seen during selection, or another processor.

**Correctness**

35. *How do you prove two layouts equal?* I do not. I compare outcome, flags and best prices after every event and the full state periodically, over many seeds, against two references written separately.
36. *Why planted defects?* To test the tests. Three real gaps turned up that way.

**Security**

37. *Largest attack surface?* Parsers: packets, journals, archives. They check sizes before use, and they are fuzzed.
38. *Can a user run a command through the API?* No. A request can name a registered dataset, layout or scenario, never a path or flag.

**Failure**

39. *The disk is full. What happens?* The journal writer stops and says so. The service refuses changes and stays readable. Neither claims to have stored something it has not.
40. *What do you do first when an alert fires?* Read its line in the runbook. Each alert has one.

**The page**

41. *Why does the page not show browser timings as results?* Coarse clock, other compiler, no huge pages or prefetch. It would look like evidence and be none.
42. *Why keep only the newest position while dragging?* Queued positions would make the view lag more with each movement.

**Design**

43. *What was hardest to get right?* Recovery after an outage longer than the window. New messages were dropped until the snapshot came, so a second repair was needed. The merger now follows the live stream.
44. *What would you do differently?* Put the machine's stated limits into the selection from the start. And test in a clean checkout from the first day.
45. *What would a trading firm still need?* Real data and its licences, certification with a venue, redundancy across hosts, hardware timestamps, risk checks, monitoring around the clock and people on call.

**Ownership**

46. *What did you do yourself?* Answer truthfully about your own part, including the tools that helped, and be ready to change any file on request. A good way to prepare is the drills below.

### Teach-back

Explain each in two minutes without notes, then check it against the code.

1. Why 25% load can have a worse p99 than 50% load.
2. Why a snapshot is not enough for a trade counter.
3. Why the reader of `Published` checks the version twice.
4. Why validation results look better than test results.
5. Why two disk syncs per commit.

### Debugging drills

Do them on a branch and undo the change afterwards. The merger, recovery, journal and ring drills are planted defects from `configs/mutants.json`, where the exact edit and the test that finds it are listed.

| Subsystem | Break this | Predict, then run |
|---|---|---|
| Book | In `ChunkedQueue::unlink`, do not clear the hole | `tools/bf test unit` |
| Merger | `ring-alias-taken-for-a-duplicate` | `tools/bf test mutants` |
| Recovery | `old-snapshot-accepted` | `tools/bf test mutants` |
| Journal | `failed-writer-goes-on` | `tools/bf test mutants` |
| Concurrency | `full-ring-overwrites` | `tools/bf test mutants` |
| Service | Skip the digest check before publishing | `tools/bf test api` |
| Page | Let a slow answer replace a newer one | `tools/bf test browser` |
| Delivery | Change one byte in an installed release | `tools/bf release rollback` refuses it |
