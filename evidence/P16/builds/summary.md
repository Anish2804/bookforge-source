# builds-20261230T071854Z

Engine on CPU 3 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. Time per message in ns, and its paired ratio to the plain build with a 95% interval over 10 blocks.

| Build | balanced | distant | Code bytes | Clean build s |
|---|---:|---:|---:|---:|
| plain | 127.97 | 130.76 | 394,175 | 63.2 |
| release | 111.83, 0.8731 (0.8684–0.8777) | 115.03, 0.8771 (0.8723–0.882) | 270,474 | 68.9 |
| pgo | 101.16, 0.7891 (0.7844–0.7938) | 104.25, 0.7955 (0.7874–0.8036) | 273,204 | 72.1 |

Trained on the train split, judged on the validation split. Every variant passes the unit tests. Instruction cache pressure is not measured: hardware counters are blocked.
