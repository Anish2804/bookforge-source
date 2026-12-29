# 16. Trust a layout only where it was measured to win

Status: accepted for mean time. For p99 it missed three of four targets on held-out sessions ([result](../results/selection-generalization-v1.md))

## Decision

1. A session's layout follows from its declared limits: order capacity, price span, id span and memory budget. Its name or an earlier session is not needed.
2. Layouts are ordered by their mean time against the stock hand-written book B2 over 29 development regimes. B2 ran in all of them, so a layout is not punished for regimes it did not fit.
3. An id table that grows with the id span is trusted up to the largest size at which it still beat B2 in every smaller case. That is 16 MiB for mean time and 8 MiB for p99.
4. The answer is the first trusted layout that fits. If none is expected to beat B2, the answer is B2.

## Why

- The earlier fallback ranked only layouts that fitted every validation regime. Two regimes with a tight memory limit removed the direct id table for all others.
- The limit on the table has a physical reason. The processor has 8 MiB of last-level cache. In the one development regime with a 16 MiB table, p99 of the direct layout was 1.24 times that of B2, while it was lower in all 18 with a smaller one.

## Rejected

Each was judged by hiding one development regime at a time, and by hiding whole groups.

- **Weighting regimes by similarity.** Median regret fell by at most one point, and it needs a sample of an earlier session.
- **Preferring layouts with little spread.** It favoured layouts that are slow everywhere. The worst case rose to 2.3 times B2.
- **A limit for every layout.** One noisy regime then removes a good layout, and layouts measured three times lead the order.

## Limits

The size of the id table is the only thing that triggers caution. Thin books with distant prices need it too, which the evaluation showed. One processor, synthetic sessions. The 8 MiB limit rests on a single regime beyond it. A machine with another cache needs its own development run.

## What would change this

A rule that also looks at the distance between occupied prices, if it holds on a new draw. The present one, under `configs/protocols/generalization-v1.json`, is spent.
