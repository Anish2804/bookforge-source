# engine-matrix-20261228T212100Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed messages. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, engine on CPU 0, governor powersave, mains power. Ratios carry paired 95% intervals over 10 blocks. Hardware counters: BLOCKED (perf_event_paranoid=4).

## Datagram to published view

Capacity 7.53 M messages/s with one message per datagram and per-datagram timing. The table is at 50% of that, in ns from scheduled arrival, medians over blocks. Target MISSED.

| Subject | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| off | 137 | 212 | 7,349 | 134,603 | 207,407 | 216,022 |
| hand | 160 | 207 | 9,226 | 162,539 | 211,851 | 216,510 |
| ring | 328 | 6,721 | 24,839 | 145,396 | 206,137 | 213,255 |
| batch-16 | 1,463 | 1,976 | 3,598 | 41,005 | 194,920 | 210,290 |
| ring: wait only | 169 | 6,535 | 24,652 | 144,973 | 205,714 | 213,064 |

| Closed loop | M messages/s | Allocations |
|---|---:|---:|
| engine-1 | 7.53 | 0 |
| engine-16 | 12.32 | 0 |
| hand-1 | 6.18 | 0 |
| hand-16 | 10.58 | 0 |

Engine book against hand-written book, time per message: 0.826 (0.807–0.846) at 1 per datagram, 0.857 (0.847–0.867) at 16 per datagram.

## Load

| Load | Stable | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 199 | 286 | 714 | 11,219 | 190,052 | 264,181 |
| 25% | yes | 158 | 239 | 2,284 | 106,878 | 214,603 | 298,217 |
| 50% | yes | 137 | 185 | 1,150 | 18,544 | 33,121 | 41,784 |
| 75% | yes | 132 | 237 | 18,960 | 73,015 | 147,301 | 160,791 |
| 90% | yes | 136 | 22,829 | 653,545 | 721,269 | 734,814 | 735,197 |
| 100% | yes | 146 | 143,068 | 329,312 | 362,328 | 364,867 | 364,915 |
| 120% | no | 7,910,264 | 14,574,390 | 15,712,168 | 16,142,462 | 16,142,462 | 16,142,462 |
| 150% | no | 18,962,961 | 35,433,648 | 36,950,685 | 37,600,844 | 37,667,151 | 37,667,151 |

## Observers

| Condition | Observer | p99 ratio | | p99.9 ratio | | Samples dropped |
|---|---|---|---|---|---|---:|
| half load | wake | 3.964 (2.134–7.362) | MISSED | 0.713 (0.492–1.035) | MET | 0 of 0 |
| half load | counters | 0.710 (0.351–1.433) | INCONCLUSIVE | 0.724 (0.513–1.022) | MET | 0 of 0 |
| half load | sampled | 3.884 (2.121–7.110) | MISSED | 0.662 (0.420–1.042) | MET | 0 of 1,875,000 |
| half load | stalled | 3.842 (2.107–7.006) | MISSED | 0.720 (0.495–1.046) | MET | 1,752,120 of 1,875,000 |
| closed loop | wake | 1.009 (1.000–1.018) | MET | 1.052 (1.037–1.067) | INCONCLUSIVE | 0 of 0 |
| closed loop | counters | 1.010 (0.991–1.029) | INCONCLUSIVE | 1.011 (0.987–1.035) | MET | 0 of 0 |
| closed loop | sampled | 1.024 (1.011–1.038) | INCONCLUSIVE | 1.062 (1.043–1.080) | INCONCLUSIVE | 0 of 1,875,000 |
| closed loop | stalled | 1.024 (1.009–1.039) | INCONCLUSIVE | 1.062 (1.047–1.077) | INCONCLUSIVE | 1,752,120 of 1,875,000 |

The control is wake: a second thread that wakes as often as an observer and touches nothing of the engine. Observers against it:

| Condition | Comparison | p99 ratio | | p99.9 ratio | |
|---|---|---|---|---|---|
| half load | sampled vs wake | 0.980 (0.867–1.107) | INCONCLUSIVE | 0.928 (0.694–1.240) | INCONCLUSIVE |
| half load | stalled vs wake | 0.969 (0.839–1.120) | INCONCLUSIVE | 1.009 (0.763–1.335) | INCONCLUSIVE |
| closed loop | sampled vs wake | 1.015 (1.000–1.030) | INCONCLUSIVE | 1.009 (0.989–1.029) | MET |
| closed loop | stalled vs wake | 1.015 (0.999–1.032) | INCONCLUSIVE | 1.010 (0.991–1.029) | MET |

## Partitions in parallel

| Workers | M messages/s | Speedup | Efficiency | Slowest / fastest worker | Target |
|---:|---:|---|---:|---:|---|
| 1 | 12.66 | 1.000 (1.000–1.000) | 1.00 | 1.000 |  |
| 2 | 22.98 | 1.822 (1.807–1.838) | 0.91 | 1.045 | MET |
| 4 | 35.81 | 2.823 (2.795–2.851) | 0.71 | 1.058 | MET |

## Loopback UDP

Lossless up to 500,000 datagrams/s in the ramp. At 250,000/s, 0 of 5,000,000 lost. Target MET.

| ns | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| scheduled send to view | 2,185 | 2,559 | 4,611 | 88,254 | 1,395,132 | 2,143,953 |
| of which sender lateness | 31 | 52 | 374 | 72,169 | 1,391,746 | 2,140,771 |

## Journal, memory, idle

- Journal drains 90.2 to 97.0 MB/s of input, worst case 1.74 times the configured 51.8 MB/s. 91.8 bytes per message, longest commit 30.54 ms. MET.
- Memory, engine book: 146.8 bytes per live order at 50,000 of 65,536, 112.0 per order of capacity. MISSED.
- Memory, hand book: 83.9 bytes per live order at 50,000 of 65,536, 64.0 per order of capacity. MET.
- Idle, no traffic: 0.048% of one core. MET.

## AVX2 bitmap scan

- balanced: 22.87 ns scalar, 23.73 ns AVX2, ratio 1.040 (1.031–1.048)
- distant: 24.67 ns scalar, 25.34 ns AVX2, ratio 1.026 (1.017–1.034)
