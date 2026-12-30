# page-observer-20261230T130124Z

Engine on CPU 1 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power, 30 paired blocks. Browser: headless Chromium with software rendering, which costs more processor time than a graphics card would leave. Kept apart means CPUs 0,2,3,4,6,7.

## Half load

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 118 | 156 | 279 | 10,803 | 23,372 | 29,704 | | | | |
| blank | 118 | 156 | 334 | 12,937 | 25,696 | 37,742 | 0.82 (0.40–1.68) | INCONCLUSIVE | 0.90 (0.47–1.74) | INCONCLUSIVE |
| paused | 118 | 157 | 435 | 16,422 | 34,603 | 39,743 | 1.74 (0.64–4.72) | INCONCLUSIVE | 1.39 (0.66–2.93) | INCONCLUSIVE |
| playing | 127 | 3,859 | 19,995 | 35,396 | 47,777 | 52,415 | 47.97 (19.97–115.22) | MISSED | 2.61 (1.24–5.49) | MISSED |
| playing apart | 126 | 1,109 | 13,072 | 25,416 | 67,090 | 74,820 | 33.91 (16.10–71.44) | MISSED | 2.45 (1.21–4.94) | MISSED |

- paused vs blank: p99 2.11 (1.04–4.31), p99.9 1.54 (0.92–2.61)
- playing vs blank: p99 58.32 (33.68–100.99), p99.9 2.89 (1.60–5.25)
- playing apart vs playing: p99 0.71 (0.40–1.26), p99.9 0.94 (0.51–1.71)

## Closed loop

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 92 | 117 | 178 | 410 | 1,670 | 15,817 | | | | |
| blank | 92 | 117 | 178 | 409 | 1,758 | 26,228 | 1.01 (0.99–1.02) | INCONCLUSIVE | 1.01 (0.99–1.02) | MET |
| paused | 92 | 118 | 179 | 412 | 1,806 | 15,933 | 1.01 (1.00–1.03) | INCONCLUSIVE | 1.01 (1.00–1.02) | MET |
| playing | 94 | 182 | 292 | 554 | 8,328 | 19,860 | 1.72 (1.66–1.79) | MISSED | 1.38 (1.36–1.41) | MISSED |
| playing apart | 94 | 178 | 273 | 539 | 4,415 | 20,698 | 1.53 (1.52–1.55) | MISSED | 1.31 (1.30–1.32) | MISSED |

- paused vs blank: p99 1.01 (0.99–1.03), p99.9 1.01 (0.98–1.03)
- playing vs blank: p99 1.71 (1.65–1.78), p99.9 1.37 (1.34–1.40)
- playing apart vs playing: p99 0.89 (0.86–0.92), p99.9 0.95 (0.93–0.97)

Latencies in ns, medians over blocks. Ratios carry paired 95% intervals. Not covered: a page streaming a native run through the local service, other browsers, a visible window.
