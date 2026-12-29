# page-observer-20261229T003724Z

Engine on CPU 3 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power, 30 paired blocks. Browser: headless Chromium with software rendering, which costs more processor time than a graphics card would leave. Kept apart means CPUs 0,1,2,4,5,6.

## Half load

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 138 | 203 | 3,721 | 19,148 | 31,058 | 37,199 | | | | |
| blank | 138 | 206 | 3,685 | 18,228 | 32,222 | 43,215 | 1.36 (0.63–2.91) | INCONCLUSIVE | 1.25 (0.65–2.41) | INCONCLUSIVE |
| paused | 138 | 208 | 4,164 | 20,869 | 33,862 | 41,178 | 0.98 (0.52–1.85) | INCONCLUSIVE | 0.99 (0.60–1.66) | INCONCLUSIVE |
| playing | 150 | 10,475 | 24,712 | 40,582 | 52,963 | 56,294 | 6.90 (4.32–11.02) | MISSED | 1.79 (1.17–2.73) | MISSED |
| playing apart | 149 | 5,416 | 18,502 | 26,775 | 38,518 | 42,731 | 4.87 (3.09–7.69) | MISSED | 1.32 (1.00–1.73) | INCONCLUSIVE |

- paused vs blank: p99 0.72 (0.32–1.63), p99.9 0.80 (0.41–1.55)
- playing vs blank: p99 5.08 (2.54–10.15), p99.9 1.43 (0.79–2.60)
- playing apart vs playing: p99 0.71 (0.63–0.80), p99.9 0.74 (0.53–1.02)

## Closed loop

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 113 | 142 | 214 | 443 | 1,852 | 23,864 | | | | |
| blank | 113 | 142 | 214 | 441 | 2,025 | 22,207 | 1.00 (0.99–1.01) | MET | 0.99 (0.98–1.01) | MET |
| paused | 113 | 143 | 215 | 447 | 1,993 | 20,512 | 1.01 (1.00–1.02) | INCONCLUSIVE | 1.01 (1.00–1.03) | MET |
| playing | 117 | 229 | 338 | 609 | 8,641 | 22,525 | 1.57 (1.56–1.59) | MISSED | 1.37 (1.35–1.38) | MISSED |
| playing apart | 116 | 221 | 327 | 596 | 8,539 | 19,881 | 1.53 (1.51–1.54) | MISSED | 1.34 (1.32–1.36) | MISSED |

- paused vs blank: p99 1.01 (1.00–1.03), p99.9 1.02 (1.00–1.04)
- playing vs blank: p99 1.57 (1.56–1.59), p99.9 1.37 (1.36–1.39)
- playing apart vs playing: p99 0.97 (0.96–0.98), p99.9 0.98 (0.97–0.99)

Latencies in ns, medians over blocks. Ratios carry paired 95% intervals. Not covered: a page streaming a native run through the local service, other browsers, a visible window.
