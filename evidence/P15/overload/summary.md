# overload-20261229T115924Z

One engine on CPU 1 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. Capacity 7.47 M messages/s; between bursts 3.73 M/s arrive. Bursts last 2 ms. Every burst drained: MET.

| Arrival rate against capacity | Bursts | Never drained | Peak backlog, median / worst | Expected | Drain ms, median / worst | Expected | Longest wait ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| 2x, offered | 350 | 0 | 13,686 / 15,884 | 14,932 | 3.01 / 4.44 | 4.0 | 2.06 |
| 5x, offered | 100 | 0 | 58,548 / 62,251 | 59,728 | 12.98 / 16.39 | 16.0 | 8.56 |
| 10x, offered | 50 | 0 | 134,666 / 135,869 | 134,387 | 29.92 / 31.85 | 36.0 | 17.21 |
| 2x, simulated | 70 | 0 | 12,820 / 16,768 | 14,932 | 2.69 / 3.83 | 4.0 | 2.09 |
| 5x, simulated | 20 | 0 | 57,666 / 60,399 | 59,728 | 12.1 / 13.23 | 16.0 | 7.35 |
| 10x, simulated | 10 | 0 | 134,020 / 134,892 | 134,387 | 28.25 / 28.8 | 36.0 | 16.09 |
| 100x, simulated | 5 | 0 | 370,069 / 370,122 | 369,565 | 78.03 / 81.79 | 99.0 | 45.35 |

Simulated rows queue measured service times against the schedule by arithmetic; no message arrived at that rate. Median drain times differ from the offered ones by {'2x': 10.6, '5x': 6.8, '10x': 5.6} percent, so the 100x row is usable.

To empty the queue after 373,298 messages at 100x, the engine would need 251.4 M/s for a drain in 1 ms, 39.1 M/s for a drain in 10 ms, 7.4 M/s for a drain in 100 ms.

Not covered: bursts through the network path, where the socket buffer bounds the backlog and loses the rest; bf_soak covers loss under bursts.
