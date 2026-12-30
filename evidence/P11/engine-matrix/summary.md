# engine-matrix-20261230T041609Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed messages. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, engine on CPU 1, governor powersave, mains power. Ratios carry paired 95% intervals over 10 blocks. Hardware counters: BLOCKED (perf_event_paranoid=4).

## Datagram to published view

Capacity 9.00 M messages/s with one message per datagram and per-datagram timing. The table is at 50% of that, in ns from scheduled arrival, medians over blocks. Target MISSED.

| Subject | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| off | 115 | 152 | 626 | 12,650 | 19,828 | 22,635 |
| hand | 124 | 165 | 1,223 | 15,704 | 24,430 | 28,585 |
| ring | 282 | 3,488 | 14,047 | 29,947 | 42,910 | 43,879 |
| batch-16 | 1,131 | 1,693 | 2,721 | 7,295 | 13,781 | 19,404 |
| ring: wait only | 157 | 3,323 | 13,889 | 29,802 | 42,804 | 43,700 |

| Closed loop | M messages/s | Allocations |
|---|---:|---:|
| engine-1 | 9.00 | 0 |
| engine-16 | 16.23 | 0 |
| hand-1 | 8.09 | 0 |
| hand-16 | 13.58 | 0 |

Engine book against hand-written book, time per message: 0.899 (0.896–0.902) at 1 per datagram, 0.839 (0.833–0.844) at 16 per datagram.

## Load

| Load | Stable | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 168 | 225 | 816 | 2,356,825 | 5,079,364 | 5,365,293 |
| 25% | yes | 133 | 180 | 1,864 | 6,499 | 126,560 | 221,636 |
| 50% | yes | 115 | 150 | 327 | 11,634 | 22,502 | 33,249 |
| 75% | yes | 110 | 162 | 1,497 | 21,585 | 26,632 | 27,963 |
| 90% | yes | 113 | 475 | 26,332 | 82,328 | 116,825 | 122,009 |
| 100% | no | 130 | 8,099,893 | 8,858,412 | 9,015,115 | 9,015,115 | 9,015,115 |
| 120% | no | 4,971,005 | 9,589,840 | 10,944,337 | 11,242,327 | 11,256,859 | 11,256,859 |
| 150% | no | 13,734,602 | 25,572,907 | 26,602,325 | 26,927,405 | 26,959,934 | 26,959,934 |

## Observers

| Condition | Observer | p99 ratio | | p99.9 ratio | | Samples dropped |
|---|---|---|---|---|---|---:|
| half load | wake | 11.048 (8.911–13.698) | MISSED | 1.184 (0.798–1.757) | INCONCLUSIVE | 0 of 0 |
| half load | counters | 1.338 (0.722–2.479) | INCONCLUSIVE | 1.249 (0.661–2.360) | INCONCLUSIVE | 0 of 0 |
| half load | sampled | 12.933 (8.866–18.864) | MISSED | 1.315 (0.904–1.912) | INCONCLUSIVE | 0 of 1,875,000 |
| half load | stalled | 13.283 (8.941–19.733) | MISSED | 1.490 (0.929–2.388) | INCONCLUSIVE | 1,752,120 of 1,875,000 |
| closed loop | wake | 1.008 (1.002–1.014) | MET | 1.026 (1.022–1.030) | MET | 0 of 0 |
| closed loop | counters | 1.003 (0.996–1.009) | MET | 0.999 (0.994–1.003) | MET | 0 of 0 |
| closed loop | sampled | 1.024 (1.019–1.028) | INCONCLUSIVE | 1.035 (1.030–1.040) | MET | 0 of 1,875,000 |
| closed loop | stalled | 1.015 (1.009–1.021) | INCONCLUSIVE | 1.030 (1.025–1.035) | MET | 1,752,120 of 1,875,000 |

The control is wake: a second thread that wakes as often as an observer and touches nothing of the engine. Observers against it:

| Condition | Comparison | p99 ratio | | p99.9 ratio | |
|---|---|---|---|---|---|
| half load | sampled vs wake | 1.171 (0.854–1.605) | INCONCLUSIVE | 1.110 (0.712–1.731) | INCONCLUSIVE |
| half load | stalled vs wake | 1.202 (0.878–1.647) | INCONCLUSIVE | 1.258 (0.796–1.987) | INCONCLUSIVE |
| closed loop | sampled vs wake | 1.015 (1.011–1.020) | MET | 1.009 (1.004–1.014) | MET |
| closed loop | stalled vs wake | 1.007 (1.001–1.013) | MET | 1.004 (0.999–1.010) | MET |

## Partitions in parallel

| Workers | M messages/s | Speedup | Efficiency | Slowest / fastest worker | Target |
|---:|---:|---|---:|---:|---|
| 1 | 16.77 | 1.000 (1.000–1.000) | 1.00 | 1.000 |  |
| 2 | 30.67 | 1.843 (1.804–1.884) | 0.92 | 1.056 | MET |
| 4 | 46.47 | 2.796 (2.738–2.855) | 0.70 | 1.060 | MET |

## Loopback UDP

Lossless up to 500,000 datagrams/s in the ramp. At 250,000/s, 0 of 5,000,000 lost. Target MET.

| ns | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| scheduled send to view | 2,098 | 2,330 | 3,805 | 13,789 | 3,088,253 | 4,795,191 |
| of which sender lateness | 31 | 52 | 59 | 3,678 | 137,566 | 480,931 |

## Journal, memory, idle

- Journal drains 103.0 to 116.6 MB/s of input, worst case 1.99 times the configured 51.8 MB/s. 91.8 bytes per message, longest commit 16.16 ms. MET.
- Memory, engine book: 125.8 bytes per live order at 50,000 of 65,536, 96.0 per order of capacity. MET.
- Memory, hand book: 83.9 bytes per live order at 50,000 of 65,536, 64.0 per order of capacity. MET.
- Idle, no traffic: 0.051% of one core. MET.

## AVX2 bitmap scan

- balanced: 22.71 ns scalar, 23.57 ns AVX2, ratio 1.034 (1.024–1.044)
- distant: 24.56 ns scalar, 25.2 ns AVX2, ratio 1.026 (1.013–1.039)
