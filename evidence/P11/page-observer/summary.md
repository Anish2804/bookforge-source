# page-observer-20261230T043216Z

Engine on CPU 1 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power, 30 paired blocks. Browser: headless Chromium with software rendering, which costs more processor time than a graphics card would leave. Kept apart means CPUs 0,2,3,4,6,7.

## Half load

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 118 | 154 | 274 | 9,981 | 18,348 | 22,688 | | | | |
| blank | 118 | 154 | 267 | 12,259 | 63,280 | 74,679 | 0.74 (0.38–1.45) | INCONCLUSIVE | 1.14 (0.64–2.02) | INCONCLUSIVE |
| paused | 118 | 156 | 342 | 13,735 | 63,703 | 74,878 | 1.29 (0.50–3.29) | INCONCLUSIVE | 1.54 (0.77–3.09) | INCONCLUSIVE |
| playing | 126 | 3,499 | 16,516 | 32,381 | 43,862 | 48,007 | 44.36 (23.47–83.86) | MISSED | 3.46 (2.01–5.96) | MISSED |
| playing apart | 126 | 790 | 12,646 | 22,465 | 29,682 | 35,007 | 45.35 (18.85–109.08) | MISSED | 3.04 (1.46–6.34) | MISSED |

- paused vs blank: p99 1.74 (0.91–3.33), p99.9 1.35 (0.79–2.32)
- playing vs blank: p99 59.98 (51.47–69.89), p99.9 3.04 (2.41–3.83)
- playing apart vs playing: p99 1.02 (0.59–1.78), p99.9 0.88 (0.50–1.55)

## Closed loop

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 91 | 115 | 177 | 406 | 1,616 | 14,873 | | | | |
| blank | 91 | 115 | 176 | 406 | 1,715 | 19,726 | 1.00 (0.99–1.01) | MET | 1.00 (1.00–1.00) | MET |
| paused | 91 | 116 | 178 | 410 | 1,769 | 15,647 | 1.01 (1.00–1.02) | INCONCLUSIVE | 1.01 (1.00–1.02) | MET |
| playing | 94 | 180 | 283 | 546 | 7,768 | 19,525 | 1.65 (1.61–1.70) | MISSED | 1.36 (1.34–1.38) | MISSED |
| playing apart | 93 | 177 | 271 | 536 | 5,820 | 18,995 | 1.53 (1.52–1.55) | MISSED | 1.32 (1.31–1.33) | MISSED |

- paused vs blank: p99 1.01 (1.01–1.02), p99.9 1.01 (1.00–1.01)
- playing vs blank: p99 1.66 (1.61–1.70), p99.9 1.36 (1.34–1.38)
- playing apart vs playing: p99 0.93 (0.90–0.95), p99.9 0.97 (0.96–0.98)

Latencies in ns, medians over blocks. Ratios carry paired 95% intervals. Not covered: a page streaming a native run through the local service, other browsers, a visible window.
