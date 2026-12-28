# Engine matrix v1, superseded: observers were compared only with an idle machine

Synthetic workload `balanced`, seed 73, 1,000,000 timed messages. 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, engine on CPU 1, governor powersave, mains power. Ratios carry paired 95% intervals over 10 blocks. Hardware counters: BLOCKED (perf_event_paranoid=4).

## Datagram to published view

Capacity 7.50 M messages/s with one message per datagram and per-datagram timing. The table is at 50% of that, in ns from scheduled arrival, medians over blocks. Target MISSED.

| Subject | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| off | 136 | 193 | 1,701 | 20,239 | 41,375 | 46,679 |
| hand | 158 | 198 | 693 | 21,731 | 49,894 | 56,329 |
| ring | 326 | 5,688 | 25,818 | 172,275 | 213,545 | 218,615 |
| batch-16 | 1,454 | 1,966 | 3,504 | 11,363 | 61,587 | 72,794 |
| ring: wait only | 168 | 5,489 | 25,632 | 172,063 | 213,545 | 218,386 |

| Closed loop | M messages/s | Allocations |
|---|---:|---:|
| engine-1 | 7.50 | 0 |
| engine-16 | 12.41 | 0 |
| hand-1 | 6.22 | 0 |
| hand-16 | 10.65 | 0 |

Engine book against hand-written book, time per message: 0.829 (0.822–0.836) at 1 per datagram, 0.860 (0.853–0.867) at 16 per datagram.

## Load

| Load | Stable | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---:|---|---:|---:|---:|---:|---:|---:|
| 10% | yes | 200 | 283 | 701 | 6,960 | 40,740 | 129,261 |
| 25% | yes | 158 | 232 | 1,808 | 8,648 | 72,169 | 135,018 |
| 50% | yes | 136 | 185 | 1,376 | 16,259 | 30,370 | 38,065 |
| 75% | yes | 131 | 243 | 17,803 | 46,560 | 110,052 | 125,592 |
| 90% | yes | 134 | 2,566 | 45,185 | 99,259 | 117,248 | 123,857 |
| 100% | yes | 143 | 61,164 | 204,021 | 275,132 | 276,825 | 277,608 |
| 120% | no | 7,395,555 | 12,894,814 | 13,544,972 | 13,924,232 | 13,928,685 | 13,928,685 |
| 150% | no | 18,150,263 | 33,591,532 | 34,891,850 | 35,216,929 | 35,241,545 | 35,241,545 |

## Observers

| Condition | Observer | p99 ratio | | p99.9 ratio | | Samples dropped |
|---|---|---|---|---|---|---:|
| half load | counters | 0.906 (0.558–1.472) | INCONCLUSIVE | 0.748 (0.510–1.095) | INCONCLUSIVE | 0 of 0 |
| half load | sampled | 4.384 (3.079–6.243) | MISSED | 0.875 (0.644–1.188) | INCONCLUSIVE | 0 of 1,875,000 |
| half load | stalled | 5.524 (3.068–9.946) | MISSED | 1.301 (0.830–2.041) | INCONCLUSIVE | 1,752,120 of 1,875,000 |
| closed loop | counters | 1.007 (0.986–1.028) | INCONCLUSIVE | 1.012 (0.987–1.038) | MET | 0 of 0 |
| closed loop | sampled | 1.024 (0.995–1.055) | INCONCLUSIVE | 1.055 (1.024–1.087) | INCONCLUSIVE | 0 of 1,875,000 |
| closed loop | stalled | 1.018 (1.000–1.037) | INCONCLUSIVE | 1.059 (1.037–1.082) | INCONCLUSIVE | 1,752,120 of 1,875,000 |

## Partitions in parallel

| Workers | M messages/s | Speedup | Efficiency | Slowest / fastest worker | Target |
|---:|---:|---|---:|---:|---|
| 1 | 12.77 | 1.000 (1.000–1.000) | 1.00 | 1.000 |  |
| 2 | 22.99 | 1.807 (1.786–1.829) | 0.90 | 1.056 | MET |
| 4 | 35.53 | 2.796 (2.724–2.869) | 0.70 | 1.070 | MET |

## Loopback UDP

Lossless up to 500,000 datagrams/s in the ramp. At 250,000/s, 0 of 5,000,000 lost. Target MET.

| ns | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| scheduled send to view | 2,188 | 2,494 | 4,439 | 84,867 | 446,984 | 851,673 |
| of which sender lateness | 31 | 52 | 322 | 68,994 | 443,597 | 847,761 |

## Journal, memory, idle

- Journal drains 89.9 to 122.5 MB/s of input, worst case 1.74 times the configured 51.8 MB/s. 91.8 bytes per message, longest commit 25.14 ms. MET.
- Memory, engine book: 146.8 bytes per live order at 50,000 of 65,536, 112.0 per order of capacity. MISSED.
- Memory, hand book: 83.9 bytes per live order at 50,000 of 65,536, 64.0 per order of capacity. MET.
- Idle, no traffic: 0.049% of one core. MET.

## AVX2 bitmap scan

- balanced: 22.92 ns scalar, 23.4 ns AVX2, ratio 1.022 (1.010–1.034)
- distant: 24.87 ns scalar, 25.05 ns AVX2, ratio 1.007 (0.996–1.018)
