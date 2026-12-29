# overload-20261229T010003Z

One engine on CPU 3 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. Capacity 7.42 M messages/s; between bursts 3.71 M/s arrive. Bursts last 2 ms. Every burst drained: MET.

| Arrival rate against capacity | Bursts | Never drained | Peak backlog, median / worst | Expected | Drain ms, median / worst | Expected | Longest wait ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| 2x, offered | 350 | 0 | 13,538 / 16,883 | 14,849 | 2.98 / 4.09 | 4.0 | 2.19 |
| 5x, offered | 100 | 0 | 58,094 / 61,355 | 59,397 | 12.89 / 15.53 | 16.0 | 8.13 |
| 10x, offered | 50 | 0 | 134,175 / 135,429 | 133,643 | 29.93 / 36.12 | 36.0 | 19.81 |
| 2x, simulated | 70 | 0 | 12,722 / 15,306 | 14,849 | 2.68 / 3.55 | 4.0 | 1.93 |
| 5x, simulated | 20 | 0 | 57,215 / 60,142 | 59,397 | 12.03 / 13.72 | 16.0 | 7.5 |
| 10x, simulated | 10 | 0 | 132,729 / 134,138 | 133,643 | 28.5 / 28.84 | 36.0 | 16.24 |
| 100x, simulated | 5 | 0 | 368,004 / 368,089 | 367,519 | 78.65 / 80.61 | 99.0 | 45.16 |

Simulated rows queue measured service times against the schedule by arithmetic; no message arrived at that rate. Median drain times differ from the offered ones by {'2x': 10.1, '5x': 6.7, '10x': 4.8} percent, so the 100x row is usable.

To empty the queue after 371,232 messages at 100x, the engine would need 250.0 M/s for a drain in 1 ms, 38.9 M/s for a drain in 10 ms, 7.4 M/s for a drain in 100 ms.

Not covered: bursts through the network path, where the socket buffer bounds the backlog and loses the rest; bf_soak covers loss under bursts.
