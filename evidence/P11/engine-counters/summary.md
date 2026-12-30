# engine-counters-20261230T082624Z

Events per message, medians over 10 blocks. CPU 0 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz. Workload `balanced`, 1,000,000 messages. User and kernel events from the first datagram to the last published view, switched on after the opening state is built and off before the final state is checked.

| Event | engine, 1 per datagram | engine, 16 per datagram | hand, 1 per datagram | hand, 16 per datagram |
|---|---:|---:|---:|---:|
| cycles | 339 | 248 | 385 | 299 |
| instructions | 818 | 458 | 850 | 466 |
| branches | 118 | 66.62 | 123 | 69.36 |
| branch-misses | 1.51 | 1.92 | 2.06 | 2.51 |
| task-clock | 0.0001 | 0.0001 | 0.0001 | 0.0001 |
| context-switches | 0.00 | 0.00 | 0.00 | 0.00 |
| cpu-migrations | 0.00 | 0.00 | 0.00 | 0.00 |
| page-faults | 0.00 | 0.00 | 0.00 | 0.00 |
| L1-dcache-loads | 223 | 119 | 233 | 121 |
| L1-dcache-load-misses | 7.42 | 7.05 | 7.95 | 7.49 |
| L1-icache-load-misses | 0.0374 | 0.0297 | 0.0363 | 0.0304 |
| iTLB-load-misses | 0.0002 | 0.0002 | 0.0003 | 0.0002 |
| LLC-loads | 0.99 | 0.95 | 1.20 | 1.21 |
| LLC-load-misses | 0.0319 | 0.0301 | 0.0176 | 0.0209 |
| dTLB-loads | 223 | 119 | 233 | 121 |
| dTLB-load-misses | 0.0017 | 0.0019 | 0.0023 | 0.0050 |

- Cycles with the engine's book over the hand-written one, 1 per datagram: 0.881 (0.873–0.890)
- Cycles with the engine's book over the hand-written one, 16 per datagram: 0.832 (0.813–0.850)
- Cycles with 16 messages per datagram over 1, engine book: 0.734 (0.723–0.745)
- Cycles with 16 messages per datagram over 1, hand book: 0.778 (0.766–0.789)

Counters show what happened together with a difference in time, not its cause. task-clock is in milliseconds.
