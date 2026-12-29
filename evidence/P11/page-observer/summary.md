# page-observer-20261229T162521Z

Engine on CPU 3 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power, 30 paired blocks. Browser: headless Chromium with software rendering, which costs more processor time than a graphics card would leave. Kept apart means CPUs 0,1,2,4,5,6.

## Half load

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 118 | 155 | 300 | 11,070 | 26,394 | 36,424 | | | | |
| blank | 118 | 156 | 325 | 13,377 | 25,745 | 37,222 | 1.33 (0.81–2.19) | INCONCLUSIVE | 1.22 (0.72–2.07) | INCONCLUSIVE |
| paused | 118 | 157 | 370 | 11,305 | 20,840 | 25,653 | 1.20 (0.89–1.64) | INCONCLUSIVE | 0.98 (0.57–1.69) | INCONCLUSIVE |
| playing | 127 | 3,588 | 15,624 | 34,338 | 46,349 | 54,897 | 46.90 (37.19–59.14) | MISSED | 3.25 (2.09–5.05) | MISSED |
| playing apart | 126 | 1,103 | 13,200 | 26,391 | 113,650 | 126,415 | 34.71 (27.71–43.48) | MISSED | 3.53 (2.15–5.78) | MISSED |

- paused vs blank: p99 0.91 (0.49–1.66), p99.9 0.80 (0.44–1.46)
- playing vs blank: p99 35.23 (19.85–62.53), p99.9 2.66 (1.72–4.11)
- playing apart vs playing: p99 0.74 (0.66–0.83), p99.9 1.09 (0.72–1.62)

## Closed loop

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 92 | 117 | 183 | 414 | 1,732 | 14,934 | | | | |
| blank | 92 | 117 | 183 | 416 | 1,830 | 23,757 | 1.01 (1.00–1.01) | MET | 1.01 (1.00–1.01) | MET |
| paused | 92 | 117 | 184 | 416 | 1,826 | 16,987 | 1.01 (1.00–1.02) | MET | 1.01 (1.00–1.01) | MET |
| playing | 94 | 184 | 287 | 553 | 5,827 | 21,293 | 1.60 (1.56–1.63) | MISSED | 1.34 (1.33–1.36) | MISSED |
| playing apart | 93 | 181 | 277 | 544 | 4,308 | 18,558 | 1.51 (1.50–1.52) | MISSED | 1.31 (1.31–1.32) | MISSED |

- paused vs blank: p99 1.00 (1.00–1.01), p99.9 1.00 (0.99–1.01)
- playing vs blank: p99 1.59 (1.55–1.62), p99.9 1.34 (1.32–1.35)
- playing apart vs playing: p99 0.95 (0.93–0.97), p99.9 0.98 (0.97–0.99)

Latencies in ns, medians over blocks. Ratios carry paired 95% intervals. Not covered: a page streaming a native run through the local service, other browsers, a visible window.
