# Engine: threads, publication and measurement

One thread owns a partition: it merges lines, applies messages to the books and publishes. Nothing else writes that state.

```
datagram -> Partition (merge, apply, recover) -> Publisher -> latest view per instrument   (strategies)
                                                           -> bounded ring of samples      (observers)
```

| Piece | Guarantee |
|---|---|
| `SpscRing` | One producer, one consumer, fixed capacity. A full ring refuses, and the producer decides what that means |
| `Published` | Latest value. The writer never waits. A reader that overlaps a write gets nothing and retries |
| `Publisher` | One view per instrument after each input. A full observer ring drops the sample and counts it |
| `Partition::next_timer` | The first moment a timer would act, so an event loop can sleep until then |

Authoritative input is never dropped inside the process: a producer in front of the engine waits for a slot. Samples may be dropped, and each view carries a publication number, so a viewer can tell how much it missed.

## Book

The engine uses layout L167, which the frozen selection picked for the balanced workload under both objectives. It costs more memory than the hand-written book because its identifier table covers the whole identifier range.

## Measuring

```
tools/bf test concurrency
tools/bf bench matrix --profile native --resume
```

The protocol is `configs/protocols/matrix-v1.json`. Results are in `evidence/P11/engine-matrix/summary.md`. `--resume` reuses groups that an interrupted run completed on the same source. Every timing command refuses to run on battery.

Arrivals follow a schedule that never waits for the engine, so queueing is part of every latency. A datagram is published once, after its last message.

## Limits

- Hardware counters are blocked on this machine, so there are no cycle or cache-miss results.
- The time-stamp counter is compared across cores. The processor declares it invariant, and the calibration checks its rate, not the offset between cores.
- Loopback UDP is not a network. It has no wire, card or driver.
- The UDP receiver polls and keeps one core busy. The idle figure belongs to the event-driven wait.
- One sender thread feeds the UDP test, and its own lateness is reported beside the latency.
