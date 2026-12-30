# io-20261230T125413Z

Synthetic workload `balanced`, seed 73, 2,000,000 messages per run, one per datagram, 12 blocks on a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power.

## Journal

**MET**: no append of the background journal may reach 1 ms. 1,000,000 inputs/s, a commit every 20,000. In µs, medians over blocks; the last column is the longest of all blocks. Both journals were identical on disk in every block.

| Time of | p50 | p95 | p99 | p99.9 | p99.99 | max | longest |
|---|---:|---:|---:|---:|---:|---:|---:|
| append, direct | 0.1 | 0.1 | 0.2 | 25.6 | 40.7 | 8,827.9 | 27,031.2 |
| append, background | 0.0 | 0.1 | 0.1 | 1.4 | 4.3 | 17.1 | 143.3 |
| commit, direct | 3,785.8 | 4,632.4 | 4,998.1 | 11,388.5 | 11,388.5 | 11,388.5 | 42,223.3 |
| asking for a commit, background | 1.3 | 2.5 | 4.5 | 6.3 | 6.3 | 6.3 | 15.2 |
| until that commit is durable | 5,384.1 | 12,678.1 | 14,491.6 | 14,491.6 | 14,491.6 | 14,491.6 | 58,541.1 |

## Receiving

**MISSED**: up to 32 datagrams per system call against one. Receive, apply and publish a backlog on loopback, ns per datagram.

| Backlog | One per call | Batch | Batch over single |
|---:|---:|---:|---:|
| 1 | 387.4 | 589.0 | 1.514 (1.505–1.524) |
| 32 | 333.9 | 302.8 | 0.906 (0.901–0.912) |
| 256 | 337.0 | 307.2 | 0.914 (0.911–0.917) |
