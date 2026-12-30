# tail-20261230T042125Z

Synthetic workload `balanced`, seed 73, 10,000,000 messages per run, 12 blocks on a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. 4.49 M messages/s, 50% of the capacity of 8.99 M/s, one message per datagram. The quietest processor was chosen before each block.

**Target MISSED**, judged on whole runs. Latency in ns from scheduled arrival to the published view, medians over blocks.

| Subject | p50 | p75 | p90 | p95 | p99 | p99.9 | p99.99 | max | mean |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| engine | 115 | 127 | 139 | 148 | 379 | 23,713 | 118,095 | 178,626 | 227 |
| hand | 125 | 140 | 155 | 167 | 945 | 25,525 | 134,179 | 188,165 | 267 |
| control | 130 | 154 | 197 | 446 | 5,848 | 14,329 | 155,343 | 210,375 | 350 |

The control serves the same schedule with plain memory accesses and no engine. Engine against it: p99 0.07 (0.05–0.10), p99.9 1.24 (0.33–4.73). Against the hand-written book: p99 0.40 (0.20–0.78), p99.9 0.77 (0.21–2.79).

p99.9 of each block in µs: engine 26.9, 24.5, 22.5, 16.7, 24.1, 25.1, 18.1, 23.7, 971.9, 19.3, 19.8, 23.7; hand 25.4, 25.7, 42.3, 18.2, 18.8, 27.2, 3982.2, 20.6, 19.7, 35.8, 34.8, 23.8; control 17.5, 18.2, 11.4, 13.5, 14.7, 4198.9, 11.1, 13.9, 10.7, 41.6, 10.4, 19.3.

## The first 10,000 messages and the rest

| | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| engine, start | 183 | 25,870 | 28,836 | 31,746 | 32,008 | 32,016 |
| engine, rest | 115 | 148 | 362 | 21,817 | 116,402 | 178,626 |
| hand, start | 144 | 22,284 | 26,245 | 28,511 | 28,688 | 28,695 |
| hand, rest | 125 | 167 | 887 | 24,515 | 120,952 | 173,363 |
| control, start | 168 | 21,898 | 34,127 | 37,354 | 37,753 | 37,783 |
| control, rest | 130 | 445 | 5,808 | 13,718 | 155,343 | 210,375 |

## What messages later than 10 µs waited for

| Subject | Late per million | Start | Hole outside a message | Hole inside a message | Slow |
|---|---:|---:|---:|---:|---:|
| engine | 3,123 | 9.2% | 26.4% | 64.4% | 0.0% |
| hand | 4,011 | 4.8% | 20.9% | 74.1% | 0.2% |
| control | 2,500 | 2.9% | 43.1% | 53.0% | 1.0% |

A hole is at least 5 µs without progress. Holes inside the control's work cannot come from the engine. Slow means that the holes are too short to account for the wait.

| Subject | Holes per s outside | inside | Longest µs outside | inside | Put aside by other tasks, µs per s | Work per message, ns | in the slowest 10,000 |
|---|---:|---:|---:|---:|---:|---:|---:|
| engine | 8 | 55 | 452.1 | 814.4 | 311 | 94.6 | 251.5 |
| hand | 8 | 56 | 359.6 | 4797.0 | 564 | 105.7 | 587.7 |
| control | 26 | 179 | 5024.3 | 342.2 | 661 | 100.0 | 311.0 |

The start, the causes, the hand-written book and the control decide nothing about the target.
