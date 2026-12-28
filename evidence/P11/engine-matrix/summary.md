# engine-matrix-20261228T175954Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed messages. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, engine on CPU 0, governor powersave, mains power. Ratios carry paired 95% intervals over 10 blocks. Hardware counters: BLOCKED (perf_event_paranoid=4).

## Datagram to published view

Capacity 7.54 M messages/s with one message per datagram and per-datagram timing. The table is at 50% of that, in ns from scheduled arrival, medians over blocks. Target MISSED.

| Subject | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| off | 137 | 185 | 1,059 | 18,969 | 73,650 | 82,609 |
| hand | 159 | 203 | 2,863 | 31,640 | 116,825 | 127,554 |
| ring | 324 | 5,659 | 24,250 | 118,518 | 162,539 | 169,524 |
| batch-16 | 1,461 | 1,971 | 3,131 | 10,547 | 17,299 | 29,011 |
| ring: wait only | 165 | 5,456 | 24,072 | 118,306 | 162,328 | 169,354 |

| Closed loop | M messages/s | Allocations |
|---|---:|---:|
| engine-1 | 7.54 | 0 |
| engine-16 | 12.33 | 0 |
| hand-1 | 6.18 | 0 |
| hand-16 | 10.61 | 0 |

Engine book against hand-written book, time per message: 0.817 (0.802–0.832) at 1 per datagram, 0.859 (0.849–0.869) at 16 per datagram.

## Load

| Load | Stable | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 201 | 284 | 736 | 6,326 | 39,682 | 125,414 |
| 25% | yes | 158 | 238 | 1,889 | 8,459 | 69,206 | 127,610 |
| 50% | yes | 137 | 200 | 1,691 | 17,533 | 80,423 | 121,472 |
| 75% | yes | 132 | 243 | 21,403 | 48,042 | 114,285 | 129,306 |
| 90% | yes | 135 | 7,342 | 69,206 | 196,402 | 213,756 | 215,038 |
| 100% | no | 146 | 268,359 | 1,754,074 | 1,794,708 | 1,795,999 | 1,795,999 |
| 120% | no | 6,515,131 | 11,973,755 | 13,626,242 | 13,978,411 | 14,011,472 | 14,011,472 |
| 150% | no | 17,987,724 | 33,158,093 | 34,566,770 | 35,108,569 | 35,141,120 | 35,141,120 |

## Observers

| Condition | Observer | p99 ratio | | p99.9 ratio | | Samples dropped |
|---|---|---|---|---|---|---:|
| half load | wake | 5.241 (3.448–7.967) | MISSED | 0.801 (0.534–1.202) | INCONCLUSIVE | 0 of 0 |
| half load | counters | 1.183 (0.694–2.018) | INCONCLUSIVE | 0.986 (0.649–1.495) | INCONCLUSIVE | 0 of 0 |
| half load | sampled | 6.598 (3.860–11.281) | MISSED | 1.313 (0.818–2.106) | INCONCLUSIVE | 0 of 1,875,000 |
| half load | stalled | 6.087 (3.598–10.297) | MISSED | 1.125 (0.705–1.794) | INCONCLUSIVE | 1,752,120 of 1,875,000 |
| closed loop | wake | 1.010 (1.001–1.020) | MET | 1.054 (1.036–1.072) | INCONCLUSIVE | 0 of 0 |
| closed loop | counters | 0.995 (0.986–1.004) | MET | 0.991 (0.976–1.006) | MET | 0 of 0 |
| closed loop | sampled | 1.025 (1.011–1.040) | INCONCLUSIVE | 1.061 (1.044–1.078) | INCONCLUSIVE | 0 of 1,875,000 |
| closed loop | stalled | 1.018 (1.002–1.035) | INCONCLUSIVE | 1.058 (1.037–1.079) | INCONCLUSIVE | 1,752,120 of 1,875,000 |

The control is wake: a second thread that wakes as often as an observer and touches nothing of the engine. Observers against it:

| Condition | Comparison | p99 ratio | | p99.9 ratio | |
|---|---|---|---|---|---|
| half load | sampled vs wake | 1.259 (0.888–1.786) | INCONCLUSIVE | 1.639 (1.051–2.556) | MISSED |
| half load | stalled vs wake | 1.161 (0.936–1.442) | INCONCLUSIVE | 1.404 (0.918–2.147) | INCONCLUSIVE |
| closed loop | sampled vs wake | 1.015 (1.000–1.029) | INCONCLUSIVE | 1.006 (0.990–1.023) | MET |
| closed loop | stalled vs wake | 1.008 (0.995–1.022) | INCONCLUSIVE | 1.004 (0.986–1.022) | MET |

## Partitions in parallel

| Workers | M messages/s | Speedup | Efficiency | Slowest / fastest worker | Target |
|---:|---:|---|---:|---:|---|
| 1 | 12.67 | 1.000 (1.000–1.000) | 1.00 | 1.000 |  |
| 2 | 22.95 | 1.817 (1.797–1.836) | 0.91 | 1.049 | MET |
| 4 | 35.88 | 2.841 (2.805–2.877) | 0.71 | 1.056 | MET |

## Loopback UDP

Lossless up to 500,000 datagrams/s in the ramp. At 250,000/s, 0 of 5,000,000 lost. Target MET.

| ns | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| scheduled send to view | 2,178 | 2,537 | 4,719 | 122,328 | 396,190 | 636,413 |
| of which sender lateness | 31 | 52 | 375 | 37,777 | 391,957 | 632,255 |

## Journal, memory, idle

- Journal drains 84.3 to 113.9 MB/s of input, worst case 1.63 times the configured 51.8 MB/s. 91.8 bytes per message, longest commit 41.84 ms. MET.
- Memory, engine book: 146.8 bytes per live order at 50,000 of 65,536, 112.0 per order of capacity. MISSED.
- Memory, hand book: 83.9 bytes per live order at 50,000 of 65,536, 64.0 per order of capacity. MET.
- Idle, no traffic: 0.047% of one core. MET.

## AVX2 bitmap scan

- balanced: 23.05 ns scalar, 23.56 ns AVX2, ratio 1.020 (1.013–1.027)
- distant: 24.71 ns scalar, 25.13 ns AVX2, ratio 1.013 (1.004–1.023)
