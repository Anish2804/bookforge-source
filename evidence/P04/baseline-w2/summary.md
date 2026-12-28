# baseline-w2-20261228T205506Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed events after a 50,000-order opening state, 10 randomized paired blocks. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, pinned to CPU 1 (quietest core in an idle scan), governor powersave. Latency is nanoseconds per L3 mutation on decoded input, including the 12.0 ns median empty timer bracket. Parsing, publication and networking are excluded.

| Subject | M events/s | ns/event | p50 | p95 | p99 | p99.9 | p99.99 | max | Book MiB | Time vs B2 (95% CI) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| B0 | 6.6 | 151.57 | 152 | 311 | 423 | 684 | 3140 | 132986 | 4.9 | 4.86 (4.83–4.89) |
| B1 | 11.06 | 90.43 | 102 | 193 | 248 | 483 | 2386 | 130119 | 10.5 | 2.90 (2.88–2.92) |
| B2 | 31.98 | 31.27 | 49 | 76 | 113 | 289 | 536 | 18656 | 7.0 | 1.00 (1.00–1.00) |

## Open-loop load, B2

Capacity with per-event timing enabled: 17.1 M/s. Latency runs from intended arrival, 5 repeats pooled. Stolen time is when interrupts or preemption kept the pinned thread off its core; it is included in every latency.

| Load | Stable | p50 | p99 | p99.9 | max | Stolen | Longest stall |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 99 | 587 | 6,469 | 123,950 | 0.159% | 123.9 µs |
| 25% | yes | 85 | 2,171 | 9,182 | 132,661 | 0.182% | 129.8 µs |
| 50% | yes | 78 | 3,712 | 20,863 | 44,349 | 0.284% | 26.9 µs |
| 75% | yes | 86 | 16,802 | 30,687 | 43,819 | 0.273% | 16.6 µs |
| 90% | yes | 119 | 29,629 | 73,015 | 177,116 | 0.223% | 51.6 µs |
| 100% | yes | 9,033 | 463,915 | 477,460 | 479,330 | 0.213% | 24.9 µs |
| 120% | no | 4,862,645 | 11,946,665 | 12,515,554 | 12,553,208 | 0.136% | 25.2 µs |
| 150% | no | 9,833,650 | 20,913,437 | 21,888,675 | 21,954,982 | 0.241% | 124.9 µs |
