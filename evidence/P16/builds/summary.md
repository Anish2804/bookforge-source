# builds-20261229T155105Z

Engine on CPU 0 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. Time per message in ns, and its paired ratio to the plain build with a 95% interval over 10 blocks.

| Build | balanced | distant | Code bytes | Clean build s |
|---|---:|---:|---:|---:|
| plain | 128.2 | 131.33 | 331,149 | 62.1 |
| release | 111.44, 0.8712 (0.8654–0.8771) | 115.74, 0.8809 (0.872–0.89) | 219,608 | 67.8 |
| pgo | 101.85, 0.7958 (0.7898–0.8018) | 104.43, 0.7996 (0.7893–0.8099) | 224,936 | 70.2 |

Trained on the train split, judged on the validation split. Every variant passes the unit tests. Instruction cache pressure is not measured: hardware counters are blocked.
