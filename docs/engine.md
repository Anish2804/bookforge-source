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
tools/bf bench tail
tools/bf bench io
```

The protocol is `configs/protocols/matrix-v2.json`. Results are in `evidence/P11/engine-matrix/summary.md`. `--resume` reuses groups that an interrupted run completed on the same source. Every timing command refuses to run on battery.

Arrivals follow a schedule that never waits for the engine, so queueing is part of every latency. A datagram is published once, after its last message.

`bench tail` has a protocol of its own, `configs/protocols/tail-v1.json`, fixed before its first judged run. Results are in `evidence/P11/tail/summary.md`. The limits are those of the matrix, but a run has 10 M messages instead of 1 M.

- The verdict uses every message, the cold start and all pauses included. The first 10,000 messages and the rest are also shown apart.
- Each message later than 10 µs is charged to one cause: the start, holes between messages, holes inside messages, or slow work. A hole is at least 5 µs without progress. Taking a hole away shortens a wait by at most its length, so a wait is charged to holes only if they are long enough to explain it.
- A hole inside a message could be the engine's own doing. A control therefore serves the same schedule with plain memory accesses and no engine, and shows the holes the machine makes by itself. It is a comparison and no lower bound.
- The report gives the time the scheduler kept the thread waiting. Interrupts do not appear there, only as holes.
- The quietest processor is chosen again before each of the 12 blocks.

`bench io` compares two ways of writing the journal and two ways of receiving. Its protocol is `configs/protocols/io-v1.json`, and [ADR 17](adr/0017-the-disk-gets-its-own-thread.md) holds the reasons.

### Over a real network

No physical network has been measured. Every UDP figure here is from loopback. This is how to measure one with two machines and a cable or switch between them:

1. On the second machine: `bf_reflect --listen SECOND:9001 --to FIRST:9002`. It returns every datagram.
2. On the first: `bf_enginebench TRACE udp --rate N --cpus 1,2 --via SECOND:9001 --listen FIRST:9002`.
3. Repeat with rising rates up to the first loss, then at half the highest rate without loss. Repeat that rate in several runs.
4. Run both programs on the first machine over loopback, with the same rate, for comparison.

One clock takes both times, so the machines need no common time. The latency covers both crossings, the reflector and the engine. Half of it is not a one-way latency: that needs synchronized clocks and time stamps from the network card. `lost` counts both directions. `kernel_drops`, printed by both programs, shows what the two sockets lost. The rest was lost in the cards, the drivers or on the way (`ethtool -S`). The datagrams are neither encrypted nor authenticated, so use a network of your own.

The two programs have been run together on loopback only.

## Results

The latest gate run on an i5-1135G7. The full tables are in the evidence.

| Target | Measured | |
|---|---|---|
| Datagram to view at half load: p50 0.5, p95 1.5, p99 3, p99.9 10 µs | 0.12, 0.15, 0.9, 102 µs | Missed at p99.9 |
| Loopback UDP p99 100 µs | 4.1 µs at 250,000 datagrams/s, none lost | Met |
| Two and four partitions: 1.6 and 2.5 times one | 1.84 and 2.79 | Met |
| Observer: at most +2% p99, +5% p99.9 | Sampling observer: p99 6.8 times higher at half load, interval 4.5 to 10.3. Playing page: 46.9 times, 37.2 to 59.1 | Missed |
| 128 bytes per live order | 126; the hand-written book needs 84 | Met |
| Journal drain 1.25 times 1 M messages/s | 2.02 in the worst run | Met |
| Idle below 2% of a core | 0.05%, without traffic | Met |

- The engine handles 8.9 M messages/s, one per datagram. It takes 8% less time per message than with the hand-written book. Sixteen messages per datagram raise the gain, because publishing then weighs less.
- **Tail at half load.** It varies between runs on this laptop, so one figure says little. Six gate runs on 28 and 29 December 2026 gave 1.1, 7.3, 1.9, 2.0, 0.4 and 0.9 µs at p99 and 19, 135, 17, 15, 13 and 102 µs at p99.9. The p99 limit was met in five of them, the p99.9 limit in none. In the sixth run single repetitions fell into two groups, near 15 and above 95 µs, with either book. The load table of the same run has 17 µs. The pauses come from other work on the processor, and the cold start of each run adds to them ([the pauses](results/half-load-pauses.md)). The sixth run is the first of the current build. The long stream of the hardening gate, at a higher rate, had 12, 4.7 and 11 µs at p99 in three runs.
- **Tail over long runs.** The tail protocol, run once on 29 December 2026 on a still machine, gives p50 113 ns, p99 1.2 µs, p99.9 22.9 µs over runs of 10 M messages. The target is **missed** here too, by a factor of about two. It adds to the matrix figure and does not replace it.
  - All 12 blocks lie between 19 and 26 µs. Without the first 10,000 messages p99.9 is 21.5 µs, so the cold start does not decide it.
  - Of the messages later than 10 µs, 91% waited for holes, 8% belong to the start and 1% to slow work.
  - The control, which contains no engine code, misses the limit as well, with 14.5 µs. At p99.9 the engine is not distinguishable from it (ratio 1.16, interval 0.73 to 1.85) nor from the hand-written book (0.94, 0.84 to 1.06). Two of the control's blocks, at 70 and 130 µs, make its interval wide.
  - This shows that the machine alone makes holes long enough to miss the limit. It does not show that every hole inside the engine's messages comes from the machine.
- **Long streams.** 10 M messages run at 9.8 M messages/s in the median repetition and 100 M at 9.4 M, with no slowdown between the first and the last tenth. This is one message per datagram without a timer around each, so it is faster than the capacity above. It was measured before link-time optimization and the smaller id table. See [hardening](hardening.md#beyond-capacity).
- **Observers.** Most of the effect comes from a second active core, not from the observer's work: a control thread that only wakes up raises p99 at half load 6.0 times (3.9 to 9.1). Against that control the sampling observer adds little of its own at p99: the ratio is 1.14 at p99 (1.01 to 1.28) and 1.23 at p99.9 (0.75 to 2.01). Running back to back, the ratio is 1.01 at p99 (1.01 to 1.02). See [the investigation](results/observer-investigation.md).
- **An open page.** Playing a recording in a browser beside the engine raises p99 from 0.3 to 16 µs at half load, and 1.60 times (1.56 to 1.63) back to back. Keeping the browser off the engine's physical core leaves most of it: 13 µs and 1.51 times. A still recovery screen costs at most a few percent back to back, 1.01 times (1.00 to 1.02). At half load the interval is too wide to tell, 1.2 times (0.9 to 1.6). An earlier run showed an effect there, so close the page for timing. The page raises p99 from 0.4 to 12 µs at half load, and 1.30 times (1.26 to 1.33) back to back, while it shows a running engine. See [the page beside the engine](results/page-observer.md).
- **Queue.** Handing datagrams over from another thread raises p99 from 0.9 to 26 µs at this load, so the engine receives and applies on one thread.
- **Journal.** Recording 1 M inputs/s, the longest of 24 million background appends took 0.14 ms, the longest direct one 20.8 ms. The limit of 1 ms was fixed before the run and is **met**. The price is durability: the time until a commit is safe rises from 3.9 to 5.4 ms in the median, 58 ms at worst, against 37 ms for the longest direct commit. A run has 100 commits, so the quantiles above p99 that the report lists for commits are simply its slowest one.
- **Batches.** Receiving, applying and publishing with up to 32 datagrams per system call costs 1.52 times as much with one datagram waiting, 0.90 times with 32 and 0.91 times with 256. The rule fixed in advance refuses that, so the engine receives one at a time. See [the run](../evidence/P11/io/summary.md).
- **AVX2.** The vector scan is 2.6% slower on the balanced workload and 4.7% slower on the distant one. It stays out of the engine.

## Limits

- Desktop activity shows in the tail. With a terminal redrawing during the measurement, p99 at half load was 25 to 60 µs; with the same machine left alone, 1.3 µs. Timing campaigns need an untouched machine.
- Hardware counters were read for the books alone ([counts](../evidence/P11/book-counters/summary.md)), not for the whole engine.
- The time-stamp counter is compared across cores. The processor declares it invariant, and the calibration checks its rate, not the offset between cores.
- Loopback UDP is not a network. It has no wire, card or driver.
- The UDP receiver polls and keeps one core busy. The idle figure belongs to the event-driven wait.
- One sender thread feeds the UDP test, and its own lateness is reported beside the latency.
