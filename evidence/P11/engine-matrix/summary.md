# engine-matrix-20261229T235928Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed messages. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, engine on CPU 0, governor powersave, mains power. Ratios carry paired 95% intervals over 10 blocks. Hardware counters: BLOCKED (perf_event_paranoid=4).

## Datagram to published view

Capacity 8.96 M messages/s with one message per datagram and per-datagram timing. The table is at 50% of that, in ns from scheduled arrival, medians over blocks. Target MISSED.

| Subject | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| off | 115 | 155 | 951 | 14,089 | 21,197 | 24,086 |
| hand | 124 | 168 | 3,106 | 24,405 | 31,587 | 36,682 |
| ring | 284 | 3,963 | 18,344 | 29,788 | 45,185 | 50,860 |
| batch-16 | 1,136 | 1,665 | 3,381 | 9,689 | 15,911 | 20,818 |
| ring: wait only | 160 | 3,819 | 18,194 | 29,629 | 45,026 | 50,694 |

| Closed loop | M messages/s | Allocations |
|---|---:|---:|
| engine-1 | 8.96 | 0 |
| engine-16 | 16.12 | 0 |
| hand-1 | 8.04 | 0 |
| hand-16 | 13.47 | 0 |

Engine book against hand-written book, time per message: 0.898 (0.893–0.903) at 1 per datagram, 0.831 (0.824–0.837) at 16 per datagram.

## Load

| Load | Stable | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 169 | 234 | 656 | 7,222 | 13,750 | 41,053 |
| 25% | yes | 133 | 184 | 2,117 | 43,915 | 189,629 | 224,789 |
| 50% | yes | 115 | 152 | 1,195 | 23,541 | 73,862 | 102,186 |
| 75% | yes | 110 | 198 | 17,695 | 94,391 | 129,100 | 135,253 |
| 90% | yes | 114 | 9,606 | 44,127 | 145,608 | 205,291 | 210,808 |
| 100% | yes | 119 | 23,294 | 79,788 | 96,296 | 106,666 | 108,133 |
| 120% | no | 4,998,094 | 9,860,739 | 11,106,877 | 11,377,776 | 11,396,732 | 11,396,732 |
| 150% | no | 13,382,432 | 25,139,468 | 26,277,246 | 26,656,505 | 26,689,657 | 26,689,657 |

## Observers

| Condition | Observer | p99 ratio | | p99.9 ratio | | Samples dropped |
|---|---|---|---|---|---|---:|
| half load | wake | 3.900 (2.930–5.191) | MISSED | 1.018 (0.869–1.192) | INCONCLUSIVE | 0 of 0 |
| half load | counters | 0.744 (0.494–1.119) | INCONCLUSIVE | 0.879 (0.737–1.048) | MET | 0 of 0 |
| half load | sampled | 4.187 (3.136–5.590) | MISSED | 1.166 (0.911–1.493) | INCONCLUSIVE | 0 of 1,875,000 |
| half load | stalled | 3.855 (2.914–5.100) | MISSED | 0.948 (0.789–1.138) | INCONCLUSIVE | 1,752,120 of 1,875,000 |
| closed loop | wake | 1.011 (1.000–1.022) | INCONCLUSIVE | 1.034 (1.023–1.045) | MET | 0 of 0 |
| closed loop | counters | 1.009 (0.998–1.020) | MET | 1.004 (0.996–1.012) | MET | 0 of 0 |
| closed loop | sampled | 1.025 (1.018–1.032) | INCONCLUSIVE | 1.040 (1.033–1.048) | MET | 0 of 1,875,000 |
| closed loop | stalled | 1.014 (1.006–1.022) | INCONCLUSIVE | 1.034 (1.026–1.043) | MET | 1,752,120 of 1,875,000 |

The control is wake: a second thread that wakes as often as an observer and touches nothing of the engine. Observers against it:

| Condition | Comparison | p99 ratio | | p99.9 ratio | |
|---|---|---|---|---|---|
| half load | sampled vs wake | 1.074 (0.999–1.154) | INCONCLUSIVE | 1.146 (0.929–1.412) | INCONCLUSIVE |
| half load | stalled vs wake | 0.989 (0.920–1.063) | INCONCLUSIVE | 0.931 (0.837–1.035) | MET |
| closed loop | sampled vs wake | 1.014 (1.005–1.022) | INCONCLUSIVE | 1.006 (0.997–1.016) | MET |
| closed loop | stalled vs wake | 1.002 (0.994–1.011) | MET | 1.000 (0.992–1.009) | MET |

## Partitions in parallel

| Workers | M messages/s | Speedup | Efficiency | Slowest / fastest worker | Target |
|---:|---:|---|---:|---:|---|
| 1 | 16.81 | 1.000 (1.000–1.000) | 1.00 | 1.000 |  |
| 2 | 30.64 | 1.831 (1.799–1.863) | 0.92 | 1.044 | MET |
| 4 | 46.53 | 2.783 (2.758–2.808) | 0.70 | 1.066 | MET |

## Loopback UDP

Lossless up to 500,000 datagrams/s in the ramp. At 250,000/s, 0 of 5,000,000 lost. Target MET.

| ns | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| scheduled send to view | 2,196 | 2,883 | 8,614 | 110,052 | 1,618,624 | 1,648,693 |
| of which sender lateness | 32 | 55 | 2,162 | 71,746 | 1,615,238 | 1,644,118 |

## Journal, memory, idle

- Journal drains 24.8 to 126.2 MB/s of input, worst case 0.48 times the configured 51.8 MB/s. 91.8 bytes per message, longest commit 64.63 ms. MISSED.
- Memory, engine book: 125.8 bytes per live order at 50,000 of 65,536, 96.0 per order of capacity. MET.
- Memory, hand book: 83.9 bytes per live order at 50,000 of 65,536, 64.0 per order of capacity. MET.
- Idle, no traffic: 0.05% of one core. MET.

## AVX2 bitmap scan

- balanced: 22.79 ns scalar, 23.51 ns AVX2, ratio 1.030 (1.024–1.036)
- distant: 24.62 ns scalar, 25.45 ns AVX2, ratio 1.046 (0.999–1.096)
