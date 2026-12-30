# page-live-20261230T002356Z

Engine on CPU 0 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power, 20 paired blocks. Browser: headless Chromium with software rendering, which costs more processor time than a graphics card would leave. Kept apart means CPUs 1,2,3,5,6,7.

## Half load

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 118 | 158 | 1,086 | 13,865 | 46,137 | 87,789 | | | | |
| sampled | 120 | 191 | 6,236 | 13,583 | 26,845 | 43,845 | 6.16 (5.36–7.08) | MISSED | 1.00 (0.43–2.32) | INCONCLUSIVE |
| service | 120 | 200 | 6,759 | 13,589 | 28,052 | 45,570 | 6.77 (5.91–7.76) | MISSED | 0.68 (0.39–1.17) | INCONCLUSIVE |
| page | 124 | 1,177 | 11,734 | 26,350 | 40,211 | 71,339 | 12.00 (10.31–13.97) | MISSED | 1.44 (0.96–2.17) | INCONCLUSIVE |
| page apart | 123 | 640 | 10,589 | 21,024 | 41,428 | 114,077 | 10.51 (9.12–12.10) | MISSED | 1.35 (0.88–2.06) | INCONCLUSIVE |

- service vs sampled: p99 1.10 (1.03–1.17), p99.9 0.68 (0.38–1.22)
- page vs sampled: p99 1.95 (1.80–2.11), p99.9 1.44 (0.75–2.78)
- page vs service: p99 1.77 (1.67–1.88), p99.9 2.12 (1.60–2.82)
- page apart vs page: p99 0.88 (0.82–0.94), p99.9 0.94 (0.77–1.14)

## Closed loop

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 91 | 116 | 178 | 409 | 1,780 | 121,567 | | | | |
| sampled | 93 | 119 | 184 | 430 | 2,700 | 40,487 | 1.03 (1.03–1.04) | MISSED | 1.05 (1.05–1.06) | INCONCLUSIVE |
| service | 93 | 120 | 185 | 434 | 2,738 | 41,447 | 1.04 (1.03–1.05) | MISSED | 1.06 (1.05–1.07) | MISSED |
| page | 94 | 161 | 224 | 505 | 8,433 | 46,312 | 1.29 (1.26–1.31) | MISSED | 1.24 (1.23–1.25) | MISSED |
| page apart | 94 | 159 | 218 | 504 | 8,374 | 43,491 | 1.25 (1.21–1.29) | MISSED | 1.24 (1.22–1.25) | MISSED |

- service vs sampled: p99 1.01 (1.00–1.01), p99.9 1.01 (1.00–1.02)
- page vs sampled: p99 1.25 (1.22–1.27), p99.9 1.18 (1.17–1.19)
- page vs service: p99 1.24 (1.21–1.27), p99.9 1.17 (1.16–1.18)
- page apart vs page: p99 0.97 (0.93–1.01), p99.9 1.00 (0.98–1.01)

Latencies in ns, medians over blocks. Ratios carry paired 95% intervals. Not covered: other browsers, a visible window, a phone, a page on another machine.
