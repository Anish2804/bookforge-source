# engine-matrix-20261229T064838Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed messages. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, engine on CPU 0, governor powersave, mains power. Ratios carry paired 95% intervals over 10 blocks. Hardware counters: BLOCKED (perf_event_paranoid=4).

## Datagram to published view

Capacity 7.44 M messages/s with one message per datagram and per-datagram timing. The table is at 50% of that, in ns from scheduled arrival, medians over blocks. Target MISSED.

| Subject | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| off | 138 | 194 | 2,001 | 15,024 | 22,997 | 27,387 |
| hand | 159 | 204 | 3,829 | 25,784 | 77,936 | 88,133 |
| ring | 328 | 3,136 | 18,344 | 62,116 | 160,423 | 170,496 |
| batch-16 | 1,453 | 1,964 | 3,531 | 10,105 | 16,486 | 22,814 |
| ring: wait only | 177 | 2,938 | 18,137 | 61,904 | 160,211 | 170,355 |

| Closed loop | M messages/s | Allocations |
|---|---:|---:|
| engine-1 | 7.44 | 0 |
| engine-16 | 12.34 | 0 |
| hand-1 | 6.13 | 0 |
| hand-16 | 10.47 | 0 |

Engine book against hand-written book, time per message: 0.824 (0.817–0.832) at 1 per datagram, 0.849 (0.840–0.859) at 16 per datagram.

## Load

| Load | Stable | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 202 | 291 | 711 | 7,337 | 60,529 | 164,916 |
| 25% | yes | 159 | 230 | 2,154 | 70,899 | 304,761 | 410,820 |
| 50% | yes | 138 | 182 | 875 | 47,513 | 192,169 | 210,457 |
| 75% | yes | 134 | 239 | 16,758 | 40,740 | 109,206 | 123,696 |
| 90% | yes | 137 | 10,012 | 58,624 | 154,074 | 214,603 | 219,764 |
| 100% | yes | 146 | 62,010 | 175,661 | 195,555 | 198,095 | 199,215 |
| 120% | no | 7,368,465 | 13,490,792 | 15,116,189 | 15,549,628 | 15,549,628 | 15,551,960 |
| 150% | no | 18,150,263 | 34,241,690 | 35,650,367 | 36,083,806 | 36,098,793 | 36,098,793 |

## Observers

| Condition | Observer | p99 ratio | | p99.9 ratio | | Samples dropped |
|---|---|---|---|---|---|---:|
| half load | wake | 7.163 (5.630–9.114) | MISSED | 1.208 (0.851–1.713) | INCONCLUSIVE | 0 of 0 |
| half load | counters | 1.348 (0.890–2.041) | INCONCLUSIVE | 0.981 (0.730–1.319) | INCONCLUSIVE | 0 of 0 |
| half load | sampled | 7.572 (5.873–9.762) | MISSED | 1.361 (0.957–1.936) | INCONCLUSIVE | 0 of 1,875,000 |
| half load | stalled | 7.048 (5.570–8.919) | MISSED | 1.182 (0.845–1.654) | INCONCLUSIVE | 1,752,120 of 1,875,000 |
| closed loop | wake | 1.012 (0.997–1.026) | INCONCLUSIVE | 1.043 (1.024–1.061) | INCONCLUSIVE | 0 of 0 |
| closed loop | counters | 1.011 (0.991–1.031) | INCONCLUSIVE | 1.006 (0.985–1.028) | MET | 0 of 0 |
| closed loop | sampled | 1.017 (1.008–1.027) | INCONCLUSIVE | 1.049 (1.033–1.065) | INCONCLUSIVE | 0 of 1,875,000 |
| closed loop | stalled | 1.010 (1.003–1.018) | MET | 1.044 (1.030–1.059) | INCONCLUSIVE | 1,752,120 of 1,875,000 |

The control is wake: a second thread that wakes as often as an observer and touches nothing of the engine. Observers against it:

| Condition | Comparison | p99 ratio | | p99.9 ratio | |
|---|---|---|---|---|---|
| half load | sampled vs wake | 1.057 (0.930–1.202) | INCONCLUSIVE | 1.127 (0.737–1.724) | INCONCLUSIVE |
| half load | stalled vs wake | 0.984 (0.900–1.076) | INCONCLUSIVE | 0.979 (0.680–1.408) | INCONCLUSIVE |
| closed loop | sampled vs wake | 1.006 (0.991–1.020) | INCONCLUSIVE | 1.006 (0.989–1.024) | MET |
| closed loop | stalled vs wake | 0.999 (0.987–1.011) | MET | 1.002 (0.988–1.016) | MET |

## Partitions in parallel

| Workers | M messages/s | Speedup | Efficiency | Slowest / fastest worker | Target |
|---:|---:|---|---:|---:|---|
| 1 | 12.75 | 1.000 (1.000–1.000) | 1.00 | 1.000 |  |
| 2 | 23.09 | 1.814 (1.797–1.830) | 0.91 | 1.040 | MET |
| 4 | 36.32 | 2.846 (2.820–2.872) | 0.71 | 1.047 | MET |

## Loopback UDP

Lossless up to 500,000 datagrams/s in the ramp. At 250,000/s, 0 of 5,000,000 lost. Target MET.

| ns | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| scheduled send to view | 2,240 | 2,650 | 4,806 | 27,619 | 3,115,343 | 4,799,771 |
| of which sender lateness | 31 | 52 | 446 | 7,419 | 77,037 | 214,490 |

## Journal, memory, idle

- Journal drains 92.0 to 96.3 MB/s of input, worst case 1.78 times the configured 51.8 MB/s. 91.8 bytes per message, longest commit 17.96 ms. MET.
- Memory, engine book: 146.8 bytes per live order at 50,000 of 65,536, 112.0 per order of capacity. MISSED.
- Memory, hand book: 83.9 bytes per live order at 50,000 of 65,536, 64.0 per order of capacity. MET.
- Idle, no traffic: 0.05% of one core. MET.

## AVX2 bitmap scan

- balanced: 22.99 ns scalar, 23.56 ns AVX2, ratio 1.027 (1.020–1.035)
- distant: 24.49 ns scalar, 25.33 ns AVX2, ratio 1.036 (1.027–1.045)
