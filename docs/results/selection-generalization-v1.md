# The second selection rule on held-out sessions

The rule `0a19e8ca3c75` was frozen from development evidence and committed (`0c3d6e2`) before any of these sessions existed. It was evaluated once, on 29 December 2026. Data: `evidence/P07/generalization.json`. Protocol, committed before the rule was written (`64c5e51`): `configs/protocols/generalization-v1.json`. The rule: [ADR 16](../adr/0016-trust-layouts-where-they-were-measured.md).

**Five of eight targets were met. Three of the four for p99 were missed.**

| Target | Time per update | p99 |
|---|---|---|
| Safe: no regime reliably more than 5% slower than the stock hand-written book B2 | MET | **MISSED**: in04 and tiny2 |
| Useful: faster than the strongest baseline over the 12 regimes like those of development | MET: 0.847 (0.749–0.956) | **MISSED**: 0.924 (0.800–1.067) |
| Better than the earlier fallback over the 12 regimes outside them | MET: 0.433 (0.197–0.953) | **MISSED**: 0.355 (0.111–1.134) |
| Median regret against the hindsight best at most 5% | MET: 0.52%, worst 29% | MET: 0.48%, worst 81% |

**Setup.** 24 regimes, two seeds, 500,000 updates, ten paired trials each, on an i5-1135G7. 20 regimes were drawn by hash, eight of them with one property outside the development ranges. Four are the regimes on which the first rule failed, with new seeds. The strongest baseline is picked with hindsight among B0, B1 and six variants of B2 that fit the memory budget. Ratios below 1 favour the rule. Brackets are 95% intervals.

## Every regime

| Regime | Group | Layout | Time against the strongest baseline | p99 against the strongest baseline | p99 against stock B2 | Regret, time | Regret, p99 |
|---|---|---|---|---|---:|---:|---:|
| in01 | within | L167 | 0.903 (0.895–0.912) | 0.899 (0.891–0.907) | 0.88 | 2% | -1% |
| in02 | within | L167 | 0.650 (0.643–0.658) | 0.921 (0.885–0.957) | 0.86 | -1% | 0% |
| in03 | within | L455 | 0.989 (0.982–0.996) | 1.007 (1.000–1.015) | 0.98 | 0% | 14% |
| in04 | within | L167 | 0.822 (0.812–0.832) | 1.431 (1.407–1.454) | 1.43 | -1% | 2% |
| in05 | within | L455 | 0.995 (0.989–1.002) | 1.031 (1.025–1.037) | 1.02 | 2% | 2% |
| in06 | within | L455 | 0.995 (0.991–0.999) | 1.041 (1.036–1.046) | 1.01 | 29% | 81% |
| in07 | within | L167 | 0.746 (0.738–0.754) | 0.640 (0.635–0.644) | 0.61 | 0% | 0% |
| in08 | within | L167 | 0.899 (0.893–0.906) | 0.811 (0.801–0.821) | 0.81 | 2% | -1% |
| in09 | within | L527 | 0.542 (0.536–0.548) | 0.634 (0.626–0.641) | 0.63 | 2% | 0% |
| in10 | within | L455 | 0.960 (0.940–0.980) | 1.039 (1.014–1.065) | 0.93 | 0% | 4% |
| in11 | within | L167 | 0.843 (0.829–0.857) | 0.834 (0.783–0.889) | 0.60 | -2% | 0% |
| in12 | within | L455 | 0.975 (0.956–0.993) | 1.066 (1.046–1.086) | 1.03 | 5% | 27% |
| tiny1 | beyond | L455 | 0.971 (0.968–0.974) | 1.004 (0.999–1.009) | 1.00 | 2% | 3% |
| tiny2 | beyond | L167 | 0.929 (0.923–0.936) | 1.687 (1.639–1.736) | 1.47 | 2% | 52% |
| large1 | beyond | L455 | 1.014 (1.010–1.018) | 1.074 (1.069–1.080) | 0.80 | 0% | -1% |
| large2 | beyond | L167 | 0.641 (0.624–0.658) | 0.639 (0.631–0.647) | 0.45 | 1% | -1% |
| quotes1 | beyond | L167 | 0.714 (0.706–0.722) | 0.862 (0.852–0.872) | 0.65 | -1% | -5% |
| quotes2 | beyond | L455 | 0.948 (0.943–0.954) | 1.067 (1.063–1.071) | 0.98 | 2% | 1% |
| takers1 | beyond | L455 | 1.052 (1.042–1.063) | 1.409 (1.396–1.422) | 0.93 | -4% | -0% |
| takers2 | beyond | L167 | 0.919 (0.906–0.933) | 0.932 (0.926–0.938) | 0.88 | 0% | 0% |
| replace_heavy | known | L167 | 0.678 (0.673–0.683) | 0.709 (0.692–0.726) | 0.58 | 1% | 1% |
| execution_heavy | known | L167 | 0.736 (0.734–0.739) | 0.705 (0.682–0.728) | 0.60 | 0% | 7% |
| empty_transitions | known | L167 | 0.917 (0.910–0.923) | 0.945 (0.938–0.951) | 0.94 | 3% | 3% |
| large_working_set | known | L167 | 0.769 (0.767–0.771) | 0.907 (0.897–0.918) | 0.70 | -5% | -1% |

B2 does not fit the budget of in09, so B1 stands in for it there. A negative regret means that the layout picked by the short screening was slower in the trials.

## What held

- **The known failure is repaired.** The four regimes that the first rule lost now take 0.68 to 0.92 times as long as the strongest baseline. This group shaped the rule, so it proves nothing about new workloads.
- **Time per update carried over.** The rule was faster than the strongest baseline in 21 of 24 regimes, slower in two and undecided in one. Against stock B2, or B1 in in09, it was faster in all 24.
- **Large books outside the development range** took 0.47 and 0.76 times as long as stock B2.

## What failed

- **p99.** Against the strongest baseline the rule was faster in 13 regimes and slower in 10. The worst are tiny2 at 1.69 times, in04 at 1.43 and takers1 at 1.41.
- **Two unsafe regimes.** The conservative answer never came into play there, because the rule looks at the size of the id table and both tables are small.
  - tiny2 holds one to a few orders that lie thousands of ticks apart. When the best price empties, the flat bitmap has to be scanned across that distance. A sorted price list was the best layout and as fast as B2.
  - in04 has about 970 orders spread over 65,536 ticks. The best of all layouts was no better than the answer, so the choice among layouts was right and B2 should have been the answer. Why B2 wins there is not known.
- **Better than before at p99** missed although all 12 ratios are below 1. They reach from 0.002 to 0.97, and this spread makes the interval over regimes wide. The protocol asked for the interval, so the verdict stands.
- **The limit on paged tables was too strict.** In in03, in06 and in12 a paged layout was the best at p99, by 14% to 81%. Development trusted paged tables only up to 0.5 MiB.

## What this means

For mean time the rule can be used on unfamiliar workloads. For p99 it cannot be trusted on thin books with distant prices. Seeds 401 to 403 and these regimes are now spent. A rule that also looks at the distance between occupied prices is a hypothesis, and testing it needs a new draw.

## Limits

Synthetic sessions on one processor. Explanations come from the profiles of the sessions, not from hardware counters.
