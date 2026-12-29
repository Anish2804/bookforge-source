# book-counters-20261229T160829Z

Events per mutation, medians over 10 blocks. CPU 0 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz. User and kernel cycles of the mutation loop only, switched on after the opening state is built and off before the final state is checked.

**balanced: MET** against a cycle ratio of 0.9.

## balanced

Cycles of L167 over B2: 0.648 (0.643–0.652)

| Event | B2 | L167 |
|---|---:|---:|
| cycles | 139 | 89.74 |
| instructions | 174 | 158 |
| branches | 25.15 | 19.94 |
| branch-misses | 1.73 | 1.20 |
| task-clock | 0.00 | 0.00 |
| context-switches | 0.00 | 0.00 |
| cpu-migrations | 0.00 | 0.00 |
| page-faults | 0.00 | 0.00 |
| L1-dcache-loads | 50.05 | 49.32 |
| L1-dcache-load-misses | 6.43 | 5.62 |
| LLC-loads | 1.08 | 0.61 |
| LLC-load-misses | 0.0073 | 0.0056 |
| dTLB-loads | 50.05 | 49.32 |
| dTLB-load-misses | 0.0024 | 0.0015 |

## sparse_ids

Cycles of L455 over B2: 0.849 (0.847–0.851)

| Event | B2 | L455 |
|---|---:|---:|
| cycles | 172 | 146 |
| instructions | 185 | 203 |
| branches | 27.06 | 25.08 |
| branch-misses | 2.57 | 2.53 |
| task-clock | 0.00 | 0.00 |
| context-switches | 0.00 | 0.00 |
| cpu-migrations | 0.00 | 0.00 |
| page-faults | 0.00 | 0.00 |
| L1-dcache-loads | 52.64 | 54.99 |
| L1-dcache-load-misses | 6.96 | 7.67 |
| LLC-loads | 0.94 | 0.84 |
| LLC-load-misses | 0.0071 | 0.0109 |
| dTLB-loads | 52.64 | 54.99 |
| dTLB-load-misses | 0.0027 | 0.0029 |

## narrow

Cycles of L167 over B2: 0.640 (0.630–0.650)

| Event | B2 | L167 |
|---|---:|---:|
| cycles | 129 | 81.65 |
| instructions | 170 | 155 |
| branches | 24.67 | 19.25 |
| branch-misses | 1.54 | 1.02 |
| task-clock | 0.00 | 0.00 |
| context-switches | 0.00 | 0.00 |
| cpu-migrations | 0.00 | 0.00 |
| page-faults | 0.00 | 0.00 |
| L1-dcache-loads | 49.13 | 48.80 |
| L1-dcache-load-misses | 5.01 | 4.13 |
| LLC-loads | 1.07 | 0.62 |
| LLC-load-misses | 0.0063 | 0.0049 |
| dTLB-loads | 49.14 | 48.80 |
| dTLB-load-misses | 0.0023 | 0.0013 |

## distant

Cycles of L239 over B2: 0.841 (0.836–0.847)

| Event | B2 | L239 |
|---|---:|---:|
| cycles | 150 | 126 |
| instructions | 173 | 225 |
| branches | 25.01 | 30.74 |
| branch-misses | 1.71 | 1.96 |
| task-clock | 0.00 | 0.00 |
| context-switches | 0.00 | 0.00 |
| cpu-migrations | 0.00 | 0.00 |
| page-faults | 0.00 | 0.00 |
| L1-dcache-loads | 49.74 | 67.62 |
| L1-dcache-load-misses | 5.40 | 5.94 |
| LLC-loads | 1.21 | 0.67 |
| LLC-load-misses | 0.0494 | 0.0055 |
| dTLB-loads | 49.74 | 67.62 |
| dTLB-load-misses | 0.0262 | 0.0017 |

## high_occupancy

Cycles of L167 over B2: 0.584 (0.578–0.589)

| Event | B2 | L167 |
|---|---:|---:|
| cycles | 158 | 91.95 |
| instructions | 180 | 157 |
| branches | 26.11 | 19.90 |
| branch-misses | 2.12 | 1.19 |
| task-clock | 0.00 | 0.00 |
| context-switches | 0.00 | 0.00 |
| cpu-migrations | 0.00 | 0.00 |
| page-faults | 0.00 | 0.00 |
| L1-dcache-loads | 51.22 | 49.29 |
| L1-dcache-load-misses | 6.84 | 5.66 |
| LLC-loads | 1.08 | 0.69 |
| LLC-load-misses | 0.0102 | 0.0067 |
| dTLB-loads | 51.22 | 49.29 |
| dTLB-load-misses | 0.0028 | 0.0014 |

## cancel_storm

Cycles of L023 over B2: 0.636 (0.627–0.645)

| Event | B2 | L023 |
|---|---:|---:|
| cycles | 120 | 76.79 |
| instructions | 165 | 149 |
| branches | 23.78 | 18.72 |
| branch-misses | 1.27 | 0.80 |
| task-clock | 0.00 | 0.00 |
| context-switches | 0.00 | 0.00 |
| cpu-migrations | 0.00 | 0.00 |
| page-faults | 0.00 | 0.00 |
| L1-dcache-loads | 47.79 | 48.53 |
| L1-dcache-load-misses | 6.77 | 5.89 |
| LLC-loads | 1.11 | 0.62 |
| LLC-load-misses | 0.0068 | 0.0054 |
| dTLB-loads | 47.79 | 48.53 |
| dTLB-load-misses | 0.0020 | 0.0012 |

Counters show what happened together with a difference in time, not its cause. task-clock is in milliseconds.
