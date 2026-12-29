# baseline-w2-20261229T112819Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed events after a 50,000-order opening state, 10 randomized paired blocks. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, pinned to CPU 1 (quietest core in an idle scan), governor powersave. Latency is nanoseconds per L3 mutation on decoded input, including the 12.0 ns median empty timer bracket. Parsing, publication and networking are excluded.

| Subject | M events/s | ns/event | p50 | p95 | p99 | p99.9 | p99.99 | max | Book MiB | Time vs B2 (95% CI) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| B0 | 6.54 | 152.84 | 153 | 314 | 426 | 686 | 3490 | 123549 | 4.9 | 4.90 (4.85–4.96) |
| B1 | 11.04 | 90.59 | 102 | 192 | 246 | 478 | 2381 | 28151 | 10.5 | 2.91 (2.88–2.93) |
| B2 | 32.04 | 31.21 | 50 | 76 | 118 | 289 | 527 | 50663 | 7.0 | 1.00 (1.00–1.00) |

## Open-loop load, B2

Capacity with per-event timing enabled: 17.1 M/s. Latency runs from intended arrival, 5 repeats pooled. Stolen time is when interrupts or preemption kept the pinned thread off its core; it is included in every latency.

| Load | Stable | p50 | p99 | p99.9 | max | Stolen | Longest stall |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 99 | 582 | 6,945 | 128,934 | 0.165% | 129.4 µs |
| 25% | yes | 85 | 2,193 | 8,441 | 129,563 | 0.152% | 129.5 µs |
| 50% | yes | 78 | 1,837 | 42,433 | 224,959 | 0.219% | 211.0 µs |
| 75% | yes | 87 | 22,690 | 71,534 | 124,466 | 0.318% | 124.1 µs |
| 90% | yes | 117 | 26,608 | 44,867 | 56,790 | 0.108% | 17.4 µs |
| 100% | yes | 7,108 | 405,502 | 436,825 | 440,544 | 0.146% | 15.5 µs |
| 120% | no | 4,822,010 | 11,973,755 | 12,542,644 | 12,602,404 | 0.084% | 19.4 µs |
| 150% | no | 9,806,560 | 21,130,157 | 22,159,575 | 22,239,131 | 0.138% | 32.7 µs |
