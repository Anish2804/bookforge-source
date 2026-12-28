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

The protocol is `configs/protocols/matrix-v2.json`. Results are in `evidence/P11/engine-matrix/summary.md`. `--resume` reuses groups that an interrupted run completed on the same source. Every timing command refuses to run on battery.

Arrivals follow a schedule that never waits for the engine, so queueing is part of every latency. A datagram is published once, after its last message.

## Results

One run of the protocol on an i5-1135G7. The full tables are in the evidence.

| Target | Measured | |
|---|---|---|
| Datagram to view at half load: p50 0.5, p95 1.5, p99 3, p99.9 10 µs | 0.14, 0.19, 1.1, 19 µs | Missed at p99.9 |
| Loopback UDP p99 100 µs | 4.7 µs at 250,000 datagrams/s, none lost | Met |
| Two and four partitions: 1.6 and 2.5 times one | 1.82 and 2.84 | Met |
| Observer: at most +2% p99, +5% p99.9 | p99 6.6 times higher at half load, interval 3.9 to 11.3 | Missed |
| 128 bytes per live order | 147; the hand-written book needs 84 | Missed |
| Journal drain 1.25 times 1 M messages/s | 1.63 in the worst run | Met |
| Idle below 2% of a core | 0.05%, without traffic | Met |

- The engine handles 7.5 M messages/s, one per datagram. It takes 18% less time per message than with the hand-written book.
- **Observers.** Most of the effect comes from a second active core, not from the observer's work: a control thread that only wakes up raises p99 at half load 5.2 times (3.4 to 8.0). Against that control a sampling observer adds 26% at p99, which is inconclusive (-11% to +79%), and 64% at p99.9 (5% to 156%), so a cost of its own cannot be excluded. Running back to back, the difference from the control is at most 3% at both. See [the investigation](results/observer-investigation.md).
- **Queue.** Handing datagrams over from another thread raises p99 from 1.1 to 24 µs at this load, so the engine receives and applies on one thread.
- **AVX2.** The vector scan is 2.0% slower on the balanced workload and 1.3% slower on the distant one. It stays out of the engine.

## Limits

- Hardware counters are blocked on this machine, so there are no cycle or cache-miss results.
- The time-stamp counter is compared across cores. The processor declares it invariant, and the calibration checks its rate, not the offset between cores.
- Loopback UDP is not a network. It has no wire, card or driver.
- The UDP receiver polls and keeps one core busy. The idle figure belongs to the event-driven wait.
- One sender thread feeds the UDP test, and its own lateness is reported beside the latency.
