# builds-20261229T102816Z

Engine on CPU 0 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. Time per message in ns, and its paired ratio to the release build with a 95% interval over 10 blocks.

| Build | balanced | distant | Code bytes | Clean build s |
|---|---:|---:|---:|---:|
| release | 134.79 | 138.04 | 316,417 | 49.7 |
| lto | 113.67, 0.849 (0.8323–0.866) | 116.61, 0.8456 (0.8395–0.8517) | 214,773 | 60.0 |
| pgo | 118.7, 0.8814 (0.8779–0.885) | 123.8, 0.899 (0.8842–0.914) | 327,324 | 58.0 |

Trained on the train split, judged on the validation split. Every variant passes the unit tests. Instruction cache pressure is not measured: hardware counters are blocked.
