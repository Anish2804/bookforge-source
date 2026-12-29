# page-live-20261229T163330Z

Engine on CPU 3 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power, 20 paired blocks. Browser: headless Chromium with software rendering, which costs more processor time than a graphics card would leave. Kept apart means CPUs 0,1,2,4,5,6.

## Half load

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 118 | 156 | 429 | 14,018 | 111,217 | 172,438 | | | | |
| sampled | 119 | 179 | 5,485 | 14,568 | 83,703 | 156,342 | 13.49 (10.58–17.20) | MISSED | 1.05 (0.64–1.72) | INCONCLUSIVE |
| service | 120 | 200 | 6,703 | 18,091 | 128,254 | 196,241 | 15.41 (13.68–17.36) | MISSED | 1.64 (0.78–3.46) | INCONCLUSIVE |
| page | 123 | 903 | 12,071 | 30,158 | 132,698 | 216,215 | 31.23 (24.77–39.39) | MISSED | 2.01 (1.21–3.33) | MISSED |
| page apart | 123 | 651 | 10,871 | 25,221 | 162,116 | 211,838 | 24.81 (22.08–27.87) | MISSED | 1.64 (1.01–2.68) | INCONCLUSIVE |

- service vs sampled: p99 1.14 (0.92–1.41), p99.9 1.56 (0.75–3.22)
- page vs sampled: p99 2.32 (1.67–3.21), p99.9 1.91 (1.16–3.16)
- page vs service: p99 2.03 (1.62–2.54), p99.9 1.23 (0.57–2.66)
- page apart vs page: p99 0.79 (0.64–0.99), p99.9 0.82 (0.52–1.28)

## Closed loop

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 92 | 116 | 181 | 409 | 1,704 | 125,379 | | | | |
| sampled | 93 | 119 | 186 | 429 | 2,619 | 89,983 | 1.04 (1.02–1.05) | MISSED | 1.06 (1.04–1.08) | INCONCLUSIVE |
| service | 93 | 120 | 189 | 436 | 2,641 | 146,831 | 1.04 (1.03–1.05) | MISSED | 1.06 (1.06–1.07) | MISSED |
| page | 94 | 162 | 232 | 508 | 8,336 | 155,866 | 1.30 (1.26–1.33) | MISSED | 1.25 (1.23–1.27) | MISSED |
| page apart | 94 | 162 | 228 | 507 | 8,271 | 202,961 | 1.26 (1.24–1.28) | MISSED | 1.24 (1.23–1.26) | MISSED |

- service vs sampled: p99 1.00 (0.99–1.02), p99.9 1.00 (0.98–1.02)
- page vs sampled: p99 1.25 (1.22–1.29), p99.9 1.18 (1.15–1.21)
- page vs service: p99 1.25 (1.22–1.27), p99.9 1.18 (1.16–1.20)
- page apart vs page: p99 0.97 (0.95–1.00), p99.9 0.99 (0.98–1.01)

Latencies in ns, medians over blocks. Ratios carry paired 95% intervals. Not covered: other browsers, a visible window, a phone, a page on another machine.
