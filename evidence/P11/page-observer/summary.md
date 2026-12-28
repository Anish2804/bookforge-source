# page-observer-20261228T212637Z

Engine on CPU 0 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power, 30 paired blocks. Browser: headless Chromium with software rendering, which costs more processor time than a graphics card would leave. Kept apart means CPUs 1,2,3,5,6,7.

## Half load

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 136 | 189 | 1,200 | 21,702 | 110,052 | 122,490 | | | | |
| blank | 136 | 184 | 788 | 14,993 | 25,790 | 33,284 | 0.68 (0.40–1.16) | INCONCLUSIVE | 0.68 (0.41–1.11) | INCONCLUSIVE |
| paused | 137 | 203 | 1,471 | 23,870 | 37,672 | 42,663 | 1.55 (0.68–3.50) | INCONCLUSIVE | 0.89 (0.51–1.56) | INCONCLUSIVE |
| playing | 151 | 15,953 | 31,640 | 61,269 | 72,592 | 78,775 | 19.61 (12.30–31.28) | MISSED | 1.91 (1.29–2.84) | MISSED |
| playing apart | 149 | 5,101 | 18,191 | 40,635 | 125,502 | 135,503 | 12.31 (7.65–19.80) | MISSED | 1.72 (1.06–2.79) | MISSED |

- paused vs blank: p99 2.29 (1.14–4.58), p99.9 1.31 (0.79–2.18)
- playing vs blank: p99 29.00 (19.49–43.14), p99.9 2.83 (1.81–4.41)
- playing apart vs playing: p99 0.63 (0.53–0.74), p99.9 0.90 (0.61–1.31)

## Closed loop

| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |
|---|---:|---:|---:|---:|---:|---:|---|---|---|---|
| off | 113 | 143 | 216 | 445 | 1,823 | 17,926 | | | | |
| blank | 113 | 142 | 215 | 444 | 1,887 | 25,027 | 0.99 (0.97–1.01) | MET | 0.99 (0.96–1.02) | MET |
| paused | 113 | 144 | 217 | 457 | 1,946 | 18,579 | 1.03 (0.97–1.08) | INCONCLUSIVE | 1.03 (0.98–1.09) | INCONCLUSIVE |
| playing | 117 | 256 | 380 | 643 | 8,724 | 26,568 | 1.75 (1.69–1.81) | MISSED | 1.45 (1.39–1.51) | MISSED |
| playing apart | 116 | 231 | 348 | 612 | 8,247 | 125,715 | 1.60 (1.56–1.63) | MISSED | 1.36 (1.32–1.39) | MISSED |

- paused vs blank: p99 1.04 (0.99–1.09), p99.9 1.04 (0.99–1.10)
- playing vs blank: p99 1.77 (1.72–1.82), p99.9 1.47 (1.41–1.52)
- playing apart vs playing: p99 0.91 (0.89–0.94), p99.9 0.93 (0.90–0.97)

Latencies in ns, medians over blocks. Ratios carry paired 95% intervals. Not covered: a page streaming a native run through the local service, other browsers, a visible window.
