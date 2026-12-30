# builds-20261230T154549Z

Engine on CPU 3 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. Time per message in ns, and its paired ratio to the plain build with a 95% interval over 10 blocks.

| Build | balanced | distant | Code bytes | Clean build s |
|---|---:|---:|---:|---:|
| plain | 127.65 | 130.57 | 399,334 | 52.8 |
| release | 112.96, 0.885 (0.8806–0.8894) | 115.36, 0.8833 (0.8795–0.8871) | 274,464 | 61.8 |
| pgo | 101.36, 0.7941 (0.7893–0.799) | 104.75, 0.8007 (0.7957–0.8057) | 275,487 | 64.9 |

Trained on the train split, judged on the validation split. Every variant passes the unit tests. Instruction cache pressure is not measured: hardware counters are blocked.
