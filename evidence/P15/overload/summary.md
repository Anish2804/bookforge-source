# overload-20261230T133410Z

One engine on CPU 1 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. Capacity 8.97 M messages/s; between bursts 4.48 M/s arrive. Bursts last 2 ms. Every burst drained: MET.

| Arrival rate against capacity | Bursts | Never drained | Peak backlog, median / worst | Expected | Drain ms, median / worst | Expected | Longest wait ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| 2x, offered | 300 | 0 | 16,582 / 19,027 | 17,936 | 3.06 / 3.96 | 4.0 | 2.07 |
| 5x, offered | 75 | 0 | 70,465 / 73,492 | 71,745 | 13.15 / 15.41 | 16.0 | 8.37 |
| 10x, offered | 25 | 0 | 162,131 / 162,986 | 161,425 | 30.54 / 31.4 | 36.0 | 17.06 |
| 2x, simulated | 60 | 0 | 15,598 / 18,546 | 17,936 | 2.76 / 3.68 | 4.0 | 1.97 |
| 5x, simulated | 15 | 0 | 69,354 / 72,529 | 71,745 | 12.24 / 13.52 | 16.0 | 7.43 |
| 10x, simulated | 5 | 0 | 161,745 / 162,433 | 161,425 | 28.98 / 30.45 | 36.0 | 16.78 |
| 100x, simulated | 5 | 0 | 444,468 / 444,586 | 443,919 | 79.05 / 80.09 | 99.0 | 44.26 |

Simulated rows queue measured service times against the schedule by arithmetic; no message arrived at that rate. Median drain times differ from the offered ones by {'2x': 9.8, '5x': 6.9, '10x': 5.1} percent, so the 100x row is usable.

To empty the queue after 448,403 messages at 100x, the engine would need 301.9 M/s for a drain in 1 ms, 47.0 M/s for a drain in 10 ms, 8.9 M/s for a drain in 100 ms.

Not covered: bursts through the network path, where the socket buffer bounds the backlog and loses the rest; bf_soak covers loss under bursts.
