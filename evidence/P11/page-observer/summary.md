# page-observer-20261229T065417Z

Engine on CPU 0 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power, 30 paired blocks. Browser: headless Chromium with software rendering, which costs more processor time than a graphics card would leave. Kept apart means CPUs 1,2,3,5,6,7.

## Half load

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 138 | 228 | 6,996 | 16,480 | 26,304 | 30,687 | | | | |
| blank | 138 | 229 | 8,441 | 19,978 | 30,582 | 39,185 | 1.38 (0.72–2.63) | INCONCLUSIVE | 1.49 (0.93–2.39) | INCONCLUSIVE |
| paused | 139 | 245 | 8,698 | 17,945 | 30,476 | 38,247 | 1.75 (0.93–3.30) | INCONCLUSIVE | 1.27 (0.91–1.78) | INCONCLUSIVE |
| playing | 152 | 10,784 | 25,048 | 35,449 | 45,026 | 50,322 | 7.39 (4.57–11.97) | MISSED | 2.26 (1.79–2.84) | MISSED |
| playing apart | 151 | 6,033 | 17,777 | 26,906 | 39,470 | 43,621 | 6.25 (3.66–10.67) | MISSED | 2.15 (1.39–3.32) | MISSED |

- paused vs blank: p99 1.27 (0.57–2.82), p99.9 0.85 (0.48–1.51)
- playing vs blank: p99 5.37 (2.73–10.59), p99.9 1.51 (0.96–2.39)
- playing apart vs playing: p99 0.84 (0.59–1.22), p99.9 0.95 (0.67–1.35)

## Closed loop

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 114 | 145 | 217 | 468 | 2,692 | 18,025 | | | | |
| blank | 114 | 148 | 219 | 470 | 2,773 | 20,270 | 1.00 (0.93–1.07) | INCONCLUSIVE | 1.00 (0.96–1.04) | MET |
| paused | 114 | 147 | 217 | 464 | 2,599 | 17,634 | 0.99 (0.93–1.05) | INCONCLUSIVE | 1.00 (0.96–1.04) | MET |
| playing | 118 | 245 | 355 | 623 | 8,803 | 20,437 | 1.61 (1.51–1.72) | MISSED | 1.34 (1.29–1.39) | MISSED |
| playing apart | 118 | 228 | 334 | 607 | 8,711 | 21,246 | 1.50 (1.41–1.60) | MISSED | 1.29 (1.24–1.34) | MISSED |

- paused vs blank: p99 0.99 (0.95–1.03), p99.9 1.00 (0.97–1.03)
- playing vs blank: p99 1.61 (1.54–1.69), p99.9 1.34 (1.30–1.39)
- playing apart vs playing: p99 0.93 (0.90–0.97), p99.9 0.96 (0.94–0.98)

Latencies in ns, medians over blocks. Ratios carry paired 95% intervals. Not covered: a page streaming a native run through the local service, other browsers, a visible window.
