# 12. Measure every eligible layout, use the cost model only to explain

Status: accepted

## Decision

1. The race screens every eligible layout once. The space is small enough: at most 504 layouts, a few minutes per campaign.
2. The cost model is a non-negative sum of operation counts times memory latencies measured on this machine. It is fitted on training data and its predictions are reported beside the measurements. It selects nothing.
3. Promotion keeps one challenger from a family that would otherwise disappear, because one noisy screening round could drop a future winner.
4. Ties go to the smaller book.

## Evidence

The model orders layouts well in five of six regimes (rank correlation 0.83 to 0.93) and poorly in `distant` (0.53). Its first choice was 4% to 7% slower than the measured winner. `evidence/P06/race.json` has both.

## Rejected

- **Trusting the model.** Cache misses, branches and transfers overlap in time, so a sum of costs is a heuristic.
- **Bayesian optimization.** It pays off when a space is too large to screen. Here it would save minutes and lose the exact regret.

## What would change this

A search space that takes hours to screen, for example sizes and prefetch distances as free parameters.
