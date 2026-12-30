# tail-20261230T125027Z

Synthetic workload `balanced`, seed 73, 10,000,000 messages per run, 12 blocks on a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. 4.47 M messages/s, 50% of the capacity of 8.94 M/s, one message per datagram. The quietest processor was chosen before each block.

**Target MISSED**, judged on whole runs. Latency in ns from scheduled arrival to the published view, medians over blocks.

| Subject | p50 | p75 | p90 | p95 | p99 | p99.9 | p99.99 | max | mean |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| engine | 115 | 128 | 141 | 150 | 759 | 25,706 | 125,291 | 207,856 | 284 |
| hand | 126 | 141 | 156 | 169 | 1,377 | 23,522 | 109,206 | 155,652 | 247 |
| control | 129 | 154 | 196 | 446 | 5,968 | 15,367 | 149,206 | 212,124 | 350 |

The control serves the same schedule with plain memory accesses and no engine. Engine against it: p99 0.18 (0.10–0.33), p99.9 1.24 (0.30–5.08). Against the hand-written book: p99 0.43 (0.11–1.71), p99.9 0.76 (0.15–3.76).

p99.9 of each block in µs: engine 31.0, 19.4, 27.2, 25.1, 25.9, 20.7, 27.3, 18.0, 25.5, 992.2, 23.0, 1015.9; hand 18.7, 20.7, 22.7, 4239.6, 24.5, 18.3, 4036.4, 26.1, 22.1, 98.2, 19.6, 24.3; control 17.4, 12.2, 134.2, 838.1, 14.7, 12.2, 11.9, 12.7, 719.6, 16.0, 14.6, 45.6.

## The first 10,000 messages and the rest

| | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| engine, start | 182 | 26,527 | 31,111 | 33,121 | 33,333 | 33,344 |
| engine, rest | 115 | 150 | 632 | 25,347 | 125,291 | 207,856 |
| hand, start | 131 | 14,706 | 18,152 | 18,859 | 18,942 | 18,961 |
| hand, rest | 126 | 168 | 1,298 | 23,238 | 109,206 | 155,652 |
| control, start | 168 | 15,616 | 33,386 | 35,714 | 35,932 | 35,932 |
| control, rest | 129 | 445 | 5,938 | 14,949 | 149,206 | 212,124 |

## What messages later than 10 µs waited for

| Subject | Late per million | Start | Hole outside a message | Hole inside a message | Slow |
|---|---:|---:|---:|---:|---:|
| engine | 5,325 | 4.9% | 19.4% | 73.5% | 2.2% |
| hand | 5,835 | 1.8% | 30.3% | 67.6% | 0.3% |
| control | 2,682 | 2.6% | 36.0% | 60.3% | 1.0% |

A hole is at least 5 µs without progress. Holes inside the control's work cannot come from the engine. Slow means that the holes are too short to account for the wait.

| Subject | Holes per s outside | inside | Longest µs outside | inside | Put aside by other tasks, µs per s | Work per message, ns | in the slowest 10,000 |
|---|---:|---:|---:|---:|---:|---:|---:|
| engine | 11 | 130 | 503.8 | 213.9 | 211 | 94.8 | 231.1 |
| hand | 9 | 82 | 5063.7 | 4800.9 | 869 | 106.7 | 605.9 |
| control | 30 | 199 | 231.0 | 247.1 | 233 | 99.5 | 184.4 |

The start, the causes, the hand-written book and the control decide nothing about the target.
