# tail-20261230T000450Z

Synthetic workload `balanced`, seed 73, 10,000,000 messages per run, 12 blocks on a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. 4.48 M messages/s, 50% of the capacity of 8.96 M/s, one message per datagram. The quietest processor was chosen before each block.

**Target MISSED**, judged on whole runs. Latency in ns from scheduled arrival to the published view, medians over blocks.

| Subject | p50 | p75 | p90 | p95 | p99 | p99.9 | p99.99 | max | mean |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| engine | 115 | 128 | 142 | 155 | 5,786 | 23,837 | 76,508 | 113,735 | 286 |
| hand | 126 | 141 | 157 | 172 | 8,799 | 26,882 | 77,037 | 116,437 | 364 |
| control | 129 | 154 | 198 | 450 | 6,349 | 17,071 | 98,730 | 166,938 | 340 |

The control serves the same schedule with plain memory accesses and no engine. Engine against it: p99 0.73 (0.41–1.33), p99.9 1.18 (0.19–7.40). Against the hand-written book: p99 0.71 (0.34–1.52), p99.9 0.76 (0.22–2.65).

p99.9 of each block in µs: engine 3955.1, 22.8, 22.6, 23.7, 23.8, 19.0, 23.9, 22.8, 24.9, 40.0, 26.9, 958.3; hand 1236.0, 2952.8, 228.6, 25.2, 30.6, 23.6, 26.3, 27.2, 24.0, 44.9, 26.4, 26.6; control 13.3, 17.5, 14.3, 26.4, 16.7, 13.1, 21.3, 3995.8, 1097.1, 95.7, 15.8, 15.3.

## The first 10,000 messages and the rest

| | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| engine, start | 192 | 26,176 | 27,936 | 29,312 | 29,597 | 29,622 |
| engine, rest | 115 | 154 | 5,348 | 23,403 | 76,508 | 113,735 |
| hand, start | 134 | 15,113 | 20,083 | 20,874 | 21,033 | 21,052 |
| hand, rest | 126 | 172 | 8,734 | 26,883 | 77,142 | 116,437 |
| control, start | 167 | 9,439 | 31,693 | 35,343 | 35,647 | 35,649 |
| control, rest | 129 | 449 | 6,327 | 16,734 | 98,730 | 166,938 |

## What messages later than 10 µs waited for

| Subject | Late per million | Start | Hole outside a message | Hole inside a message | Slow |
|---|---:|---:|---:|---:|---:|
| engine | 7,708 | 3.9% | 23.4% | 72.3% | 0.4% |
| hand | 9,842 | 0.9% | 24.1% | 74.1% | 0.9% |
| control | 4,496 | 1.3% | 25.9% | 72.3% | 0.5% |

A hole is at least 5 µs without progress. Holes inside the control's work cannot come from the engine. Slow means that the holes are too short to account for the wait.

| Subject | Holes per s outside | inside | Longest µs outside | inside | Put aside by other tasks, µs per s | Work per message, ns | in the slowest 10,000 |
|---|---:|---:|---:|---:|---:|---:|---:|
| engine | 18 | 178 | 319.9 | 4799.6 | 619 | 96.5 | 578.2 |
| hand | 16 | 168 | 210.6 | 3809.8 | 555 | 107.0 | 490.8 |
| control | 37 | 373 | 365.9 | 4801.7 | 661 | 99.9 | 620.7 |

The start, the causes, the hand-written book and the control decide nothing about the target.
