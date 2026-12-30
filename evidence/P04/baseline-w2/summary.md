# baseline-w2-20261230T041307Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed events after a 50,000-order opening state, 10 randomized paired blocks. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, pinned to CPU 1 (quietest core in an idle scan), governor powersave. Latency is nanoseconds per L3 mutation on decoded input, including the 12.0 ns median empty timer bracket. Parsing, publication and networking are excluded.

| Subject | M events/s | ns/event | p50 | p95 | p99 | p99.9 | p99.99 | max | Book MiB | Time vs B2 (95% CI) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| B0 | 6.58 | 151.9 | 152 | 299 | 392 | 646 | 2830 | 257821 | 4.9 | 4.87 (4.84–4.90) |
| B1 | 11.09 | 90.18 | 102 | 191 | 242 | 470 | 2366 | 128607 | 10.5 | 2.89 (2.87–2.91) |
| B2 | 32.08 | 31.18 | 49 | 76 | 114 | 287 | 519 | 133467 | 7.0 | 1.00 (1.00–1.00) |

## Open-loop load, B2

Capacity with per-event timing enabled: 17.1 M/s. Latency runs from intended arrival, 5 repeats pooled. Stolen time is when interrupts or preemption kept the pinned thread off its core; it is included in every latency.

| Load | Stable | p50 | p99 | p99.9 | max | Stolen | Longest stall |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 99 | 1,291 | 2,681,904 | 5,276,138 | 0.415% | 5276.4 µs |
| 25% | yes | 85 | 2,081 | 7,566 | 125,864 | 0.112% | 125.8 µs |
| 50% | yes | 78 | 468 | 24,054 | 246,371 | 0.127% | 245.8 µs |
| 75% | yes | 86 | 15,244 | 150,264 | 244,403 | 0.173% | 244.0 µs |
| 90% | yes | 118 | 67,724 | 218,412 | 236,969 | 0.096% | 129.3 µs |
| 100% | yes | 3,016 | 118,095 | 134,179 | 140,544 | 0.103% | 17.0 µs |
| 120% | no | 4,862,645 | 12,082,115 | 12,678,094 | 12,713,961 | 0.173% | 243.2 µs |
| 150% | no | 9,752,380 | 20,750,897 | 21,780,315 | 21,887,972 | 0.11% | 125.2 µs |
