# The page beside the engine

What an open browser costs the engine on the same laptop. Protocol: `configs/protocols/page-observer-v1.json`. Command: `tools/bf bench page`. Full tables: `evidence/P11/page-observer/summary.md`. 30 paired blocks on 29 December 2026.

| Beside the engine | p99 at half load | Against no browser (95%) | p99 back to back | Against no browser (95%) |
|---|---:|---|---:|---|
| No browser | 1.2 µs | | 216 ns | |
| Empty page | 0.8 µs | 0.68 (0.40–1.16) | 215 ns | 0.99 (0.97–1.01) |
| Recovery screen, still | 1.5 µs | 1.55 (0.68–3.50) | 217 ns | 1.03 (0.97–1.08) |
| Recovery screen, playing | 31.6 µs | 19.6 (12.3–31.3) | 380 ns | 1.75 (1.69–1.81) |
| Playing, off the engine's physical core | 18.2 µs | 12.3 (7.7–19.8) | 348 ns | 1.60 (1.56–1.63) |

## Reading

- The target, at most 2% more at p99, is missed while the page plays.
- The median barely moves: 136 to 151 ns at half load.
- A still page against an empty one is higher at half load, 2.29 (1.14–4.58), and inconclusive back to back, 1.04 (0.99–1.09).
- Sharing the physical core explains a minor part. The rest was not separated: the processors share a clock and power budget, the last cache level and memory, and hardware counters are blocked.
- The page does not talk to the engine here. This is the cost of a busy browser on the same machine, so a slow page cannot hold the engine back, but it does compete for the hardware.

For timing, close the page. A second run on the same day found a cost for the still screen too: 1.77 times (1.11–2.83) at half load, none back to back. To watch a live engine without this cost, run the browser on another machine; that was not measured.

## Limits

Headless Chromium with software rendering, which costs more processor time than a graphics card would leave. A page that streams a native run through the local service, other browsers and a visible window were not measured.
