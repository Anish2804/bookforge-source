# baseline-w2-20261228T192039Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed events after a 50,000-order opening state, 10 randomized paired blocks. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, pinned to CPU 2 (quietest core in an idle scan), governor powersave. Latency is nanoseconds per L3 mutation on decoded input, including the 12.0 ns median empty timer bracket. Parsing, publication and networking are excluded.

| Subject | M events/s | ns/event | p50 | p95 | p99 | p99.9 | p99.99 | max | Book MiB | Time vs B2 (95% CI) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| B0 | 6.54 | 152.91 | 152 | 306 | 405 | 666 | 3191 | 397209 | 4.9 | 4.92 (4.78–5.06) |
| B1 | 10.99 | 90.98 | 102 | 191 | 243 | 470 | 2221 | 327777 | 10.5 | 2.90 (2.87–2.92) |
| B2 | 31.8 | 31.44 | 49 | 76 | 112 | 290 | 563 | 323283 | 7.0 | 1.00 (1.00–1.00) |

## Open-loop load, B2

Capacity with per-event timing enabled: 17.1 M/s. Latency runs from intended arrival, 5 repeats pooled. Stolen time is when interrupts or preemption kept the pinned thread off its core; it is included in every latency.

| Load | Stable | p50 | p99 | p99.9 | max | Stolen | Longest stall |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 99 | 1,335 | 103,280 | 392,901 | 0.393% | 392.8 µs |
| 25% | yes | 85 | 2,760 | 62,857 | 237,113 | 0.368% | 236.7 µs |
| 50% | yes | 78 | 9,165 | 157,460 | 327,051 | 0.436% | 326.6 µs |
| 75% | yes | 87 | 22,544 | 101,375 | 160,197 | 0.423% | 159.9 µs |
| 90% | yes | 120 | 79,576 | 195,132 | 228,221 | 0.268% | 227.3 µs |
| 100% | yes | 20,721 | 378,412 | 382,645 | 384,681 | 0.447% | 225.7 µs |
| 120% | no | 5,079,364 | 12,813,543 | 13,382,432 | 13,413,337 | 0.703% | 311.1 µs |
| 150% | no | 9,833,650 | 21,130,157 | 22,105,395 | 22,181,445 | 0.529% | 224.0 µs |
