# page-observer-20261230T001546Z

Engine on CPU 0 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power, 30 paired blocks. Browser: headless Chromium with software rendering, which costs more processor time than a graphics card would leave. Kept apart means CPUs 1,2,3,5,6,7.

## Half load

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 118 | 158 | 832 | 13,118 | 23,904 | 28,948 | | | | |
| blank | 118 | 157 | 627 | 14,481 | 23,792 | 30,496 | 0.73 (0.29–1.87) | INCONCLUSIVE | 0.72 (0.37–1.41) | INCONCLUSIVE |
| paused | 118 | 159 | 809 | 13,798 | 23,667 | 27,451 | 0.87 (0.45–1.69) | INCONCLUSIVE | 0.63 (0.39–1.03) | MET |
| playing | 127 | 3,214 | 15,695 | 27,724 | 40,423 | 48,368 | 14.01 (6.62–29.62) | MISSED | 1.29 (0.75–2.24) | INCONCLUSIVE |
| playing apart | 126 | 1,499 | 13,058 | 23,057 | 32,857 | 40,014 | 14.33 (5.53–37.16) | MISSED | 1.48 (0.67–3.27) | INCONCLUSIVE |

- paused vs blank: p99 1.19 (0.53–2.65), p99.9 0.88 (0.54–1.45)
- playing vs blank: p99 19.16 (11.18–32.85), p99.9 1.80 (1.17–2.77)
- playing apart vs playing: p99 1.02 (0.61–1.71), p99.9 1.14 (0.68–1.92)

## Closed loop

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 92 | 116 | 178 | 410 | 1,769 | 17,091 | | | | |
| blank | 91 | 116 | 178 | 410 | 1,836 | 20,293 | 1.00 (0.99–1.02) | MET | 1.00 (1.00–1.01) | MET |
| paused | 92 | 117 | 180 | 413 | 1,868 | 17,937 | 1.01 (1.00–1.02) | INCONCLUSIVE | 1.01 (1.00–1.02) | MET |
| playing | 94 | 180 | 283 | 549 | 8,375 | 20,142 | 1.66 (1.61–1.71) | MISSED | 1.36 (1.34–1.38) | MISSED |
| playing apart | 93 | 177 | 271 | 536 | 4,847 | 18,729 | 1.52 (1.50–1.53) | MISSED | 1.31 (1.30–1.32) | MISSED |

- paused vs blank: p99 1.01 (0.99–1.02), p99.9 1.01 (1.00–1.02)
- playing vs blank: p99 1.66 (1.60–1.71), p99.9 1.35 (1.33–1.38)
- playing apart vs playing: p99 0.91 (0.89–0.94), p99.9 0.96 (0.95–0.98)

Latencies in ns, medians over blocks. Ratios carry paired 95% intervals. Not covered: a page streaming a native run through the local service, other browsers, a visible window.
