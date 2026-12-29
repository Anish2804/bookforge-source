# engine-matrix-20261229T113105Z

Synthetic workload `balanced`, seed 73, 1,000,000 timed messages. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, engine on CPU 1, governor powersave, mains power. Ratios carry paired 95% intervals over 10 blocks. Hardware counters: BLOCKED (perf_event_paranoid=4).

## Datagram to published view

Capacity 7.44 M messages/s with one message per datagram and per-datagram timing. The table is at 50% of that, in ns from scheduled arrival, medians over blocks. Target MISSED.

| Subject | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| off | 137 | 179 | 425 | 13,260 | 24,577 | 31,761 |
| hand | 158 | 201 | 1,525 | 19,985 | 31,746 | 35,600 |
| ring | 329 | 2,710 | 20,788 | 138,624 | 201,058 | 208,857 |
| batch-16 | 1,447 | 1,985 | 3,218 | 9,721 | 60,657 | 71,653 |
| ring: wait only | 177 | 2,534 | 20,604 | 138,412 | 201,058 | 208,690 |

| Closed loop | M messages/s | Allocations |
|---|---:|---:|
| engine-1 | 7.44 | 0 |
| engine-16 | 12.40 | 0 |
| hand-1 | 6.14 | 0 |
| hand-16 | 10.58 | 0 |

Engine book against hand-written book, time per message: 0.825 (0.819–0.831) at 1 per datagram, 0.854 (0.852–0.857) at 16 per datagram.

## Load

| Load | Stable | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 202 | 291 | 719 | 7,736 | 37,883 | 139,354 |
| 25% | yes | 159 | 229 | 1,977 | 7,668 | 18,485 | 122,572 |
| 50% | yes | 137 | 188 | 1,738 | 18,707 | 27,407 | 35,901 |
| 75% | yes | 132 | 289 | 24,656 | 296,296 | 402,963 | 416,407 |
| 90% | yes | 135 | 7,512 | 54,603 | 106,878 | 111,746 | 112,860 |
| 100% | yes | 146 | 71,111 | 189,629 | 247,195 | 249,735 | 249,918 |
| 120% | no | 7,205,925 | 13,301,163 | 15,116,189 | 15,495,448 | 15,525,461 | 15,525,461 |
| 150% | no | 17,987,723 | 34,241,690 | 35,650,367 | 36,517,245 | 36,593,143 | 36,593,143 |

## Observers

| Condition | Observer | p99 ratio | | p99.9 ratio | | Samples dropped |
|---|---|---|---|---|---|---:|
| half load | wake | 9.868 (6.394–15.230) | MISSED | 1.172 (0.697–1.972) | INCONCLUSIVE | 0 of 0 |
| half load | counters | 1.210 (0.532–2.751) | INCONCLUSIVE | 1.008 (0.472–2.153) | INCONCLUSIVE | 0 of 0 |
| half load | sampled | 9.555 (6.549–13.942) | MISSED | 0.899 (0.591–1.366) | INCONCLUSIVE | 0 of 1,875,000 |
| half load | stalled | 11.888 (6.158–22.953) | MISSED | 1.393 (0.629–3.084) | INCONCLUSIVE | 1,752,120 of 1,875,000 |
| closed loop | wake | 1.003 (0.983–1.022) | INCONCLUSIVE | 1.100 (0.975–1.240) | INCONCLUSIVE | 0 of 0 |
| closed loop | counters | 0.998 (0.980–1.017) | MET | 1.001 (0.985–1.017) | MET | 0 of 0 |
| closed loop | sampled | 1.011 (0.993–1.029) | INCONCLUSIVE | 1.043 (1.029–1.057) | INCONCLUSIVE | 0 of 1,875,000 |
| closed loop | stalled | 1.014 (0.991–1.037) | INCONCLUSIVE | 1.051 (1.032–1.070) | INCONCLUSIVE | 1,752,120 of 1,875,000 |

The control is wake: a second thread that wakes as often as an observer and touches nothing of the engine. Observers against it:

| Condition | Comparison | p99 ratio | | p99.9 ratio | |
|---|---|---|---|---|---|
| half load | sampled vs wake | 0.968 (0.835–1.122) | INCONCLUSIVE | 0.767 (0.520–1.130) | INCONCLUSIVE |
| half load | stalled vs wake | 1.205 (0.754–1.925) | INCONCLUSIVE | 1.188 (0.604–2.336) | INCONCLUSIVE |
| closed loop | sampled vs wake | 1.008 (1.001–1.016) | MET | 0.949 (0.843–1.068) | INCONCLUSIVE |
| closed loop | stalled vs wake | 1.011 (0.995–1.027) | INCONCLUSIVE | 0.956 (0.847–1.079) | INCONCLUSIVE |

## Partitions in parallel

| Workers | M messages/s | Speedup | Efficiency | Slowest / fastest worker | Target |
|---:|---:|---|---:|---:|---|
| 1 | 12.78 | 1.000 (1.000–1.000) | 1.00 | 1.000 |  |
| 2 | 23.08 | 1.827 (1.792–1.863) | 0.91 | 1.043 | MET |
| 4 | 36.10 | 2.874 (2.817–2.932) | 0.72 | 1.049 | MET |

## Loopback UDP

Lossless up to 500,000 datagrams/s in the ramp. At 250,000/s, 0 of 5,000,000 lost. Target MET.

| ns | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| scheduled send to view | 2,230 | 2,656 | 4,928 | 127,830 | 1,334,179 | 2,074,261 |
| of which sender lateness | 31 | 52 | 528 | 73,015 | 1,330,793 | 2,070,459 |

## Journal, memory, idle

- Journal drains 91.2 to 95.4 MB/s of input, worst case 1.76 times the configured 51.8 MB/s. 91.8 bytes per message, longest commit 17.49 ms. MET.
- Memory, engine book: 146.8 bytes per live order at 50,000 of 65,536, 112.0 per order of capacity. MISSED.
- Memory, hand book: 83.9 bytes per live order at 50,000 of 65,536, 64.0 per order of capacity. MET.
- Idle, no traffic: 0.052% of one core. MET.

## AVX2 bitmap scan

- balanced: 22.84 ns scalar, 23.56 ns AVX2, ratio 1.029 (1.025–1.034)
- distant: 24.46 ns scalar, 25.29 ns AVX2, ratio 1.037 (1.023–1.052)
