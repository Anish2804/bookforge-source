# builds-20261229T140845Z

Engine on CPU 1 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. Time per message in ns, and its paired ratio to the release build with a 95% interval over 10 blocks.

| Build | balanced | distant | Code bytes | Clean build s |
|---|---:|---:|---:|---:|
| release | 134.0 | 138.02 | 316,417 | 50.6 |
| lto | 112.39, 0.8369 (0.8314–0.8425) | 115.95, 0.845 (0.8398–0.8503) | 214,773 | 60.7 |
| pgo | 118.51, 0.882 (0.8786–0.8855) | 121.9, 0.8862 (0.8831–0.8893) | 327,260 | 58.4 |

Trained on the train split, judged on the validation split. Every variant passes the unit tests. Instruction cache pressure is not measured: hardware counters are blocked.
