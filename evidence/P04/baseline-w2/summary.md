# baseline-w2-20261228T211734Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed events after a 50,000-order opening state, 10 randomized paired blocks. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, pinned to CPU 0 (quietest core in an idle scan), governor powersave. Latency is nanoseconds per L3 mutation on decoded input, including the 12.0 ns median empty timer bracket. Parsing, publication and networking are excluded.

| Subject | M events/s | ns/event | p50 | p95 | p99 | p99.9 | p99.99 | max | Book MiB | Time vs B2 (95% CI) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| B0 | 6.59 | 151.83 | 153 | 309 | 415 | 679 | 3033 | 132923 | 4.9 | 4.86 (4.83–4.89) |
| B1 | 11.07 | 90.37 | 102 | 191 | 242 | 470 | 2244 | 134601 | 10.5 | 2.89 (2.88–2.90) |
| B2 | 32.03 | 31.22 | 50 | 76 | 111 | 287 | 511 | 131670 | 7.0 | 1.00 (1.00–1.00) |

## Open-loop load, B2

Capacity with per-event timing enabled: 17.0 M/s. Latency runs from intended arrival, 5 repeats pooled. Stolen time is when interrupts or preemption kept the pinned thread off its core; it is included in every latency.

| Load | Stable | p50 | p99 | p99.9 | max | Stolen | Longest stall |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 99 | 713 | 7,348 | 50,514 | 0.203% | 50.5 µs |
| 25% | yes | 86 | 2,297 | 9,872 | 124,464 | 0.222% | 124.0 µs |
| 50% | yes | 78 | 2,009 | 16,854 | 37,673 | 0.218% | 22.7 µs |
| 75% | yes | 86 | 13,469 | 26,963 | 40,854 | 0.208% | 27.3 µs |
| 90% | yes | 118 | 26,632 | 93,121 | 125,604 | 0.125% | 125.0 µs |
| 100% | yes | 23,067 | 275,978 | 329,312 | 334,080 | 0.272% | 16.1 µs |
| 120% | no | 4,903,280 | 11,757,036 | 12,325,925 | 12,370,030 | 0.127% | 16.2 µs |
| 150% | no | 9,806,560 | 21,238,517 | 22,267,935 | 22,326,128 | 0.135% | 15.8 µs |
