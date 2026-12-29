# baseline-w2-20261229T064228Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed events after a 50,000-order opening state, 10 randomized paired blocks. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, pinned to CPU 0 (quietest core in an idle scan), governor powersave. Latency is nanoseconds per L3 mutation on decoded input, including the 12.0 ns median empty timer bracket. Parsing, publication and networking are excluded.

| Subject | M events/s | ns/event | p50 | p95 | p99 | p99.9 | p99.99 | max | Book MiB | Time vs B2 (95% CI) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| B0 | 6.57 | 152.09 | 152 | 306 | 404 | 662 | 2949 | 75228 | 4.9 | 4.87 (4.85–4.90) |
| B1 | 11.02 | 90.76 | 102 | 191 | 242 | 471 | 2291 | 216168 | 10.5 | 2.91 (2.89–2.93) |
| B2 | 32.03 | 31.22 | 50 | 76 | 113 | 286 | 504 | 212865 | 7.0 | 1.00 (1.00–1.00) |

## Open-loop load, B2

Capacity with per-event timing enabled: 17.0 M/s. Latency runs from intended arrival, 5 repeats pooled. Stolen time is when interrupts or preemption kept the pinned thread off its core; it is included in every latency.

| Load | Stable | p50 | p99 | p99.9 | max | Stolen | Longest stall |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 99 | 1,246 | 9,163 | 339,452 | 0.31% | 339.9 µs |
| 25% | yes | 85 | 2,341 | 9,833 | 48,910 | 0.261% | 48.8 µs |
| 50% | yes | 78 | 1,989 | 18,555 | 39,886 | 0.201% | 20.9 µs |
| 75% | yes | 86 | 12,968 | 31,957 | 45,673 | 0.175% | 32.6 µs |
| 90% | yes | 121 | 31,111 | 52,063 | 61,580 | 0.251% | 49.3 µs |
| 100% | yes | 4,970 | 207,830 | 224,338 | 235,830 | 0.273% | 23.3 µs |
| 120% | no | 4,794,920 | 11,648,676 | 12,217,565 | 12,248,866 | 0.212% | 214.7 µs |
| 150% | no | 9,725,290 | 20,805,077 | 21,780,315 | 21,874,516 | 0.203% | 129.5 µs |
