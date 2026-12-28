# baseline-w2-20261228T141246Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed events after a 50,000-order opening state, 10 randomized paired blocks. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, one pinned core, governor powersave. Latency is nanoseconds per L3 mutation on decoded input, including about 12 ns of timer bracket. Parsing, publication and networking are excluded.

| Subject | M events/s | ns/event | p50 | p95 | p99 | p99.9 | p99.99 | max | Book MiB | Time vs B2 (95% CI) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| B0 | 6.21 | 161.16 | 155 | 374 | 580 | 1022 | 8811 | 154259 | 4.9 | 4.98 (4.81–5.16) |
| B1 | 10.31 | 97.03 | 104 | 211 | 324 | 611 | 2982 | 118110 | 10.5 | 3.01 (2.89–3.13) |
| B2 | 30.96 | 32.3 | 50 | 80 | 143 | 348 | 1221 | 124145 | 7.0 | 1.00 (1.00–1.00) |

## Open-loop load, B2

Capacity with per-event timing enabled: 17.3 M/s. Latency runs from intended arrival.

| Load | Stable | p50 | p99 | p99.9 | max |
|---:|---|---:|---:|---:|---:|
| 10% | yes | 105 | 3,096 | 16,816 | 121,531 |
| 25% | yes | 96 | 253,968 | 346,243 | 393,966 |
| 50% | yes | 105 | 663,703 | 788,994 | 798,953 |
| 75% | yes | 29,206 | 1,395,132 | 1,415,449 | 1,415,559 |
| 90% | no | 2,228,148 | 3,521,692 | 3,560,396 | 3,560,396 |
| 100% | no | 1,120,846 | 3,264,338 | 3,266,463 | 3,266,463 |
| 120% | no | 6,284,867 | 12,786,454 | 12,886,044 | 12,886,044 |
| 150% | no | 11,865,395 | 27,035,764 | 27,283,479 | 27,283,479 |
