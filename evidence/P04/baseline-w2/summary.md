# baseline-w2-20261228T172709Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed events after a 50,000-order opening state, 10 randomized paired blocks. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, pinned to CPU 1 (quietest core in an idle scan), governor powersave. Latency is nanoseconds per L3 mutation on decoded input, including the 12.0 ns median empty timer bracket. Parsing, publication and networking are excluded.

| Subject | M events/s | ns/event | p50 | p95 | p99 | p99.9 | p99.99 | max | Book MiB | Time vs B2 (95% CI) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| B0 | 6.57 | 152.12 | 152 | 306 | 407 | 668 | 3124 | 130346 | 4.9 | 4.88 (4.87–4.89) |
| B1 | 11.02 | 90.71 | 102 | 195 | 256 | 496 | 2366 | 134710 | 10.5 | 2.91 (2.90–2.92) |
| B2 | 32.09 | 31.16 | 49 | 76 | 115 | 291 | 526 | 130734 | 7.0 | 1.00 (1.00–1.00) |

## Open-loop load, B2

Capacity with per-event timing enabled: 17.0 M/s. Latency runs from intended arrival, 5 repeats pooled. Stolen time is when interrupts or preemption kept the pinned thread off its core; it is included in every latency.

| Load | Stable | p50 | p99 | p99.9 | max | Stolen | Longest stall |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 99 | 703 | 7,046 | 138,720 | 0.186% | 138.5 µs |
| 25% | yes | 85 | 2,200 | 9,442 | 121,111 | 0.23% | 120.9 µs |
| 50% | yes | 78 | 4,761 | 20,708 | 45,208 | 0.272% | 26.8 µs |
| 75% | yes | 86 | 18,709 | 41,799 | 72,436 | 0.216% | 18.4 µs |
| 90% | yes | 120 | 31,111 | 72,381 | 75,743 | 0.145% | 24.2 µs |
| 100% | yes | 5,969 | 291,216 | 305,608 | 308,648 | 0.19% | 16.0 µs |
| 120% | no | 4,754,285 | 11,784,126 | 12,325,925 | 12,378,552 | 0.181% | 15.9 µs |
| 150% | no | 9,644,020 | 20,696,717 | 21,671,955 | 21,774,078 | 0.117% | 123.0 µs |
