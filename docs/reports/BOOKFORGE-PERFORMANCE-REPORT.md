# Performance

One laptop: i5-1135G7, governor powersave, mains power. Synthetic sessions. Figures of the gate run of 30 December 2026 on the released source. Changes since 0.1.0 are in [before and after](BOOKFORGE-BEFORE-AFTER.md), explanations in [the engine](../engine.md).

## Targets

| Target | Measured | |
|---|---|---|
| Hand-written book, p99 at most 500 ns | 113 ns, 10 M updates | Met |
| 5 M updates/s per core | 31.1 M/s | Met |
| Arrival to view at half load: p50 0.5, p99 3, p99.9 10 µs | 0.12, 0.7 and 14.5 µs. Over 10 M messages 0.12, 0.8 and 25.7 | Missed at p99.9 |
| UDP p99 at most 100 µs | 4.8 µs at 250,000/s on loopback, none of 5 M lost | Met |
| Chosen layout within 5% of the best at p99 | 6 of 10 unseen regimes, second rule 18 of 24 | Missed |
| No allocation after warm-up | None, in all 108 binaries | Met |
| 128 bytes per live order | 125.8 | Met |
| 10% fewer cycles than the hand-written book | 35% fewer in the declared regime | Met |
| 1.6 and 2.5 times on two and four cores | 1.84 and 2.77 | Met |
| An observer adds at most 2% at p99 | 15.0 times at half load, 1.03 times back to back | Missed |
| Recovery p99 at most 1 ms | 69 µs | Met |
| Journal drain 1.25 times 1 M messages/s | 2.02 on a rested drive, 0.48 on a tired one | Missed |

Seek, service, page and endurance targets are met too. See [traceability](../TRACEABILITY.md#performance-targets).

## What made it faster

| Change | Effect |
|---|---|
| Link-time optimization in the release build | 13% less time per message than the plain build |
| Three bytes per id instead of four | 147 to 126 bytes per live order |
| One load per wire field | Part of the step from 7.4 to 8.9 M messages/s. Its share was not measured apart in the gate |
| A thread for the disk | Longest append 0.14 instead of 27 ms while the drive keeps up, up to 62 ms when it does not |

Profile-guided optimization would save another 10%. It is measured and not shipped, because two builds would have to stay identical without a profile in the repository ([ADR 11](../adr/0011-one-reproducible-package.md), [builds](../../evidence/P16/builds/summary.md)).

## What the processor does

One message takes 339 cycles from datagram to published view, 0.88 times as many as with the hand-written book. Branch misses are the largest count, 1.5 per message. Instruction fetches and the last cache level hardly miss ([counts](../../evidence/P11/engine-counters/summary.md)).

## What did not

- The vector scan is slower than the plain one.
- Receiving 32 datagrams per call costs 1.51 times as much when one is waiting, which is the usual case.
- The tail at p99.9. A control program without any engine code misses the limit on this machine as well.
- In the long stream at 6.4 M messages/s, p99.9 was 0.09 ms in this gate run and 4.7 ms in one of 0.2.1. One long pause decides such a figure.
