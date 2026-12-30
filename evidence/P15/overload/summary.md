# overload-20261230T050522Z

One engine on CPU 1 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. Capacity 9.01 M messages/s; between bursts 4.51 M/s arrive. Bursts last 2 ms. Every burst drained: MET.

| Arrival rate against capacity | Bursts | Never drained | Peak backlog, median / worst | Expected | Drain ms, median / worst | Expected | Longest wait ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| 2x, offered | 300 | 0 | 16,046 / 18,876 | 18,028 | 2.81 / 3.75 | 4.0 | 2.01 |
| 5x, offered | 75 | 0 | 70,176 / 72,802 | 72,113 | 12.26 / 13.68 | 16.0 | 7.47 |
| 10x, offered | 25 | 0 | 162,379 / 162,917 | 162,254 | 28.91 / 30.2 | 36.0 | 16.69 |
| 2x, simulated | 60 | 0 | 15,388 / 18,490 | 18,028 | 2.64 / 3.55 | 4.0 | 1.92 |
| 5x, simulated | 15 | 0 | 69,159 / 72,334 | 72,113 | 11.54 / 12.75 | 16.0 | 7.17 |
| 10x, simulated | 5 | 0 | 162,008 / 162,305 | 162,254 | 27.51 / 28.15 | 36.0 | 15.91 |
| 100x, simulated | 5 | 0 | 446,660 / 446,750 | 446,198 | 75.12 / 76.54 | 99.0 | 43.43 |

Simulated rows queue measured service times against the schedule by arithmetic; no message arrived at that rate. Median drain times differ from the offered ones by {'2x': 6.0, '5x': 5.9, '10x': 4.8} percent, so the 100x row is usable.

To empty the queue after 450,705 messages at 100x, the engine would need 303.5 M/s for a drain in 1 ms, 47.2 M/s for a drain in 10 ms, 9.0 M/s for a drain in 100 ms.

Not covered: bursts through the network path, where the socket buffer bounds the backlog and loses the rest; bf_soak covers loss under bursts.
