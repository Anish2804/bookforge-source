# overload-20261229T071703Z

One engine on CPU 0 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. Capacity 7.45 M messages/s; between bursts 3.72 M/s arrive. Bursts last 2 ms. Every burst drained: MET.

| Arrival rate against capacity | Bursts | Never drained | Peak backlog, median / worst | Expected | Drain ms, median / worst | Expected | Longest wait ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| 2x, offered | 350 | 0 | 13,664 / 15,872 | 14,897 | 3.01 / 3.86 | 4.0 | 2.04 |
| 5x, offered | 100 | 0 | 58,363 / 61,584 | 59,588 | 12.88 / 16.51 | 16.0 | 8.84 |
| 10x, offered | 50 | 0 | 133,912 / 135,080 | 134,073 | 29.75 / 31.41 | 36.0 | 16.91 |
| 2x, simulated | 70 | 0 | 12,782 / 15,310 | 14,897 | 2.69 / 3.52 | 4.0 | 1.92 |
| 5x, simulated | 20 | 0 | 57,450 / 60,033 | 59,588 | 12.1 / 13.5 | 16.0 | 7.35 |
| 10x, simulated | 10 | 0 | 133,172 / 134,760 | 134,073 | 28.31 / 30.2 | 36.0 | 16.83 |
| 100x, simulated | 5 | 0 | 369,208 / 369,220 | 368,702 | 77.85 / 79.66 | 99.0 | 44.46 |

Simulated rows queue measured service times against the schedule by arithmetic; no message arrived at that rate. Median drain times differ from the offered ones by {'2x': 10.6, '5x': 6.1, '10x': 4.8} percent, so the 100x row is usable.

To empty the queue after 372,426 messages at 100x, the engine would need 250.8 M/s for a drain in 1 ms, 39.0 M/s for a drain in 10 ms, 7.4 M/s for a drain in 100 ms.

Not covered: bursts through the network path, where the socket buffer bounds the backlog and loses the rest; bf_soak covers loss under bursts.
