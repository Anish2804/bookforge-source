# page-live-20261230T044026Z

Engine on CPU 1 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power, 20 paired blocks. Browser: headless Chromium with software rendering, which costs more processor time than a graphics card would leave. Kept apart means CPUs 0,2,3,4,6,7.

## Half load

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 118 | 153 | 282 | 11,341 | 69,629 | 129,133 | | | | |
| sampled | 119 | 167 | 4,610 | 12,986 | 24,535 | 41,520 | 13.99 (10.50–18.63) | MISSED | 0.77 (0.37–1.61) | INCONCLUSIVE |
| service | 119 | 181 | 5,838 | 13,404 | 36,578 | 60,501 | 18.05 (13.47–24.20) | MISSED | 0.96 (0.41–2.25) | INCONCLUSIVE |
| page | 123 | 986 | 11,490 | 24,542 | 63,809 | 106,233 | 35.98 (27.24–47.51) | MISSED | 1.69 (0.73–3.92) | INCONCLUSIVE |
| page apart | 122 | 446 | 10,179 | 19,986 | 72,910 | 126,292 | 31.33 (23.78–41.27) | MISSED | 1.18 (0.56–2.46) | INCONCLUSIVE |

- service vs sampled: p99 1.29 (1.20–1.39), p99.9 1.24 (0.85–1.82)
- page vs sampled: p99 2.57 (2.37–2.79), p99.9 2.19 (1.54–3.12)
- page vs service: p99 1.99 (1.87–2.12), p99.9 1.76 (1.04–3.00)
- page apart vs page: p99 0.87 (0.83–0.92), p99.9 0.70 (0.49–0.99)

## Closed loop

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 91 | 115 | 174 | 404 | 1,718 | 124,611 | | | | |
| sampled | 93 | 118 | 180 | 423 | 2,739 | 40,850 | 1.03 (1.03–1.04) | MISSED | 1.05 (1.04–1.05) | INCONCLUSIVE |
| service | 93 | 118 | 182 | 426 | 2,744 | 40,469 | 1.04 (1.04–1.05) | MISSED | 1.05 (1.05–1.06) | MISSED |
| page | 93 | 158 | 218 | 500 | 8,404 | 44,207 | 1.27 (1.24–1.29) | MISSED | 1.24 (1.23–1.25) | MISSED |
| page apart | 93 | 156 | 211 | 496 | 4,919 | 73,687 | 1.21 (1.20–1.22) | MISSED | 1.23 (1.22–1.23) | MISSED |

- service vs sampled: p99 1.01 (1.01–1.02), p99.9 1.01 (1.00–1.01)
- page vs sampled: p99 1.23 (1.21–1.25), p99.9 1.18 (1.17–1.19)
- page vs service: p99 1.21 (1.19–1.24), p99.9 1.18 (1.17–1.18)
- page apart vs page: p99 0.96 (0.94–0.98), p99.9 0.99 (0.98–0.99)

Latencies in ns, medians over blocks. Ratios carry paired 95% intervals. Not covered: other browsers, a visible window, a phone, a page on another machine.
