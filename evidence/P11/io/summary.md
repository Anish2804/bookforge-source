# io-20261229T183223Z

Synthetic workload `balanced`, seed 73, 2,000,000 messages per run, one per datagram, 12 blocks on a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power.

## Journal

**MET**: no append of the background journal may reach 1 ms. 1,000,000 inputs/s, a commit every 20,000. In µs, medians over blocks; the last column is the longest of all blocks. Both journals were identical on disk in every block.

| Time of | p50 | p95 | p99 | p99.9 | p99.99 | max | longest |
|---|---:|---:|---:|---:|---:|---:|---:|
| append, direct | 0.1 | 0.1 | 0.2 | 25.6 | 43.2 | 8,886.2 | 20,788.1 |
| append, background | 0.0 | 0.1 | 0.1 | 1.7 | 4.4 | 17.2 | 142.1 |
| commit, direct | 3,860.3 | 4,645.9 | 5,126.8 | 12,477.1 | 12,477.1 | 12,477.1 | 36,794.2 |
| asking for a commit, background | 1.4 | 2.5 | 5.0 | 6.9 | 6.9 | 6.9 | 11.9 |
| until that commit is durable | 5,404.4 | 12,786.5 | 17,147.1 | 17,147.1 | 17,147.1 | 17,147.1 | 58,354.1 |

## Receiving

**MISSED**: up to 32 datagrams per system call against one. Receive, apply and publish a backlog on loopback, ns per datagram.

| Backlog | One per call | Batch | Batch over single |
|---:|---:|---:|---:|
| 1 | 383.5 | 588.5 | 1.525 (1.508–1.542) |
| 32 | 338.6 | 304.1 | 0.895 (0.879–0.911) |
| 256 | 338.7 | 309.5 | 0.914 (0.909–0.919) |
