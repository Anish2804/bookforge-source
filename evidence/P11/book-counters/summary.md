# book-counters-20261230T082805Z

Events per mutation, medians over 10 blocks. CPU 3 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz. User and kernel cycles of the mutation loop only, switched on after the opening state is built and off before the final state is checked.

**balanced: MET** against a cycle ratio of 0.9.

## balanced

Cycles of L167 over B2: 0.651 (0.647–0.656)

| Event | B2 | L167 |
|---|---:|---:|
| cycles | 139 | 90.80 |
| instructions | 174 | 159 |
| branches | 25.15 | 19.93 |
| branch-misses | 1.74 | 1.20 |
| task-clock | 0.00 | 0.00 |
| context-switches | 0.00 | 0.00 |
| cpu-migrations | 0.00 | 0.00 |
| page-faults | 0.00 | 0.00 |
| L1-dcache-loads | 50.05 | 50.32 |
| L1-dcache-load-misses | 6.42 | 5.62 |
| LLC-loads | 1.08 | 0.61 |
| LLC-load-misses | 0.0072 | 0.0056 |
| dTLB-loads | 50.05 | 50.33 |
| dTLB-load-misses | 0.0024 | 0.0015 |

## sparse_ids

Cycles of L455 over B2: 0.841 (0.839–0.843)

| Event | B2 | L455 |
|---|---:|---:|
| cycles | 172 | 145 |
| instructions | 185 | 203 |
| branches | 27.07 | 25.08 |
| branch-misses | 2.60 | 2.53 |
| task-clock | 0.00 | 0.00 |
| context-switches | 0.00 | 0.00 |
| cpu-migrations | 0.00 | 0.00 |
| page-faults | 0.00 | 0.00 |
| L1-dcache-loads | 52.65 | 54.99 |
| L1-dcache-load-misses | 6.96 | 7.66 |
| LLC-loads | 0.94 | 0.84 |
| LLC-load-misses | 0.0083 | 0.0098 |
| dTLB-loads | 52.63 | 54.99 |
| dTLB-load-misses | 0.0028 | 0.0030 |

## narrow

Cycles of L167 over B2: 0.636 (0.634–0.639)

| Event | B2 | L167 |
|---|---:|---:|
| cycles | 130 | 82.40 |
| instructions | 170 | 156 |
| branches | 24.67 | 19.25 |
| branch-misses | 1.55 | 1.02 |
| task-clock | 0.00 | 0.00 |
| context-switches | 0.00 | 0.00 |
| cpu-migrations | 0.00 | 0.00 |
| page-faults | 0.00 | 0.00 |
| L1-dcache-loads | 49.14 | 49.79 |
| L1-dcache-load-misses | 4.99 | 4.14 |
| LLC-loads | 1.07 | 0.62 |
| LLC-load-misses | 0.0062 | 0.0049 |
| dTLB-loads | 49.14 | 49.79 |
| dTLB-load-misses | 0.0023 | 0.0014 |

## distant

Cycles of L239 over B2: 0.839 (0.830–0.849)

| Event | B2 | L239 |
|---|---:|---:|
| cycles | 150 | 126 |
| instructions | 173 | 226 |
| branches | 25.00 | 30.73 |
| branch-misses | 1.71 | 1.96 |
| task-clock | 0.00 | 0.00 |
| context-switches | 0.00 | 0.00 |
| cpu-migrations | 0.00 | 0.00 |
| page-faults | 0.00 | 0.00 |
| L1-dcache-loads | 49.74 | 68.62 |
| L1-dcache-load-misses | 5.39 | 6.00 |
| LLC-loads | 1.21 | 0.67 |
| LLC-load-misses | 0.0480 | 0.0067 |
| dTLB-loads | 49.74 | 68.62 |
| dTLB-load-misses | 0.0259 | 0.0017 |

## high_occupancy

Cycles of L167 over B2: 0.587 (0.585–0.589)

| Event | B2 | L167 |
|---|---:|---:|
| cycles | 158 | 92.89 |
| instructions | 180 | 158 |
| branches | 26.11 | 19.90 |
| branch-misses | 2.14 | 1.19 |
| task-clock | 0.00 | 0.00 |
| context-switches | 0.00 | 0.00 |
| cpu-migrations | 0.00 | 0.00 |
| page-faults | 0.00 | 0.00 |
| L1-dcache-loads | 51.22 | 50.29 |
| L1-dcache-load-misses | 6.83 | 5.66 |
| LLC-loads | 1.08 | 0.69 |
| LLC-load-misses | 0.0104 | 0.0069 |
| dTLB-loads | 51.22 | 50.29 |
| dTLB-load-misses | 0.0029 | 0.0015 |

## cancel_storm

Cycles of L023 over B2: 0.643 (0.640–0.645)

| Event | B2 | L023 |
|---|---:|---:|
| cycles | 121 | 77.58 |
| instructions | 165 | 150 |
| branches | 23.78 | 18.72 |
| branch-misses | 1.27 | 0.79 |
| task-clock | 0.00 | 0.00 |
| context-switches | 0.00 | 0.00 |
| cpu-migrations | 0.00 | 0.00 |
| page-faults | 0.00 | 0.00 |
| L1-dcache-loads | 47.79 | 49.53 |
| L1-dcache-load-misses | 6.76 | 5.89 |
| LLC-loads | 1.11 | 0.62 |
| LLC-load-misses | 0.0065 | 0.0054 |
| dTLB-loads | 47.79 | 49.53 |
| dTLB-load-misses | 0.0021 | 0.0010 |

Counters show what happened together with a difference in time, not its cause. task-clock is in milliseconds.
