# engine-matrix-20261229T162003Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed messages. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, engine on CPU 3, governor powersave, mains power. Ratios carry paired 95% intervals over 10 blocks. Hardware counters: BLOCKED (perf_event_paranoid=4).

## Datagram to published view

Capacity 8.91 M messages/s with one message per datagram and per-datagram timing. The table is at 50% of that, in ns from scheduled arrival, medians over blocks. Target MISSED.

| Subject | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| off | 115 | 155 | 931 | 102,010 | 204,444 | 214,222 |
| hand | 124 | 165 | 1,428 | 95,037 | 165,079 | 172,909 |
| ring | 292 | 4,004 | 25,810 | 174,179 | 214,179 | 218,664 |
| batch-16 | 1,129 | 1,633 | 3,018 | 9,788 | 109,947 | 124,139 |
| ring: wait only | 157 | 3,859 | 25,665 | 174,179 | 213,756 | 218,495 |

| Closed loop | M messages/s | Allocations |
|---|---:|---:|
| engine-1 | 8.91 | 0 |
| engine-16 | 16.33 | 0 |
| hand-1 | 8.09 | 0 |
| hand-16 | 13.47 | 0 |

Engine book against hand-written book, time per message: 0.922 (0.898–0.947) at 1 per datagram, 0.828 (0.822–0.834) at 16 per datagram.

## Load

| Load | Stable | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 171 | 231 | 621 | 4,850 | 28,888 | 129,907 |
| 25% | yes | 133 | 181 | 1,524 | 6,415 | 28,677 | 124,605 |
| 50% | yes | 115 | 152 | 327 | 16,520 | 86,560 | 120,605 |
| 75% | yes | 110 | 176 | 6,653 | 39,470 | 107,936 | 121,064 |
| 90% | yes | 113 | 481 | 26,920 | 79,576 | 111,746 | 117,955 |
| 100% | yes | 122 | 173,968 | 722,963 | 763,597 | 766,984 | 767,234 |
| 120% | no | 5,268,994 | 10,267,089 | 11,784,125 | 12,136,295 | 12,155,920 | 12,155,920 |
| 150% | no | 14,086,771 | 26,439,786 | 27,577,563 | 28,065,182 | 28,108,059 | 28,108,059 |

## Observers

| Condition | Observer | p99 ratio | | p99.9 ratio | | Samples dropped |
|---|---|---|---|---|---|---:|
| half load | wake | 5.969 (3.930–9.066) | MISSED | 0.818 (0.502–1.333) | INCONCLUSIVE | 0 of 0 |
| half load | counters | 0.603 (0.365–0.994) | MET | 0.789 (0.456–1.366) | INCONCLUSIVE | 0 of 0 |
| half load | sampled | 6.784 (4.468–10.300) | MISSED | 1.005 (0.573–1.761) | INCONCLUSIVE | 0 of 1,875,000 |
| half load | stalled | 6.366 (4.141–9.786) | MISSED | 0.937 (0.565–1.552) | INCONCLUSIVE | 1,752,120 of 1,875,000 |
| closed loop | wake | 1.010 (1.006–1.015) | MET | 1.038 (1.031–1.044) | MET | 0 of 0 |
| closed loop | counters | 1.005 (0.998–1.012) | MET | 1.004 (0.997–1.010) | MET | 0 of 0 |
| closed loop | sampled | 1.025 (1.020–1.030) | INCONCLUSIVE | 1.045 (1.038–1.053) | INCONCLUSIVE | 0 of 1,875,000 |
| closed loop | stalled | 1.026 (1.013–1.039) | INCONCLUSIVE | 1.055 (1.035–1.075) | INCONCLUSIVE | 1,752,120 of 1,875,000 |

The control is wake: a second thread that wakes as often as an observer and touches nothing of the engine. Observers against it:

| Condition | Comparison | p99 ratio | | p99.9 ratio | |
|---|---|---|---|---|---|
| half load | sampled vs wake | 1.137 (1.011–1.277) | INCONCLUSIVE | 1.228 (0.749–2.013) | INCONCLUSIVE |
| half load | stalled vs wake | 1.067 (0.937–1.214) | INCONCLUSIVE | 1.145 (0.769–1.705) | INCONCLUSIVE |
| closed loop | sampled vs wake | 1.014 (1.009–1.019) | MET | 1.008 (1.000–1.015) | MET |
| closed loop | stalled vs wake | 1.016 (1.005–1.026) | INCONCLUSIVE | 1.016 (0.998–1.036) | MET |

## Partitions in parallel

| Workers | M messages/s | Speedup | Efficiency | Slowest / fastest worker | Target |
|---:|---:|---|---:|---:|---|
| 1 | 16.91 | 1.000 (1.000–1.000) | 1.00 | 1.000 |  |
| 2 | 31.00 | 1.844 (1.805–1.884) | 0.92 | 1.040 | MET |
| 4 | 46.69 | 2.791 (2.759–2.824) | 0.70 | 1.069 | MET |

## Loopback UDP

Lossless up to 500,000 datagrams/s in the ramp. At 250,000/s, 0 of 5,000,000 lost. Target MET.

| ns | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| scheduled send to view | 2,193 | 2,418 | 4,082 | 44,232 | 195,978 | 269,520 |
| of which sender lateness | 31 | 52 | 106 | 5,413 | 104,127 | 215,903 |

## Journal, memory, idle

- Journal drains 104.5 to 159.4 MB/s of input, worst case 2.02 times the configured 51.8 MB/s. 91.8 bytes per message, longest commit 41.77 ms. MET.
- Memory, engine book: 125.8 bytes per live order at 50,000 of 65,536, 96.0 per order of capacity. MET.
- Memory, hand book: 83.9 bytes per live order at 50,000 of 65,536, 64.0 per order of capacity. MET.
- Idle, no traffic: 0.05% of one core. MET.

## AVX2 bitmap scan

- balanced: 23.02 ns scalar, 23.6 ns AVX2, ratio 1.026 (1.022–1.030)
- distant: 24.68 ns scalar, 25.31 ns AVX2, ratio 1.047 (1.010–1.085)
