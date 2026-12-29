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

The latest gate run on an i5-1135G7. The full tables are in the evidence.

| Target | Measured | |
|---|---|---|
| Datagram to view at half load: p50 0.5, p95 1.5, p99 3, p99.9 10 µs | 0.14, 0.18, 0.4, 13 µs | Missed at p99.9 |
| Loopback UDP p99 100 µs | 4.9 µs at 250,000 datagrams/s, none lost | Met |
| Two and four partitions: 1.6 and 2.5 times one | 1.83 and 2.87 | Met |
| Observer: at most +2% p99, +5% p99.9 | Sampling observer: p99 9.6 times higher at half load, interval 6.5 to 13.9. Playing page: 21.6 times, 13.4 to 34.9 | Missed |
| 128 bytes per live order | 147; the hand-written book needs 84 | Missed |
| Journal drain 1.25 times 1 M messages/s | 1.76 in the worst run | Met |
| Idle below 2% of a core | 0.05%, without traffic | Met |

- The engine handles 7.4 M messages/s, one per datagram. It takes 18% less time per message than with the hand-written book.
- **Tail at half load.** It varies between runs on this laptop, so one figure says little. Five gate runs on 28 and 29 December 2026 gave 1.1, 7.3, 1.9, 2.0 and 0.4 µs at p99 and 19, 135, 17, 15 and 13 µs at p99.9. The p99 limit was met in four of them, the p99.9 limit in none. The long stream of the hardening gate, at a higher rate, had 12, 4.7 and 11 µs at p99 in three runs.
- **Long streams.** 10 M messages run at 9.8 M messages/s in the median repetition and 100 M at 9.4 M, with no slowdown between the first and the last tenth. This is one message per datagram without a timer around each, so it is faster than the capacity above. See [hardening](hardening.md#beyond-capacity).
- **Observers.** Most of the effect comes from a second active core, not from the observer's work: a control thread that only wakes up raises p99 at half load 9.9 times (6.4 to 15.2). Against that control the sampling observer shows no effect of its own at p99: the ratio is 0.97 at p99 (0.84 to 1.12) and 0.77 at p99.9 (0.52 to 1.13). Running back to back, the ratio is 1.01 at p99 (1.00 to 1.02). See [the investigation](results/observer-investigation.md).
- **An open page.** Playing a recording in a browser beside the engine raises p99 from 1.5 to 24 µs at half load, and 1.63 times (1.59 to 1.67) back to back. Keeping the browser off the engine's physical core leaves most of it: 18 µs and 1.52 times. A still recovery screen costs nothing measurable back to back, 1.01 times (0.99 to 1.02), but 1.8 times (1.1 to 2.8) at half load, so close the page for timing. See [the page beside the engine](results/page-observer.md).
- **Queue.** Handing datagrams over from another thread raises p99 from 0.4 to 21 µs at this load, so the engine receives and applies on one thread.
- **AVX2.** The vector scan is 2.9% slower on the balanced workload and 3.7% slower on the distant one. It stays out of the engine.

## Limits

- Desktop activity shows in the tail. With a terminal redrawing during the measurement, p99 at half load was 25 to 60 µs; with the same machine left alone, 1.3 µs. Timing campaigns need an untouched machine.
- Hardware counters were read for the books alone ([counts](../evidence/P11/book-counters/summary.md)), not for the whole engine.
- The time-stamp counter is compared across cores. The processor declares it invariant, and the calibration checks its rate, not the offset between cores.
- Loopback UDP is not a network. It has no wire, card or driver.
- The UDP receiver polls and keeps one core busy. The idle figure belongs to the event-driven wait.
- One sender thread feeds the UDP test, and its own lateness is reported beside the latency.
