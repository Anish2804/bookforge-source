# page-live-20261230T130935Z

Engine on CPU 1 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power, 20 paired blocks. Browser: headless Chromium with software rendering, which costs more processor time than a graphics card would leave. Kept apart means CPUs 0,2,3,4,6,7.

## Half load

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 118 | 155 | 313 | 13,621 | 131,640 | 213,884 | | | | |
| sampled | 119 | 179 | 5,468 | 14,005 | 130,582 | 203,805 | 14.77 (10.86–20.09) | MISSED | 0.60 (0.21–1.73) | INCONCLUSIVE |
| service | 120 | 194 | 6,438 | 16,124 | 148,148 | 214,324 | 17.46 (12.60–24.21) | MISSED | 0.77 (0.23–2.53) | INCONCLUSIVE |
| page | 123 | 982 | 11,526 | 30,793 | 149,629 | 213,971 | 32.93 (22.91–47.33) | MISSED | 1.07 (0.28–4.15) | INCONCLUSIVE |
| page apart | 123 | 525 | 11,052 | 28,789 | 189,841 | 242,510 | 28.47 (20.75–39.06) | MISSED | 1.36 (0.55–3.34) | INCONCLUSIVE |

- service vs sampled: p99 1.18 (1.08–1.29), p99.9 1.28 (0.55–2.99)
- page vs sampled: p99 2.23 (1.95–2.54), p99.9 1.78 (0.71–4.46)
- page vs service: p99 1.89 (1.62–2.19), p99.9 1.40 (0.65–3.00)
- page apart vs page: p99 0.86 (0.77–0.97), p99.9 1.26 (0.49–3.26)

## Closed loop

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 92 | 117 | 177 | 405 | 1,663 | 150,991 | | | | |
| sampled | 93 | 120 | 184 | 427 | 2,713 | 123,297 | 1.04 (1.03–1.04) | MISSED | 1.05 (1.05–1.06) | INCONCLUSIVE |
| service | 93 | 120 | 186 | 430 | 2,699 | 153,740 | 1.05 (1.04–1.06) | MISSED | 1.07 (1.05–1.08) | MISSED |
| page | 94 | 162 | 226 | 503 | 8,298 | 160,699 | 1.30 (1.27–1.34) | MISSED | 1.26 (1.24–1.28) | MISSED |
| page apart | 94 | 161 | 219 | 501 | 8,313 | 198,409 | 1.24 (1.23–1.26) | MISSED | 1.24 (1.23–1.24) | MISSED |

- service vs sampled: p99 1.01 (1.00–1.03), p99.9 1.01 (1.00–1.03)
- page vs sampled: p99 1.25 (1.22–1.29), p99.9 1.19 (1.17–1.21)
- page vs service: p99 1.24 (1.21–1.27), p99.9 1.18 (1.17–1.19)
- page apart vs page: p99 0.95 (0.93–0.98), p99.9 0.99 (0.97–1.00)

Latencies in ns, medians over blocks. Ratios carry paired 95% intervals. Not covered: other browsers, a visible window, a phone, a page on another machine.
