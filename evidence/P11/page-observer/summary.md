# page-observer-20261229T113642Z

Engine on CPU 1 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power, 30 paired blocks. Browser: headless Chromium with software rendering, which costs more processor time than a graphics card would leave. Kept apart means CPUs 0,2,3,4,6,7.

## Half load

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 137 | 187 | 1,455 | 17,419 | 28,518 | 37,239 | | | | |
| blank | 137 | 191 | 1,823 | 18,064 | 29,206 | 35,298 | 1.07 (0.74–1.54) | INCONCLUSIVE | 1.03 (0.82–1.31) | INCONCLUSIVE |
| paused | 137 | 199 | 2,019 | 17,329 | 29,195 | 35,819 | 1.77 (1.11–2.83) | MISSED | 1.29 (0.91–1.83) | INCONCLUSIVE |
| playing | 149 | 9,238 | 23,899 | 46,243 | 64,656 | 67,317 | 21.64 (13.40–34.95) | MISSED | 3.06 (2.02–4.64) | MISSED |
| playing apart | 149 | 5,281 | 17,763 | 26,013 | 39,682 | 45,234 | 13.52 (8.83–20.68) | MISSED | 1.91 (1.29–2.83) | MISSED |

- paused vs blank: p99 1.66 (1.03–2.66), p99.9 1.25 (0.85–1.82)
- playing vs blank: p99 20.25 (12.31–33.30), p99.9 2.96 (1.89–4.64)
- playing apart vs playing: p99 0.62 (0.40–0.98), p99.9 0.62 (0.39–1.01)

## Closed loop

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 113 | 141 | 213 | 440 | 1,826 | 21,014 | | | | |
| blank | 113 | 142 | 212 | 441 | 1,917 | 19,893 | 1.00 (0.99–1.00) | MET | 1.00 (0.99–1.01) | MET |
| paused | 113 | 142 | 213 | 445 | 1,937 | 15,875 | 1.01 (0.99–1.02) | INCONCLUSIVE | 1.01 (0.99–1.02) | MET |
| playing | 116 | 231 | 337 | 606 | 8,738 | 21,121 | 1.63 (1.59–1.67) | MISSED | 1.39 (1.37–1.42) | MISSED |
| playing apart | 116 | 219 | 324 | 591 | 8,468 | 23,070 | 1.52 (1.51–1.52) | MISSED | 1.34 (1.33–1.35) | MISSED |

- paused vs blank: p99 1.01 (1.00–1.02), p99.9 1.01 (1.00–1.02)
- playing vs blank: p99 1.63 (1.59–1.67), p99.9 1.40 (1.37–1.42)
- playing apart vs playing: p99 0.93 (0.91–0.95), p99.9 0.96 (0.95–0.97)

Latencies in ns, medians over blocks. Ratios carry paired 95% intervals. Not covered: a page streaming a native run through the local service, other browsers, a visible window.
