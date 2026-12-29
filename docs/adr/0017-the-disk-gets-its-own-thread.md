# 17. The disk gets its own thread, receiving does not get batches

Status: accepted. Both decisions rest on trials on a busy desktop. The judged run under `configs/protocols/io-v1.json` is still to come

## Decision

1. An engine that must not wait records through `BackgroundJournal`. The engine's thread copies each input into a ring, and one worker feeds the unchanged `JournalWriter`.
2. Durability is reported, not implied: a commit is requested, and `durable()` says what survives a crash.
3. The engine receives one datagram per system call. `recvmmsg` stays beside the benchmarks.

## Why

- A full segment costs four syncs inside `append`. An append took up to 41 ms because of them, and a feed at 1 M messages/s delivers 41,000 messages in that time.
- The worker uses the same writer, so the format, the crash guarantees and their tests carry over. The SIGKILL test runs against both.
- In the trials a batch call cost about half as much again when a single datagram was waiting, which is the normal case, and saved 6 to 10% on a backlog. On loopback up to 800,000 datagrams/s the engine never had two waiting.

## Rejected

- **Preparing the next segment in advance.** It removes two of the four syncs, and a commit would still wait.
- **io_uring.** It would replace the thread by a second way of writing the format. Containers often forbid it.
- **`sendmmsg`.** It saved about 3% of sending on loopback, where the cost lies in the path of each datagram.

## Limits

The worker needs a processor of its own to keep up, and a second active core raises the engine's own tail ([observers](../engine.md#results)). An input waits longer to be durable than with a direct commit. What a real network card gains from batches was not measured.

## What would change this

A network card and driver whose cost per call dominates, measured with `bf_reflect`.
