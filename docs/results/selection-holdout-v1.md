# Frozen selection on held-out sessions

Selection `0ecc986acb4e` was frozen from validation evidence and committed (`059c7bb`) before any holdout data was read. It was evaluated once. Data: `evidence/P07/holdout.json`; rules: `configs/protocols/holdout-v1.json`.

**Setup.** Synthetic sessions, 500,000 updates each, two unseen seeds, 10 randomized paired trials per regime, one pinned core of an i5-1135G7. The opponent is chosen with hindsight on the holdout: the fastest of B0, B1 and six page and prefetch variants of the hand-tuned B2 that fits the same memory budget.

Ratios below 1 mean the selected layout took less time. Brackets are 95% intervals.

| Regime | Seen in validation | Time per update | p99 |
|---|---|---|---|
| balanced | yes | 0.738 (0.728–0.748) | 0.812 (0.736–0.895) |
| sparse_ids | yes | 0.935 (0.900–0.971) | 1.006 (0.976–1.037) |
| narrow | yes | 0.709 (0.693–0.726) | 0.817 (0.801–0.833) |
| distant, against B1 | yes | 0.329 (0.300–0.361) | 0.659 (0.608–0.714) |
| high_occupancy | yes | 0.702 (0.649–0.760) | 0.960 (0.773–1.192) |
| cancel_storm | yes | 0.671 (0.642–0.701) | 0.874 (0.692–1.104) |
| replace_heavy | no | 1.103 (0.988–1.231) | 1.455 (1.096–1.931) |
| execution_heavy | no | 1.106 (1.044–1.172) | 1.175 (0.874–1.580) |
| empty_transitions | no | 1.146 (1.130–1.163) | 1.144 (1.133–1.155) |
| large_working_set | no | 1.964 (1.874–2.058) | 1.367 (1.308–1.428) |

## What held

- For a known kind of workload, the choice transferred to new seeds. Time per update improved in all six regimes. p99 improved in three and was inconclusive in three.
- `distant` was declared in advance as the regime where layout choice should matter most. The improvement is large because B2 does not fit the 64 MiB budget there. Ignoring the budget, the selected layout takes 0.85 of B2's time, but its p99 pick is 1.12 times B2's p99.

## What failed

- **The fallback for unseen regimes lost to B2** in six of eight comparisons and was inconclusive in two. It never won.
- **The p99 target was missed**: within 5% of the best baseline in six of ten regimes.
- **Regret against an exhaustively measured set of eight layouts** had a median of 3.6% for time per update (target 5%, met) and 18.1% for p99 (missed). In unseen regimes regret reached 319%.

## Why the fallback failed

The rule ranked only layouts that were eligible in every validation regime. `sparse_ids` and `distant` have memory limits that exclude the direct ID table and full-range ladder, so the surviving list was led by compact hash-based designs. All 504 level-3 layouts were eligible in each of the four unseen regimes, so the restriction bought nothing there. The same rule picked a sorted price vector in the eight-layout subset, although a bitmap ladder was up to four times faster.

A better rule would condition on the session's declared constraints: rank layouts using only validation regimes in which they were eligible. That is a hypothesis. This holdout is spent, so testing it needs new seeds and a new frozen selection. The result above stays as recorded. The [test on new data](selection-generalization-v1.md) followed.

## Limits

Synthetic data on one laptop CPU. Hardware counters were blocked, so explanations based on cache behaviour are inferred.
