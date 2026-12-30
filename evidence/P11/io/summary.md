# io-20261230T000837Z

Synthetic workload `balanced`, seed 73, 2,000,000 messages per run, one per datagram, 12 blocks on a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power.

## Journal

**MET**: no append of the background journal may reach 1 ms. 1,000,000 inputs/s, a commit every 20,000. In µs, medians over blocks; the last column is the longest of all blocks. Both journals were identical on disk in every block.

| Time of | p50 | p95 | p99 | p99.9 | p99.99 | max | longest |
|---|---:|---:|---:|---:|---:|---:|---:|
| append, direct | 0.1 | 0.1 | 0.2 | 25.2 | 39.4 | 8,972.3 | 9,672.5 |
| append, background | 0.0 | 0.1 | 0.1 | 1.9 | 4.8 | 21.1 | 142.0 |
| commit, direct | 3,921.3 | 4,503.7 | 5,065.8 | 10,526.1 | 10,526.1 | 10,526.1 | 16,581.8 |
| asking for a commit, background | 1.4 | 2.7 | 4.4 | 6.2 | 6.2 | 6.2 | 9.2 |
| until that commit is durable | 5,533.1 | 12,759.4 | 16,827.6 | 16,827.6 | 16,827.6 | 16,827.6 | 24,935.1 |

## Receiving

**MISSED**: up to 32 datagrams per system call against one. Receive, apply and publish a backlog on loopback, ns per datagram.

| Backlog | One per call | Batch | Batch over single |
|---:|---:|---:|---:|
| 1 | 391.0 | 597.8 | 1.531 (1.518–1.544) |
| 32 | 339.4 | 309.4 | 0.908 (0.901–0.916) |
| 256 | 339.6 | 312.2 | 0.919 (0.914–0.924) |
