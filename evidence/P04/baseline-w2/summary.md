# baseline-w2-20261228T175706Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed events after a 50,000-order opening state, 10 randomized paired blocks. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, pinned to CPU 0 (quietest core in an idle scan), governor powersave. Latency is nanoseconds per L3 mutation on decoded input, including the 12.0 ns median empty timer bracket. Parsing, publication and networking are excluded.

| Subject | M events/s | ns/event | p50 | p95 | p99 | p99.9 | p99.99 | max | Book MiB | Time vs B2 (95% CI) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| B0 | 6.51 | 153.5 | 153 | 308 | 411 | 673 | 3151 | 310401 | 4.9 | 4.88 (4.85–4.91) |
| B1 | 11.03 | 90.65 | 102 | 194 | 248 | 482 | 2477 | 213092 | 10.5 | 2.90 (2.87–2.92) |
| B2 | 31.91 | 31.34 | 50 | 76 | 120 | 291 | 568 | 210908 | 7.0 | 1.00 (1.00–1.00) |

## Open-loop load, B2

Capacity with per-event timing enabled: 17.0 M/s. Latency runs from intended arrival, 5 repeats pooled. Stolen time is when interrupts or preemption kept the pinned thread off its core; it is included in every latency.

| Load | Stable | p50 | p99 | p99.9 | max | Stolen | Longest stall |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 99 | 843 | 11,768 | 214,607 | 0.248% | 215.3 µs |
| 25% | yes | 85 | 2,409 | 102,857 | 267,889 | 0.327% | 236.0 µs |
| 50% | yes | 78 | 1,506 | 19,890 | 124,045 | 0.195% | 123.7 µs |
| 75% | yes | 86 | 13,727 | 32,063 | 118,779 | 0.207% | 118.3 µs |
| 90% | yes | 124 | 159,576 | 294,603 | 298,489 | 0.269% | 22.5 µs |
| 100% | yes | 1,553 | 197,248 | 209,947 | 212,231 | 0.134% | 27.1 µs |
| 120% | no | 4,835,555 | 12,109,205 | 12,678,094 | 12,731,175 | 0.325% | 211.1 µs |
| 150% | no | 9,752,380 | 21,238,517 | 22,213,755 | 22,305,613 | 0.395% | 213.2 µs |
