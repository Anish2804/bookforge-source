# baseline-w2-20261229T161553Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed events after a 50,000-order opening state, 10 randomized paired blocks. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, pinned to CPU 3 (quietest core in an idle scan), governor powersave. Latency is nanoseconds per L3 mutation on decoded input, including the 12.0 ns median empty timer bracket. Parsing, publication and networking are excluded.

| Subject | M events/s | ns/event | p50 | p95 | p99 | p99.9 | p99.99 | max | Book MiB | Time vs B2 (95% CI) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| B0 | 6.58 | 151.98 | 152 | 303 | 400 | 655 | 2827 | 163803 | 4.9 | 4.84 (4.81–4.88) |
| B1 | 11.05 | 90.51 | 102 | 192 | 243 | 470 | 2162 | 225000 | 10.5 | 2.89 (2.86–2.91) |
| B2 | 31.95 | 31.3 | 50 | 76 | 112 | 286 | 501 | 30050 | 7.0 | 1.00 (1.00–1.00) |

## Open-loop load, B2

Capacity with per-event timing enabled: 17.1 M/s. Latency runs from intended arrival, 5 repeats pooled. Stolen time is when interrupts or preemption kept the pinned thread off its core; it is included in every latency.

| Load | Stable | p50 | p99 | p99.9 | max | Stolen | Longest stall |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 99 | 579 | 5,910 | 134,488 | 0.133% | 134.8 µs |
| 25% | yes | 85 | 1,830 | 7,805 | 126,320 | 0.164% | 126.1 µs |
| 50% | yes | 78 | 371 | 14,647 | 123,869 | 0.094% | 123.7 µs |
| 75% | yes | 86 | 9,257 | 49,947 | 139,122 | 0.123% | 138.9 µs |
| 90% | yes | 119 | 24,022 | 77,248 | 80,561 | 0.107% | 24.9 µs |
| 100% | yes | 28,783 | 182,433 | 188,783 | 190,751 | 0.166% | 22.1 µs |
| 120% | no | 5,092,909 | 12,082,116 | 12,651,004 | 12,700,607 | 0.237% | 124.2 µs |
| 150% | no | 9,833,650 | 21,130,157 | 22,159,575 | 22,216,038 | 0.098% | 16.2 µs |
