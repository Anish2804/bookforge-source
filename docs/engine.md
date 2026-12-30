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
| Datagram to view at half load: p50 0.5, p95 1.5, p99 3, p99.9 10 µs | 0.12, 0.15, 0.7, 15 µs | Missed at p99.9 |
| Loopback UDP p99 100 µs | 4.8 µs at 250,000 datagrams/s, none lost | Met |
| Two and four partitions: 1.6 and 2.5 times one | 1.84 and 2.77 | Met |
| Observer: at most +2% p99, +5% p99.9 | Sampling observer: p99 15.0 times higher at half load, interval 11.9 to 19.0. Playing page: 48.0 times, 20.0 to 115.2 | Missed |
| 128 bytes per live order | 126; the hand-written book needs 84 | Met |
| Journal drain 1.25 times 1 M messages/s | 2.02 in the worst run | Missed: 0.48 on a tired drive |
| Idle below 2% of a core | 0.05%, without traffic | Met |

- The engine handles 8.9 M messages/s, one per datagram. It takes 10% less time per message than with the hand-written book. Sixteen messages per datagram raise the gain, because publishing then weighs less.
- **Tail at half load.** It varies between runs on this laptop, so one figure says little. Ten gate runs from 28 to 30 December 2026 gave 1.1, 7.3, 1.9, 2.0, 0.4, 0.9, 1.0, 0.6, 0.4 and 0.7 µs at p99 and 19, 135, 17, 15, 13, 102, 14, 13, 14 and 15 µs at p99.9. The p99 limit was met in nine of them, the p99.9 limit in none. In the sixth run single repetitions fell into two groups, near 15 and above 95 µs, with either book. The load table of the same run has 17 µs. The pauses come from other work on the processor, and the cold start of each run adds to them ([the pauses](results/half-load-pauses.md)). The sixth run is the first of the current build. The long stream of the hardening gate, at a higher rate, had 12, 4.7, 11, 17, 34, 16 and 9.3 µs at p99 in seven runs.
- **Tail over long runs.** The tail protocol, judged on 29 December 2026 and repeated by four gates on 30 December, gives in the last run p50 115 ns, p99 0.8 µs, p99.9 25.7 µs over runs of 10 M messages. The four runs before gave 1.2, 5.8, 0.4 and 0.8 µs at p99 and 22.9, 23.8, 23.7 and 24.7 µs at p99.9. The target is **missed** here too: p99.9 is above its limit by a factor of about two in all five, p99 in the second. It adds to the matrix figure and does not replace it.
  - In the first run all 12 blocks lie between 19 and 26 µs. Three blocks of the later two runs have 1.0 to 4.0 ms. The hand-written book and the control had such blocks as well, up to 4.0 and 4.2 ms.
  - Without the first 10,000 messages p99.9 is 21.5, 23.4 and 21.8 µs, so the cold start does not decide it. Of the messages later than 10 µs, 91 to 96% waited for holes.
  - The control, which contains no engine code, misses the limit as well, with 14.5, 17.1 and 14.3 µs. At p99.9 the engine is not distinguishable from it (first run: ratio 1.16, interval 0.73 to 1.85) nor from the hand-written book (0.94, 0.84 to 1.06). The slow blocks of the later runs leave their intervals too wide to say anything.
  - This shows that the machine alone makes holes long enough to miss the limit. It does not show that every hole inside the engine's messages comes from the machine.
- **Long streams.** 10 M messages run at 12.9 M messages/s in the median repetition and 100 M at 12.8 M, with no slowdown between the first and the last tenth. This is one message per datagram without a timer around each, so it is faster than the capacity above. An earlier run, before link-time optimization and the smaller id table, had 9.8 and 9.4 M. See [hardening](hardening.md#beyond-capacity).
- **Observers.** Most of the effect comes from a second active core, not from the observer's work: a control thread that only wakes up raises p99 at half load 13.6 times (11.0 to 16.7). Against that control the sampling observer adds little of its own at p99: the ratio is 1.10 at p99 (0.96 to 1.27) and 1.45 at p99.9 (1.02 to 2.07). A cost at p99.9 is possible: that ratio was above one in seven of ten gate runs, with an interval clear of one in two. Running back to back, the ratio is 1.01 at p99 (0.98 to 1.03). See [the investigation](results/observer-investigation.md).
- **An open page.** Playing a recording in a browser beside the engine raises p99 from 0.3 to 20 µs at half load, and 1.72 times (1.66 to 1.79) back to back. Keeping the browser off the engine's physical core leaves most of it: 13 µs and 1.53 times. A still recovery screen costs at most a few percent back to back, 1.01 times (1.00 to 1.03). At half load the interval is too wide to tell, 1.7 times (0.6 to 4.7). An earlier run showed an effect there, so close the page for timing. The page raises p99 from 0.3 to 12 µs at half load, and 1.30 times (1.27 to 1.34) back to back, while it shows a running engine. See [the page beside the engine](results/page-observer.md).
- **Queue.** Handing datagrams over from another thread raises p99 from 0.7 to 17 µs at this load, so the engine receives and applies on one thread.
- **Journal.** Recording 1 M inputs/s, in the last gate run the longest of 24 million background appends took 0.14 ms, the longest direct one 27.0 ms. The limit of 1 ms was fixed before the first run and is **missed**. It holds on a drive that keeps up. After a few gigabytes of steady writing this one does not, and appends then wait up to 62 ms. The drain target is **missed** for the same reason, with 0.48 times 1 M messages/s in one gate run ([a tired drive](results/journal-drive.md)). The price is durability: the time until a commit is safe rises from 3.8 to 5.4 ms in the median, 59 ms at worst, against 42 ms for the longest direct commit. A run has 100 commits, so the quantiles above p99 that the report lists for commits are simply its slowest one.
- **What the processor does.** One message takes 339 cycles and 818 instructions from datagram to published view, against 385 and 850 with the hand-written book: 0.88 times the cycles (0.87 to 0.89). With 16 messages per datagram it takes 248 cycles, so a datagram and a view of its own cost a message about 90. Of the misses only the branches stand out, 1.5 per message. Instruction fetches miss 0.04 times and the last cache level 0.03 times per message, so neither the size of the code nor main memory limits this workload. Counts of one closed loop without clocks, not of the tail ([counts](../evidence/P11/engine-counters/summary.md)).
- **Batches.** Receiving, applying and publishing with up to 32 datagrams per system call costs 1.51 times as much with one datagram waiting, 0.91 times with 32 and 0.91 times with 256. The rule fixed in advance refuses that, so the engine receives one at a time. See [the run](../evidence/P11/io/summary.md).
- **AVX2.** The vector scan is 2.1% slower on the balanced workload and 2.7% slower on the distant one. It stays out of the engine.

## Limits

- Desktop activity shows in the tail. With a terminal redrawing during the measurement, p99 at half load was 25 to 60 µs; with the same machine left alone, 1.3 µs. Timing campaigns need an untouched machine.
- The time-stamp counter is compared across cores. The processor declares it invariant, and the calibration checks its rate, not the offset between cores.
- Loopback UDP is not a network. It has no wire, card or driver.
- The UDP receiver polls and keeps one core busy. The idle figure belongs to the event-driven wait.
- One sender thread feeds the UDP test, and its own lateness is reported beside the latency.
