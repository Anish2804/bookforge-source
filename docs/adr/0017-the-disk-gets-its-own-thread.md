# 17. The disk gets its own thread, receiving does not get batches

Status: accepted. Judged once under `configs/protocols/io-v1.json` ([result](../../evidence/P11/io/summary.md))

## Decision

1. An engine that must not wait records through `BackgroundJournal`. The engine's thread copies each input into a ring, and one worker feeds the unchanged `JournalWriter`.
2. Durability is reported, not implied: a commit is requested, and `durable()` says what survives a crash.
3. The engine receives one datagram per system call. `recvmmsg` stays beside the benchmarks.

## Why

- A full segment costs four syncs inside `append`. In the judged run the longest of 24 million background appends took 0.04 ms, the longest direct one 26.0 ms. A feed at 1 M messages/s delivers 20,000 messages in 20 ms.
- The worker uses the same writer, so the format, the crash guarantees and their tests carry over. The SIGKILL test runs against both.
- Per datagram, batches cost 1.54 times as much with one datagram waiting, 0.90 times with 32 and 0.91 times with 256. One waiting is the normal case: on loopback up to 800,000 datagrams/s the engine never had two waiting.

## Rejected

- **Preparing the next segment in advance.** It removes two of the four syncs, and a commit would still wait.
- **io_uring.** It would replace the thread by a second way of writing the format. Containers often forbid it.
- **`sendmmsg`.** It saved about 3% of sending on loopback, where the cost lies in the path of each datagram.

## Limits

The ring hides the pauses of a drive, not a drive that is slower than the feed: once it is full, `append` waits ([a tired drive](../results/journal-drive.md)). The worker needs a processor of its own to keep up, and a second active core raises the engine's own tail ([observers](../engine.md#results)). The time until a commit is durable rises from 3.7 to 5.5 ms in the median, 33 ms at worst. What a real network card gains from batches was not measured.

## What would change this

A network card and driver whose cost per call dominates, measured with `bf_reflect`.
