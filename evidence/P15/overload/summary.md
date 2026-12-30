# overload-20261230T004937Z

One engine on CPU 0 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. Capacity 8.96 M messages/s; between bursts 4.48 M/s arrive. Bursts last 2 ms. Every burst drained: MET.

| Arrival rate against capacity | Bursts | Never drained | Peak backlog, median / worst | Expected | Drain ms, median / worst | Expected | Longest wait ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| 2x, offered | 300 | 0 | 15,954 / 20,119 | 17,926 | 2.79 / 4.99 | 4.0 | 2.3 |
| 5x, offered | 75 | 0 | 69,883 / 73,070 | 71,704 | 12.4 / 14.92 | 16.0 | 8.19 |
| 10x, offered | 25 | 0 | 161,470 / 163,127 | 161,333 | 28.77 / 29.83 | 36.0 | 16.32 |
| 2x, simulated | 60 | 0 | 14,946 / 17,911 | 17,926 | 2.51 / 3.27 | 4.0 | 1.82 |
| 5x, simulated | 15 | 0 | 69,298 / 71,821 | 71,704 | 11.77 / 22.17 | 16.0 | 7.84 |
| 10x, simulated | 5 | 0 | 161,050 / 162,069 | 161,333 | 27.44 / 28.23 | 36.0 | 16.18 |
| 100x, simulated | 5 | 0 | 444,095 / 444,277 | 443,667 | 75.11 / 78.2 | 99.0 | 43.91 |

Simulated rows queue measured service times against the schedule by arithmetic; no message arrived at that rate. Median drain times differ from the offered ones by {'2x': 10.0, '5x': 5.1, '10x': 4.6} percent, so the 100x row is usable.

To empty the queue after 448,148 messages at 100x, the engine would need 301.8 M/s for a drain in 1 ms, 46.9 M/s for a drain in 10 ms, 8.9 M/s for a drain in 100 ms.

Not covered: bursts through the network path, where the socket buffer bounds the backlog and loses the rest; bf_soak covers loss under bursts.
