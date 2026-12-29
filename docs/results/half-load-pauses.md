# What makes the slowest 0.1% slow at half load

The engine matrix of 29 December 2026 reported p99.9 at 102 µs at half load. Single repetitions fell into two groups, near 15 and above 95 µs, with either book.

One-off experiments on the same day on the i5-1135G7, 4.45 M messages/s, one message per datagram, 1 M messages per run. A modified copy of the benchmark kept the times of every message. An empty loop recorded each hole above 40 µs together with the kernel's own counts for that thread and processor.

## Not the engine

- The work per message stays near 93 ns through the run. A pause is one hole of 100 to 240 µs. It falls inside a message or between two, and the messages that arrive meanwhile queue.
- The empty loop has the same holes.
- Processors stop at different times, so the chip as a whole does not stop.

## Three causes

| Cause | Evidence | Size |
|---|---|---|
| The desktop draws | A thread of the desktop's compositor with real-time priority takes the processor. While the terminal was animating, it ran in the median run 16 times and p99.9 was above 60 µs in 20 of 20 runs | up to about 240 µs |
| Kernel work | With a still screen the compositor's thread did not run, and holes remained. They belong to kernel workers of the `events` queues and to timer interrupts. Which driver asks for them was not found | about 113 and 210 µs |
| The start of each run | Caches are cold. In 24 of 24 runs with an animating terminal, 1,650 to 6,744 of the first 10,000 messages took more than 10 µs | up to about 30 µs |

Kernel work moves between processors. With a still screen, processor 3 had 19 of 40 runs above 60 µs and processor 0 had none of 20. Minutes later, taking turns, processor 3 had 2 of 24, processor 0 had 3, processor 1 had 5 and processor 2 had 14. The benchmark chooses its processor once, from a scan of 0.4 s, so the choice can be out of date before the campaign ends.

## What this means for the target

- 1,000 slow messages decide p99.9 in a run of 1 M. One pause or a cold start is enough, so this run length cannot separate a slow engine from a slow beginning.
- Without a long pause p99.9 was mostly between 7 and 35 µs. The target of 10 µs stays **missed**, and removing the pauses alone would not meet it.
- The published figure stays as measured.

## Consequences

- The next protocol, `configs/protocols/tail-v1.json`, was fixed before its first judged run. It has longer runs, reports the start apart from the rest, and charges every late message to a cause ([measuring](../engine.md#measuring)). Its first run gave 22.9 µs at p99.9: still missed, but stable between blocks ([results](../engine.md#results)).
- Naming the driver behind the kernel work needs tracing with root.
- Keeping other work off a processor needs a kernel boot option, a system change that was not made.
