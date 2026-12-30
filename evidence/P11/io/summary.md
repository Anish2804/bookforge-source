# io-20261230T042510Z

Synthetic workload `balanced`, seed 73, 2,000,000 messages per run, one per datagram, 12 blocks on a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power.

## Journal

**MET**: no append of the background journal may reach 1 ms. 1,000,000 inputs/s, a commit every 20,000. In µs, medians over blocks; the last column is the longest of all blocks. Both journals were identical on disk in every block.

| Time of | p50 | p95 | p99 | p99.9 | p99.99 | max | longest |
|---|---:|---:|---:|---:|---:|---:|---:|
| append, direct | 0.1 | 0.1 | 0.2 | 25.8 | 43.3 | 8,952.0 | 26,007.3 |
| append, background | 0.0 | 0.1 | 0.1 | 1.9 | 4.6 | 17.7 | 42.4 |
| commit, direct | 3,738.4 | 4,652.7 | 5,187.7 | 6,381.5 | 6,381.5 | 6,381.5 | 44,057.7 |
| asking for a commit, background | 1.4 | 2.5 | 4.4 | 6.6 | 6.6 | 6.6 | 7.5 |
| until that commit is durable | 5,539.9 | 12,407.2 | 14,522.6 | 14,522.6 | 14,522.6 | 14,522.6 | 33,129.1 |

## Receiving

**MISSED**: up to 32 datagrams per system call against one. Receive, apply and publish a backlog on loopback, ns per datagram.

| Backlog | One per call | Batch | Batch over single |
|---:|---:|---:|---:|
| 1 | 382.0 | 588.5 | 1.539 (1.530–1.548) |
| 32 | 338.1 | 302.8 | 0.898 (0.891–0.906) |
| 256 | 333.9 | 304.5 | 0.910 (0.905–0.914) |
