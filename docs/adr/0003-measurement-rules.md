# ADR 3: Measurement rules, and two mistakes that shaped them

**Decision.** Final state is checked against the reference in every timed process. Samples are never excluded. Comparisons use randomized paired blocks and intervals over trials. Open-loop latency starts at intended arrival.

**Mistake 1: a noisy core.** The first open-loop curve had a p99 of 254 µs at 25% load. Stall accounting showed the pinned core losing about 7% of its time with almost no context switches, which points to interrupts. Protocol v2 picks the quietest physical core using a spin scan that contains no book code. Stolen time is reported next to latency and never subtracted.

**Mistake 2: an unfair comparison.** The first race reported a layout at 0.63x the time of the hand-tuned baseline (B2). Prefetch hints were issued outside the per-event timer, and B2 had no prefetch support. The race was stopped, hints moved inside the interval, and B2 now competes in all six page and prefetch variants. Holdout comparisons choose the strongest baseline with hindsight, which favours the baseline.

**Known limits.** The timer bracket costs about 12 ns and serializes execution, so per-event latency is not additive to throughput. Hardware counters are closed to ordinary users on this host (`perf_event_paranoid=4`). Only the comparison of [ADR 15](0015-counters-and-live-view.md) has them; other cache explanations are inferred from structure sizes and controlled comparisons.
