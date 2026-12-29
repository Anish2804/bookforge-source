# engine-matrix-20261229T003145Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed messages. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, engine on CPU 3, governor powersave, mains power. Ratios carry paired 95% intervals over 10 blocks. Hardware counters: BLOCKED (perf_event_paranoid=4).

## Datagram to published view

Capacity 7.43 M messages/s with one message per datagram and per-datagram timing. The table is at 50% of that, in ns from scheduled arrival, medians over blocks. Target MISSED.

| Subject | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| off | 138 | 192 | 1,909 | 17,419 | 35,820 | 41,413 |
| hand | 159 | 205 | 6,993 | 25,518 | 39,788 | 45,734 |
| ring | 331 | 4,819 | 21,133 | 68,148 | 90,582 | 99,494 |
| batch-16 | 1,464 | 2,009 | 3,611 | 11,124 | 22,423 | 32,172 |
| ring: wait only | 178 | 4,630 | 20,934 | 67,936 | 90,476 | 99,301 |

| Closed loop | M messages/s | Allocations |
|---|---:|---:|
| engine-1 | 7.43 | 0 |
| engine-16 | 12.33 | 0 |
| hand-1 | 6.12 | 0 |
| hand-16 | 10.57 | 0 |

Engine book against hand-written book, time per message: 0.823 (0.819–0.826) at 1 per datagram, 0.857 (0.849–0.865) at 16 per datagram.

## Load

| Load | Stable | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 203 | 303 | 832 | 8,356 | 40,105 | 197,287 |
| 25% | yes | 159 | 235 | 2,094 | 8,708 | 114,285 | 209,037 |
| 50% | yes | 140 | 212 | 13,560 | 1,161,481 | 1,412,063 | 1,440,868 |
| 75% | yes | 135 | 502 | 24,656 | 59,259 | 111,746 | 122,004 |
| 90% | yes | 137 | 25,091 | 305,608 | 375,873 | 376,719 | 377,111 |
| 100% | yes | 149 | 101,375 | 201,904 | 237,037 | 237,883 | 238,316 |
| 120% | no | 7,720,634 | 14,520,210 | 15,983,067 | 16,416,507 | 16,430,938 | 16,430,938 |
| 150% | no | 18,583,702 | 35,000,209 | 36,842,325 | 37,817,563 | 37,899,601 | 37,899,601 |

## Observers

| Condition | Observer | p99 ratio | | p99.9 ratio | | Samples dropped |
|---|---|---|---|---|---|---:|
| half load | wake | 3.845 (2.357–6.274) | MISSED | 0.981 (0.655–1.470) | INCONCLUSIVE | 0 of 0 |
| half load | counters | 1.322 (0.673–2.598) | INCONCLUSIVE | 1.460 (0.894–2.383) | INCONCLUSIVE | 0 of 0 |
| half load | sampled | 3.545 (2.427–5.176) | MISSED | 0.976 (0.668–1.426) | INCONCLUSIVE | 0 of 1,875,000 |
| half load | stalled | 3.376 (2.389–4.771) | MISSED | 1.086 (0.795–1.484) | INCONCLUSIVE | 1,752,120 of 1,875,000 |
| closed loop | wake | 1.020 (0.996–1.044) | INCONCLUSIVE | 1.057 (1.032–1.082) | INCONCLUSIVE | 0 of 0 |
| closed loop | counters | 0.996 (0.983–1.009) | MET | 0.992 (0.977–1.008) | MET | 0 of 0 |
| closed loop | sampled | 1.013 (1.001–1.025) | INCONCLUSIVE | 1.048 (1.032–1.063) | INCONCLUSIVE | 0 of 1,875,000 |
| closed loop | stalled | 1.023 (1.001–1.046) | INCONCLUSIVE | 1.051 (1.031–1.072) | INCONCLUSIVE | 1,752,120 of 1,875,000 |

The control is wake: a second thread that wakes as often as an observer and touches nothing of the engine. Observers against it:

| Condition | Comparison | p99 ratio | | p99.9 ratio | |
|---|---|---|---|---|---|
| half load | sampled vs wake | 0.922 (0.675–1.259) | INCONCLUSIVE | 0.995 (0.722–1.372) | INCONCLUSIVE |
| half load | stalled vs wake | 0.878 (0.630–1.224) | INCONCLUSIVE | 1.108 (0.691–1.775) | INCONCLUSIVE |
| closed loop | sampled vs wake | 0.994 (0.976–1.012) | MET | 0.991 (0.974–1.010) | MET |
| closed loop | stalled vs wake | 1.003 (0.978–1.029) | INCONCLUSIVE | 0.995 (0.972–1.018) | MET |

## Partitions in parallel

| Workers | M messages/s | Speedup | Efficiency | Slowest / fastest worker | Target |
|---:|---:|---|---:|---:|---|
| 1 | 12.71 | 1.000 (1.000–1.000) | 1.00 | 1.000 |  |
| 2 | 22.91 | 1.814 (1.785–1.843) | 0.91 | 1.033 | MET |
| 4 | 35.90 | 2.821 (2.750–2.893) | 0.70 | 1.061 | MET |

## Loopback UDP

Lossless up to 500,000 datagrams/s in the ramp. At 250,000/s, 0 of 5,000,000 lost. Target MET.

| ns | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| scheduled send to view | 2,211 | 2,685 | 5,065 | 23,543 | 3,081,481 | 4,806,699 |
| of which sender lateness | 31 | 53 | 370 | 7,822 | 144,338 | 540,531 |

## Journal, memory, idle

- Journal drains 89.5 to 95.7 MB/s of input, worst case 1.73 times the configured 51.8 MB/s. 91.8 bytes per message, longest commit 26.53 ms. MET.
- Memory, engine book: 146.8 bytes per live order at 50,000 of 65,536, 112.0 per order of capacity. MISSED.
- Memory, hand book: 83.9 bytes per live order at 50,000 of 65,536, 64.0 per order of capacity. MET.
- Idle, no traffic: 0.053% of one core. MET.

## AVX2 bitmap scan

- balanced: 22.93 ns scalar, 23.62 ns AVX2, ratio 1.027 (1.019–1.035)
- distant: 24.64 ns scalar, 25.37 ns AVX2, ratio 1.030 (1.023–1.037)
