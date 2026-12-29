# tail-20261229T171358Z

Synthetic workload `balanced`, seed 73, 10,000,000 messages per run, 12 blocks on a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. 4.51 M messages/s, 50% of the capacity of 9.02 M/s, one message per datagram. The quietest processor was chosen before each block.

**Target MISSED**, judged on whole runs. Latency in ns from scheduled arrival to the published view, medians over blocks.

| Subject | p50 | p75 | p90 | p95 | p99 | p99.9 | p99.99 | max | mean |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| engine | 113 | 126 | 139 | 149 | 1,164 | 22,919 | 90,582 | 131,346 | 225 |
| hand | 125 | 140 | 155 | 167 | 1,570 | 22,723 | 84,232 | 125,300 | 244 |
| control | 130 | 155 | 199 | 439 | 5,593 | 14,522 | 106,560 | 147,842 | 324 |

The control serves the same schedule with plain memory accesses and no engine. Engine against it: p99 0.18 (0.15–0.21), p99.9 1.16 (0.73–1.85). Against the hand-written book: p99 0.63 (0.45–0.90), p99.9 0.94 (0.84–1.06).

p99.9 of each block in µs: engine 23.7, 25.8, 22.4, 25.3, 19.0, 20.6, 23.3, 25.1, 21.7, 21.0, 22.6, 24.0; hand 21.9, 37.1, 22.3, 23.5, 22.4, 22.5, 20.1, 24.4, 24.0, 31.5, 21.7, 22.9; control 13.8, 18.7, 14.9, 16.8, 11.8, 13.1, 17.6, 69.8, 12.8, 14.1, 11.0, 129.9.

## The first 10,000 messages and the rest

| | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| engine, start | 179 | 26,270 | 28,783 | 30,529 | 30,995 | 30,995 |
| engine, rest | 113 | 148 | 1,044 | 21,515 | 90,582 | 131,346 |
| hand, start | 142 | 17,663 | 23,005 | 24,295 | 24,456 | 24,478 |
| hand, rest | 125 | 167 | 1,465 | 22,729 | 83,492 | 125,300 |
| control, start | 170 | 14,433 | 23,830 | 27,174 | 27,653 | 27,665 |
| control, rest | 130 | 438 | 5,560 | 14,392 | 106,560 | 147,842 |

## What messages later than 10 µs waited for

| Subject | Late per million | Start | Hole outside a message | Hole inside a message | Slow |
|---|---:|---:|---:|---:|---:|
| engine | 3,731 | 7.9% | 26.6% | 64.9% | 0.7% |
| hand | 4,378 | 3.8% | 25.5% | 68.4% | 2.3% |
| control | 3,381 | 2.4% | 36.1% | 60.8% | 0.7% |

A hole is at least 5 µs without progress. Holes inside the control's work cannot come from the engine. Slow means that the holes are too short to account for the wait.

| Subject | Holes per s outside | inside | Longest µs outside | inside | Put aside by other tasks, µs per s | Work per message, ns | in the slowest 10,000 |
|---|---:|---:|---:|---:|---:|---:|---:|
| engine | 13 | 90 | 222.5 | 169.8 | 239 | 93.6 | 173.8 |
| hand | 11 | 89 | 172.0 | 177.1 | 180 | 105.7 | 207.6 |
| control | 47 | 310 | 470.8 | 225.9 | 256 | 100.5 | 165.0 |

The start, the causes, the hand-written book and the control decide nothing about the target.
