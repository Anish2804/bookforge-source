# Interview guide

For the owner. The [handbook](../../PROJECT_DEEP_DIVE.md#l-interview-preparation) has scripts from 30 seconds to 10 minutes, questions with answers and debugging drills. This guide holds the short version and what release 0.2 added. Say only what you can explain without notes.

## 30 seconds

> An order book is the live list of buy and sell orders. BookForge does two things with it. It builds hundreds of memory layouts for the book, checks them all and picks a fast one for a workload. And when market data gets lost, it repairs the book and knows who may not act yet. It is C++23, the same code runs in the browser, and I publish the targets I missed.

## Two minutes on the page

1. **Overview.** Read one met and one missed row. "Each links to its file."
2. **Recovery.** Lose a message, watch the book stop, repair, continue. "A repaired book is not a repaired history."
3. **Memory.** Open one cache line. "This is what the processor moves at once."
4. **Evidence.** Show the intervals of the second layout rule. "Time per update carries over, the slowest 1% does not."

## Five minutes in the terminal

```
tools/bf test differential --seeds 100
tools/bf replay verify-seeks --count 1000
tools/bf test recovery
tools/bf docs verify
```

Say what each would show if it failed. Do not start a benchmark in front of others: the shared screen spoils the tail.

## Three stories worth telling

**The claim that was true only on a good day.** The journal's thread cut the longest wait from 26 to 0.04 ms. In a later gate the drain target failed, 0.48 instead of about 2. I ran the old build, the new build and plain writes in turn: all three slowed down alike once the drive had written a few gigabytes. Then I measured the wait in that state, 61 ms. The code was fine and my sentence was wrong. I corrected the page and left the target missed, although the next run passed.

**The rule that lost.** My first fallback for unknown workloads never beat the hand-written book. The second rule trusts a layout only near the limits where it was measured. I fixed the test before writing the rule and ran it once: all four targets for time met, one of four for p99.

**The observer.** Watching the engine raised its p99 many times over. A control thread that only wakes up did the same. So the cost is a second active core, not my observer.

## Questions about 0.2

| Question | Answer |
|---|---|
| Why is p99.9 missed? | On this laptop other work takes the processor for tens of microseconds. A control without engine code misses the limit too. That shows the machine alone is enough. It does not prove that my code never adds a pause |
| What would you try next? | Keep one processor free with a boot option, then measure the same protocol again |
| Why three bytes per id? | The table has one entry per possible id. A slot number fits in 24 bits, so a quarter of it was waste. The price is an unaligned load |
| Why does a store write four bytes, then? | A narrower store followed by a four-byte load of the same place cannot be forwarded and stalls. The fourth byte is written back unchanged |
| What happens when the journal's ring is full? | `append` waits and counts a stall. It may not drop, because replay needs every input. The feed then queues in the socket |
| When is an input safe? | When `durable()` covers it. Returning from `append` promises nothing |
| Why not receive in batches? | One waiting datagram is the usual case, and there a batch costs 1.54 times as much. The rule was fixed before the run |
| Why did the lead over the hand-written book shrink? | The changes both share, such as link-time optimization, helped the hand-written one more. Throughput rose from 7.4 to 9.0 M, the lead fell from 18% to 10% |
| 9 M or 32 M messages/s? | 32 M is the book alone. 9 M includes decoding, sequence checks and publishing |
| How do I know the numbers are yours? | Raw histograms are in the repository, and the audit recomputes the percentiles. It ran on my machine, so only a run on yours would settle it |
| Is it production ready? | It installs, backs up, restores and rolls back, and that is tested. Nobody else has operated it, and it has never seen a real feed |

## Do not say

- That it was used in trading or tested on real market data.
- "Zero bugs" or "always correct". Say what was checked.
- 9 M messages/s without "on one laptop core, synthetic data".
- "Audited", without adding "by the project itself".

## Your part

Interviewers may ask how you worked and which tools you used. Answer truthfully, and describe the decisions you can defend. Prepare the subsystems you would rather not be asked about first.
