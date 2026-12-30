# engine-matrix-20261230T124510Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed messages. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, engine on CPU 1, governor powersave, mains power. Ratios carry paired 95% intervals over 10 blocks. Hardware counters: BLOCKED (perf_event_paranoid=4).

## Datagram to published view

Capacity 8.93 M messages/s with one message per datagram and per-datagram timing. The table is at 50% of that, in ns from scheduled arrival, medians over blocks. Target MISSED.

| Subject | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| off | 115 | 153 | 720 | 14,527 | 25,990 | 32,573 |
| hand | 124 | 165 | 1,394 | 26,304 | 44,656 | 46,841 |
| ring | 286 | 2,450 | 17,132 | 126,772 | 207,407 | 213,198 |
| batch-16 | 1,124 | 1,665 | 2,888 | 62,963 | 199,576 | 210,489 |
| ring: wait only | 159 | 2,300 | 16,969 | 126,772 | 207,195 | 213,032 |

| Closed loop | M messages/s | Allocations |
|---|---:|---:|
| engine-1 | 8.93 | 0 |
| engine-16 | 16.23 | 0 |
| hand-1 | 8.04 | 0 |
| hand-16 | 13.60 | 0 |

Engine book against hand-written book, time per message: 0.901 (0.897–0.906) at 1 per datagram, 0.840 (0.831–0.850) at 16 per datagram.

## Load

| Load | Stable | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 169 | 228 | 645 | 7,757 | 175,238 | 259,172 |
| 25% | yes | 134 | 186 | 2,431 | 118,095 | 211,640 | 290,747 |
| 50% | yes | 115 | 157 | 3,456 | 199,788 | 436,825 | 468,190 |
| 75% | yes | 112 | 199 | 11,213 | 137,142 | 247,195 | 257,830 |
| 90% | yes | 114 | 1,392 | 36,719 | 157,883 | 215,873 | 220,375 |
| 100% | yes | 119 | 20,267 | 123,174 | 194,709 | 196,825 | 197,572 |
| 120% | no | 5,864,973 | 11,350,687 | 12,921,904 | 13,274,073 | 13,291,822 | 13,291,822 |
| 150% | no | 14,628,570 | 27,469,204 | 28,606,981 | 29,139,667 | 29,139,667 | 29,139,667 |

## Observers

| Condition | Observer | p99 ratio | | p99.9 ratio | | Samples dropped |
|---|---|---|---|---|---|---:|
| half load | wake | 13.588 (11.048–16.712) | MISSED | 1.437 (1.006–2.052) | INCONCLUSIVE | 0 of 0 |
| half load | counters | 1.282 (0.865–1.901) | INCONCLUSIVE | 0.910 (0.677–1.223) | INCONCLUSIVE | 0 of 0 |
| half load | sampled | 15.008 (11.863–18.986) | MISSED | 2.083 (1.263–3.436) | MISSED | 0 of 1,875,000 |
| half load | stalled | 15.543 (11.786–20.498) | MISSED | 1.607 (1.095–2.357) | MISSED | 1,752,120 of 1,875,000 |
| closed loop | wake | 1.027 (1.004–1.051) | INCONCLUSIVE | 1.042 (1.029–1.054) | INCONCLUSIVE | 0 of 0 |
| closed loop | counters | 1.003 (0.998–1.008) | MET | 1.004 (0.999–1.008) | MET | 0 of 0 |
| closed loop | sampled | 1.034 (1.030–1.038) | MISSED | 1.048 (1.043–1.054) | INCONCLUSIVE | 0 of 1,875,000 |
| closed loop | stalled | 1.024 (1.018–1.031) | INCONCLUSIVE | 1.046 (1.036–1.055) | INCONCLUSIVE | 1,752,120 of 1,875,000 |

The control is wake: a second thread that wakes as often as an observer and touches nothing of the engine. Observers against it:

| Condition | Comparison | p99 ratio | | p99.9 ratio | |
|---|---|---|---|---|---|
| half load | sampled vs wake | 1.105 (0.959–1.273) | INCONCLUSIVE | 1.450 (1.017–2.068) | INCONCLUSIVE |
| half load | stalled vs wake | 1.144 (0.843–1.553) | INCONCLUSIVE | 1.118 (0.802–1.559) | INCONCLUSIVE |
| closed loop | sampled vs wake | 1.007 (0.984–1.030) | INCONCLUSIVE | 1.007 (0.995–1.019) | MET |
| closed loop | stalled vs wake | 0.997 (0.973–1.022) | INCONCLUSIVE | 1.004 (0.989–1.019) | MET |

## Partitions in parallel

| Workers | M messages/s | Speedup | Efficiency | Slowest / fastest worker | Target |
|---:|---:|---|---:|---:|---|
| 1 | 16.81 | 1.000 (1.000–1.000) | 1.00 | 1.000 |  |
| 2 | 30.38 | 1.837 (1.804–1.870) | 0.92 | 1.060 | MET |
| 4 | 46.48 | 2.774 (2.715–2.834) | 0.69 | 1.065 | MET |

## Loopback UDP

Lossless up to 500,000 datagrams/s in the ramp. At 250,000/s, 0 of 5,000,000 lost. Target MET.

| ns | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| scheduled send to view | 2,143 | 2,484 | 4,839 | 416,507 | 4,063,491 | 5,060,656 |
| of which sender lateness | 31 | 53 | 447 | 413,121 | 4,063,491 | 5,056,185 |

## Journal, memory, idle

- Journal drains 104.4 to 128.3 MB/s of input, worst case 2.02 times the configured 51.8 MB/s. 91.8 bytes per message, longest commit 17.68 ms. MET.
- Memory, engine book: 125.8 bytes per live order at 50,000 of 65,536, 96.0 per order of capacity. MET.
- Memory, hand book: 83.9 bytes per live order at 50,000 of 65,536, 64.0 per order of capacity. MET.
- Idle, no traffic: 0.051% of one core. MET.

## AVX2 bitmap scan

- balanced: 22.82 ns scalar, 23.43 ns AVX2, ratio 1.021 (1.009–1.032)
- distant: 24.52 ns scalar, 25.23 ns AVX2, ratio 1.027 (1.013–1.041)
