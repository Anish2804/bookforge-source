# baseline-w2-20261229T235457Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed events after a 50,000-order opening state, 10 randomized paired blocks. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, pinned to CPU 0 (quietest core in an idle scan), governor powersave. Latency is nanoseconds per L3 mutation on decoded input, including the 12.0 ns median empty timer bracket. Parsing, publication and networking are excluded.

| Subject | M events/s | ns/event | p50 | p95 | p99 | p99.9 | p99.99 | max | Book MiB | Time vs B2 (95% CI) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| B0 | 6.53 | 153.22 | 153 | 317 | 460 | 779 | 3534 | 240055 | 4.9 | 4.94 (4.84–5.04) |
| B1 | 11.01 | 90.79 | 103 | 201 | 284 | 551 | 2579 | 204440 | 10.5 | 2.97 (2.88–3.06) |
| B2 | 31.83 | 31.42 | 50 | 78 | 130 | 314 | 762 | 119160 | 7.0 | 1.00 (1.00–1.00) |

## Open-loop load, B2

Capacity with per-event timing enabled: 17.0 M/s. Latency runs from intended arrival, 5 repeats pooled. Stolen time is when interrupts or preemption kept the pinned thread off its core; it is included in every latency.

| Load | Stable | p50 | p99 | p99.9 | max | Stolen | Longest stall |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 99 | 586 | 6,997 | 112,005 | 0.16% | 111.9 µs |
| 25% | yes | 85 | 1,893 | 8,414 | 102,811 | 0.169% | 102.7 µs |
| 50% | yes | 78 | 579 | 18,883 | 106,828 | 0.113% | 106.5 µs |
| 75% | yes | 86 | 9,787 | 27,047 | 105,202 | 0.107% | 104.9 µs |
| 90% | yes | 120 | 31,428 | 52,381 | 57,095 | 0.157% | 30.0 µs |
| 100% | yes | 9,086 | 182,857 | 208,254 | 212,661 | 0.162% | 30.7 µs |
| 120% | no | 4,930,370 | 11,892,486 | 12,488,465 | 12,533,081 | 0.171% | 104.4 µs |
| 150% | no | 9,860,740 | 21,075,977 | 22,051,215 | 22,151,218 | 0.253% | 36.3 µs |
