# baseline-w2-20261228T150509Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed events after a 50,000-order opening state, 10 randomized paired blocks. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, pinned to CPU 0 (quietest core in an idle scan), governor powersave. Latency is nanoseconds per L3 mutation on decoded input, including the 12.0 ns median empty timer bracket. Parsing, publication and networking are excluded.

| Subject | M events/s | ns/event | p50 | p95 | p99 | p99.9 | p99.99 | max | Book MiB | Time vs B2 (95% CI) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| B0 | 6.57 | 152.28 | 151 | 303 | 398 | 660 | 3167 | 237995 | 4.9 | 4.80 (4.71–4.90) |
| B1 | 11.16 | 89.6 | 101 | 193 | 246 | 477 | 2283 | 199955 | 10.5 | 2.83 (2.76–2.91) |
| B2 | 31.78 | 31.47 | 50 | 76 | 111 | 284 | 529 | 200220 | 7.0 | 1.00 (1.00–1.00) |

## Open-loop load, B2

Capacity with per-event timing enabled: 17.0 M/s. Latency runs from intended arrival, 5 repeats pooled. Stolen time is when interrupts or preemption kept the pinned thread off its core; it is included in every latency.

| Load | Stable | p50 | p99 | p99.9 | max | Stolen | Longest stall |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 100 | 838 | 15,545 | 223,260 | 0.257% | 223.6 µs |
| 25% | yes | 85 | 2,108 | 105,820 | 226,090 | 0.269% | 225.6 µs |
| 50% | yes | 79 | 6,986 | 45,079 | 101,814 | 0.345% | 40.8 µs |
| 75% | yes | 89 | 17,796 | 41,269 | 56,057 | 0.227% | 55.9 µs |
| 90% | yes | 144 | 238,730 | 457,142 | 480,768 | 0.513% | 226.8 µs |
| 100% | yes | 52,804 | 336,084 | 363,174 | 374,055 | 0.174% | 102.3 µs |
| 120% | no | 5,052,275 | 12,109,205 | 12,678,094 | 12,715,851 | 0.121% | 18.2 µs |
| 150% | no | 9,996,189 | 21,021,797 | 21,997,035 | 22,082,128 | 0.364% | 233.8 µs |
