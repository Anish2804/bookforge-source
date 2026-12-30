# baseline-w2-20261230T124218Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed events after a 50,000-order opening state, 10 randomized paired blocks. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, pinned to CPU 1 (quietest core in an idle scan), governor powersave. Latency is nanoseconds per L3 mutation on decoded input, including the 12.0 ns median empty timer bracket. Parsing, publication and networking are excluded.

| Subject | M events/s | ns/event | p50 | p95 | p99 | p99.9 | p99.99 | max | Book MiB | Time vs B2 (95% CI) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| B0 | 6.52 | 153.34 | 153 | 302 | 397 | 658 | 2778 | 213306 | 4.9 | 4.79 (4.76–4.81) |
| B1 | 10.94 | 91.38 | 102 | 192 | 244 | 472 | 2219 | 208275 | 10.5 | 2.83 (2.82–2.85) |
| B2 | 31.08 | 32.17 | 49 | 76 | 113 | 287 | 516 | 212081 | 7.0 | 1.00 (1.00–1.00) |

## Open-loop load, B2

Capacity with per-event timing enabled: 17.1 M/s. Latency runs from intended arrival, 5 repeats pooled. Stolen time is when interrupts or preemption kept the pinned thread off its core; it is included in every latency.

| Load | Stable | p50 | p99 | p99.9 | max | Stolen | Longest stall |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 102 | 4,412 | 41,269 | 139,022 | 1.049% | 139.7 µs |
| 25% | yes | 86 | 12,257 | 74,920 | 135,562 | 1.31% | 135.4 µs |
| 50% | yes | 81 | 44,127 | 118,941 | 170,269 | 0.947% | 137.5 µs |
| 75% | yes | 94 | 234,497 | 311,534 | 350,187 | 1.109% | 211.7 µs |
| 90% | yes | 198 | 452,063 | 519,788 | 523,357 | 0.848% | 211.2 µs |
| 100% | no | 584,127 | 1,137,777 | 1,144,550 | 1,146,834 | 0.694% | 209.9 µs |
| 120% | no | 5,499,259 | 13,138,623 | 13,707,512 | 13,762,124 | 0.701% | 229.7 µs |
| 150% | no | 10,239,999 | 22,809,733 | 23,893,331 | 24,003,894 | 0.777% | 236.5 µs |
