# Case study: a layout search that won at home and lost away

**Question.** Can a program pick a better order-book memory layout than a good hand-written one, and does the choice survive data it has not seen?

**Short answer.** For known kinds of workload, yes. For new kinds, the fallback rule lost to the hand-written book.

## Hypotheses

1. No layout is best everywhere. The best one depends on how far prices spread, how sparse order IDs are and how much memory is allowed.
2. A cheap race over all layouts finds a near-best one without measuring each at full length.
3. The winners on validation data also win on new sessions.

## Method

- 864 combinations of seven design choices. 108 cannot be correct and are rejected, which leaves 756: 504 that can answer queue-position queries and 252 that only keep totals.
- Three disjoint sets of synthetic sessions. Four kinds of workload appear only in the last one.
- Screen every eligible layout, promote the best third, then five paired blocks for the finalists.
- Freeze the selection in a commit, then evaluate once. The program refuses a second evaluation of a changed selection.
- The opponent is picked with hindsight: the fastest baseline within the same memory budget, including six tuned variants of the hand-written bitmap ladder.

## Result

| Kind of workload | Time per update against the best baseline |
|---|---|
| Six kinds seen in validation | 0.33 to 0.94, better in all six |
| Four kinds never seen | 1.10 to 1.96, never better |

The full table with intervals is in [the holdout report](../results/selection-holdout-v1.md).

Hypotheses 1 and 2 held. Hypothesis 3 held only for known kinds.

## The failed assumption

The fallback rule ranked only layouts that were allowed in **every** validation workload. Two of those had tight memory limits, which removed the direct ID table and the full price ladder. The rule therefore recommended compact, hash-based designs even where memory was plentiful.

The rule looked cautious. It was cautious about the wrong thing: memory, when the new workloads were limited by speed.

## Two mistakes on the way

- **An unfair comparison.** An early race showed a layout at 0.63 times the baseline. The prefetch hints ran outside the timer, and the baseline had none. The race was stopped, the hints moved inside the timed part and the baseline got the same options (commit `8214d08`).
- **A noisy core.** p99 at 25% load was worse than at 50%. The pinned core was losing 7% of its time to interrupts. The protocol now picks the quietest core with a loop that contains no book code. See [ADR 3](../adr/0003-measurement-rules.md).

## Raw files

`evidence/P05/registry.json`, `evidence/P06/race.json`, `evidence/P07/frozen.json`, `evidence/P07/holdout.json`. The selection was frozen in commit `059c7bb` and evaluated in commit `a0cebff`.

```bash
tools/bf forge enumerate --all
tools/bf forge race --split validation --resume
tools/bf forge evaluate --split holdout   # confirms the recorded evaluation, never repeats it
```

## The next test

A second rule orders layouts by their measured time against the hand-written book, wherever each could run, and takes the memory limit of the new session as an input. It was frozen before 24 new test workloads were generated.

It repaired this failure and won 21 of 24 on time per update. At p99 it lost 10 and missed three of four targets. [The full result](../results/selection-generalization-v1.md)
