# Changes

## 0.2.2, 30 December 2026

See [the release notes](docs/releases/0.2.2.md).

- Hardware counters for the complete engine, from datagram to published view.
- Fixed: a failed final audit kept every later audit from passing, because it read its own result.
- Corrected: the limit of 1 ms for recording an input is missed when the drive falls behind. The page took the verdicts on the drive from the last run alone and showed the drain target as met.

## 0.2.1, 30 December 2026

See [the release notes](docs/releases/0.2.1.md).

- Fixed: `service restore` could report success and leave an empty catalog, when the backup was an empty file or its name held a `#`. It now refuses a file without a catalog, before it makes anything.
- Fixed: a backup on a read-only medium could not be restored. Backups are now single plain files.
- An impossible port, a port in use, a damaged catalog and a useless backup are each named in one line.
- Corrected: the short waits of the background journal hold only while the drive keeps up. The drain target is missed on a drive that has just written a few gigabytes.

## 0.2.0, 30 December 2026

See [the release notes](docs/releases/0.2.0.md).

- Layouts for unfamiliar workloads follow from a session's declared limits. Evaluated once on 24 new regimes, with three p99 targets missed.
- A journal whose disk work runs on a thread of its own, used by the soak. The files are unchanged.
- `bf_reflect`, to time a network between two machines on one clock.
- The page is redesigned: a two-sided order book, a byte map of a cache line, a diagram of the engine, and the missed targets beside the met ones.
- Fixed: the order book page said that the best price changed whenever an order left the book. It tested the wrong change flag. Version 0.1.0 has this fault.
- A half-load tail protocol with runs of 10 M messages that names what late messages waited for.

## 0.1.0, 29 December 2026

First release.

### Added

- One contract for order books, a readable C++ reference and an independent Python model.
- 864 layout combinations: 108 rejected for a stated reason, 756 built, checked and raced. A frozen selection with one evaluation on unseen sessions.
- MoldUDP64 framing, an ITCH 5.0 subset, two-line merging and a loopback laboratory.
- Partition recovery with retransmission, snapshots and readiness per consumer.
- Input journal, checkpoints and time travel.
- An engine with one writer per partition, a latest-value view and a dropping observer.
- A local service with a job runner, an HTTP API and live views.
- The core as WebAssembly with byte-for-byte parity, and a page with nine screens.
- Reproducible packages, a restricted container, alerts and rollback.

### Known limits

See [the release notes](docs/releases/0.1.0.md).
