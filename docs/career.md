# Career evidence map

For the owner's applications. Each row links a skill to code, a test and evidence, with a question to be ready for. A portfolio project shows skill. It is not professional experience and should not be presented as such.

| Role | Skill shown | Code | Test | Evidence | Be ready to answer |
|---|---|---|---|---|---|
| Low Latency C++ Engineer | Compile-time layouts, bounded memory, tail analysis | [layout policies](../include/bookforge/book/layout/book.hpp) | [test_layouts](../tests/unit/test_layouts.cpp) | [engine matrix](../evidence/P11/engine-matrix/summary.md) | Why is p99 at half load so much worse than the median? |
| Trading Systems Engineer | Sequencing, ITCH, recovery, state validity | [partition](../include/bookforge/recovery/partition.hpp) | [test_recovery](../tests/unit/test_recovery.cpp) | [recovery runs](../evidence/P09/recovery.json) | When exactly may a strategy act again? |
| Algorithmic Trading Developer | Queue position, history windows, decision expiry | [readiness](../include/bookforge/recovery/readiness.hpp) | [test_recovery](../tests/unit/test_recovery.cpp) | [pause policies](../evidence/P09/compare-pause.json) | Why is a snapshot not enough? |
| Software Engineer | Contracts, invariants, differential tests | [contract](../include/bookforge/book/contract.hpp) | [oracle](../reference/oracle.py) | [differential](../evidence/P03/differential.json) | What if both references are wrong? |
| Software Developer | Tooling, troubleshooting, maintenance | [command line](../tools/bflib/cli.py) | [test_docs](../tests/python/test_docs.py) | [traceability](TRACEABILITY.md) | How do you keep documentation true? |
| SDE | Overload, scaling, trade-offs | [overload campaign](../tools/bflib/overload.py) | [test_overload](../tests/python/test_overload.py) | [bursts](../evidence/P15/overload/summary.md) | What breaks first at ten times the load? |
| Backend Developer | Durable jobs, idempotency, streams | [job runner](../service/runner.py) | [test_jobs](../tests/service/test_jobs.py) | [restore drill](../evidence/P12/storage-restore.json) | What if the process dies between two writes? |
| Frontend Developer | Dense, accessible, live views | [recovery screen](../web/src/screens/recovery.tsx) | [flows](../web/tests/flows.mjs) | [page audit](../evidence/P14/audit.json) | Why is frame rate not enough to judge a live view? |
| Full Stack Developer | One result from native worker to page | [catalog](../service/catalog.py) | [live test](../web/tests/live.mjs) | [browser runs](../evidence/P14/browser.json) | How does the page know where a number came from? |
| Web Developer | Static publishing, versioned files, offline use | [publisher](../tools/bflib/public.py) | [test_public](../tests/python/test_public.py) | [demo](https://anish2804.github.io/bookforge-demo/) | How do you roll back a static site? |
| Embedded Software Engineer | Bounded storage, state machines, no allocation | [slots](../include/bookforge/book/layout/slots.hpp) | [test_layouts](../tests/unit/test_layouts.cpp) | [baseline](../evidence/P04/baseline.json) | What happens when the pool is full? No board and no worst-case time is claimed |
| Python Developer | Generators, statistics, locked tools | [statistics](../tools/bflib/bench.py) | [test_bench](../tests/python/test_bench.py) | [race](../evidence/P06/race.json) | Why pair the runs? |
| Cloud Engineer | Portable artifacts, release design, cost limits | [release tool](../tools/bflib/release.py) | [test_release](../tests/python/test_release.py) | [package](../evidence/P16/package.json) | How would you run this on several machines? No multi-region work is claimed |
| DevOps Engineer | Reproducible builds, restricted images, alerts | [compose](../deploy/compose.yaml) | [delivery tests](../tools/bflib/delivery.py) | [deployment test](../evidence/P16/deploy-local.json) | How do you know that two builds are the same? |
| Junior Linux Engineer | Processes, sockets, permissions, diagnosis | [UDP](../src/net/udp.cpp) | [test_api](../tests/service/test_api.py) | [observer case](case-studies/observer.md) | How did you find what slowed the program? |

## Texts to use

**Repository description.** Order-book layout search and market-data recovery in C++23, with a browser build. Synthetic data, measured evidence, published failures.

**Portfolio, two sentences.** BookForge generates and verifies 756 memory layouts for an order book, picks one for a workload and tests the choice on unseen data. It also rebuilds the book after lost market data and shows, message by message, who may act on it.

**For a recruiter.** A performance and reliability project from the world of trading systems. The program finds a fast way to store live prices and notices when data is missing. There is a public demo that runs in the browser.

**For an engineer.** Policy-based C++23 book templates raced under paired blocks with a frozen holdout; single-writer partitions with A/B arbitration, snapshots and generation-checked readiness; input journal with byte-exact seeks; the same core as WebAssembly. The first fallback selection failed on unseen regimes. The second won 21 of 24 on time per update and lost 10 at p99, and the reports say why.

**LinkedIn.** I wanted to know whether a program can choose a better memory layout for an order book than I can by hand. For workloads it had seen, yes: 0.33 to 0.94 times the time per update of the best baseline. For four new kinds it never won, because my fallback rule filtered on memory limits that did not apply. A second rule won 21 of 24 new ones on average time, but only 13 at p99. The demo lets you lose a market-data message and watch the recovery. Synthetic data, one laptop, all evidence recorded.

**Title for an application.** Low-latency C++ and market data systems (portfolio project)

## Verified bullets

Each names its run. Repeat the command before relying on a number, because it belongs to one machine and one day.

| Bullet | Evidence | Command |
|---|---|---|
| Built and verified 756 order-book layouts in C++23 against two independent references, with no mismatch | `evidence/P05/verify-all.json` | `tools/bf forge verify --set all` |
| Reduced time per update by 6% to 67% against the best baseline of equal memory on six known synthetic workloads, and documented the loss on four unseen ones | `evidence/P07/holdout.json` | `tools/bf forge evaluate --split holdout` |
| Preregistered a second selection rule on 24 drawn workloads: faster than the best baseline in 21 on time per update, three of four p99 targets missed | `evidence/P07/generalization.json` | `tools/bf forge evaluate --split generalization` |
| Processed 9.0 million messages per second per core, decoding and publishing included, without allocation | `evidence/P11/matrix.json` | `tools/bf bench matrix --profile native` |
| Rebuilt books after injected loss, conflicts and restarts, with no unsafe decision in 11.8 million checks | `evidence/P09/recovery.json` | `tools/bf test recovery` |
| Ran the same C++ core in three browser engines with byte-identical answers | `evidence/P13/wasm-parity.json` | `tools/bf test wasm-parity` |

The 67% belongs to a workload where the hand-written book does not fit the memory budget. Without the budget the gain there is 15%. Say so when asked.
