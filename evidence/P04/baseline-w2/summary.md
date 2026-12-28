# baseline-w2-20261228T141427Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed events after a 50,000-order opening state, 10 randomized paired blocks. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, one pinned core, pinned to CPU 2 (quietest core in an idle scan), governor powersave. Latency is nanoseconds per L3 mutation on decoded input, including about 12 ns of timer bracket. Parsing, publication and networking are excluded.

| Subject | M events/s | ns/event | p50 | p95 | p99 | p99.9 | p99.99 | max | Book MiB | Time vs B2 (95% CI) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| B0 | 5.75 | 173.95 | 159 | 362 | 514 | 854 | 14277 | 298570 | 4.9 | 5.41 (5.20–5.62) |
| B1 | 9.98 | 100.15 | 109 | 248 | 400 | 680 | 10392 | 3009082 | 10.5 | 3.08 (2.97–3.20) |
| B2 | 31.13 | 32.12 | 50 | 81 | 147 | 382 | 2681 | 243670 | 7.0 | 1.00 (1.00–1.00) |

## Open-loop load, B2

Capacity with per-event timing enabled: 15.8 M/s. Latency runs from intended arrival, 5 repeats pooled. Stolen time is when interrupts or preemption kept the pinned thread off its core; it is included in every latency.

| Load | Stable | p50 | p99 | p99.9 | max | Stolen | Longest stall |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 103 | 9,786 | 136,296 | 382,993 | 2.175% | 382.8 µs |
| 25% | yes | 86 | 8,435 | 158,730 | 329,500 | 1.239% | 329.2 µs |
| 50% | yes | 82 | 21,002 | 152,804 | 233,557 | 2.134% | 222.0 µs |
| 75% | yes | 115 | 95,873 | 187,513 | 267,776 | 3.438% | 256.0 µs |
| 90% | yes | 185 | 168,465 | 223,492 | 235,200 | 2.443% | 220.4 µs |
| 100% | no | 48,465 | 3,013,756 | 3,061,163 | 3,063,541 | 2.85% | 498.5 µs |
| 120% | no | 5,201,269 | 14,249,311 | 14,899,470 | 14,934,286 | 2.589% | 204.6 µs |
| 150% | no | 11,025,607 | 23,405,712 | 24,489,310 | 24,566,039 | 3.094% | 274.5 µs |
