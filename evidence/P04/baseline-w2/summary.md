# baseline-w2-20261229T002849Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed events after a 50,000-order opening state, 10 randomized paired blocks. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, pinned to CPU 3 (quietest core in an idle scan), governor powersave. Latency is nanoseconds per L3 mutation on decoded input, including the 12.0 ns median empty timer bracket. Parsing, publication and networking are excluded.

| Subject | M events/s | ns/event | p50 | p95 | p99 | p99.9 | p99.99 | max | Book MiB | Time vs B2 (95% CI) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| B0 | 6.52 | 153.33 | 153 | 312 | 420 | 682 | 3628 | 57995 | 4.9 | 4.89 (4.84–4.94) |
| B1 | 11.02 | 90.77 | 102 | 194 | 251 | 490 | 2398 | 212969 | 10.5 | 2.88 (2.85–2.91) |
| B2 | 31.86 | 31.38 | 50 | 76 | 117 | 286 | 525 | 18913 | 7.0 | 1.00 (1.00–1.00) |

## Open-loop load, B2

Capacity with per-event timing enabled: 17.0 M/s. Latency runs from intended arrival, 5 repeats pooled. Stolen time is when interrupts or preemption kept the pinned thread off its core; it is included in every latency.

| Load | Stable | p50 | p99 | p99.9 | max | Stolen | Longest stall |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 99 | 1,122 | 8,762 | 140,403 | 0.283% | 140.4 µs |
| 25% | yes | 86 | 7,112 | 3,162,751 | 3,846,895 | 0.91% | 3838.0 µs |
| 50% | yes | 78 | 2,798 | 18,933 | 32,574 | 0.243% | 19.4 µs |
| 75% | yes | 88 | 20,568 | 44,867 | 80,243 | 0.274% | 22.4 µs |
| 90% | yes | 128 | 87,407 | 185,396 | 202,070 | 0.332% | 52.1 µs |
| 100% | yes | 24,108 | 1,158,095 | 1,171,640 | 1,176,718 | 0.217% | 21.4 µs |
| 120% | no | 4,943,915 | 12,271,745 | 12,840,634 | 12,882,522 | 0.157% | 24.2 µs |
| 150% | no | 9,806,560 | 21,130,156 | 22,159,574 | 22,230,439 | 0.357% | 124.6 µs |
