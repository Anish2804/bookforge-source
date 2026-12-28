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
| Datagram to view at half load: p50 0.5, p95 1.5, p99 3, p99.9 10 µs | 0.14, 0.21, 7.3, 135 µs | Missed at p99 and p99.9 |
| Loopback UDP p99 100 µs | 4.7 µs at 250,000 datagrams/s, none lost | Met |
| Two and four partitions: 1.6 and 2.5 times one | 1.82 and 2.82 | Met |
| Observer: at most +2% p99, +5% p99.9 | Sampling observer: p99 3.9 times higher at half load, interval 2.1 to 7.1. Playing page: 19.6 times, 12.3 to 31.3 | Missed |
| 128 bytes per live order | 147; the hand-written book needs 84 | Missed |
| Journal drain 1.25 times 1 M messages/s | 1.74 in the worst run | Met |
| Idle below 2% of a core | 0.05%, without traffic | Met |

- The engine handles 7.5 M messages/s, one per datagram. It takes 17% less time per message than with the hand-written book.
- **Tail at half load.** It varies between runs on this laptop, so one figure says little. The previous run gave 1.1 µs at p99 and 19 µs at p99.9, and met the p99 limit. In this run, 30 later blocks of the same configuration had a median p99 of about 1.1 µs, single blocks from 0.3 to 801 µs. p99.9 missed its limit in both runs.
- **Observers.** Most of the effect comes from a second active core, not from the observer's work: a control thread that only wakes up raises p99 at half load 4.0 times (2.1 to 7.4). Against that control a sampling observer differs by -2% at p99 (-13% to +11%) and -7% at p99.9 (-31% to +24%). Running back to back, the difference is at most 1.5% at both. See [the investigation](results/observer-investigation.md).
- **An open page.** Playing a recording in a browser beside the engine raises p99 from 1.2 to 32 µs at half load, and by 75% (69% to 81%) back to back. Keeping the browser off the engine's physical core leaves most of it: 18 µs and 60%. A still page shows no established effect. See [the page beside the engine](results/page-observer.md).
- **Queue.** Handing datagrams over from another thread raises p99 from 7.3 to 25 µs at this load, so the engine receives and applies on one thread.
- **AVX2.** The vector scan is 4.0% slower on the balanced workload and 2.6% slower on the distant one. It stays out of the engine.

## Limits

- Desktop activity shows in the tail. With a terminal redrawing during the measurement, p99 at half load was 25 to 60 µs; with the same machine left alone, 1.3 µs. Timing campaigns need an untouched machine.
- Hardware counters are blocked on this machine, so there are no cycle or cache-miss results.
- The time-stamp counter is compared across cores. The processor declares it invariant, and the calibration checks its rate, not the offset between cores.
- Loopback UDP is not a network. It has no wire, card or driver.
- The UDP receiver polls and keeps one core busy. The idle figure belongs to the event-driven wait.
- One sender thread feeds the UDP test, and its own lateness is reported beside the latency.
