# 13. Every time value names its clock

Status: accepted

## Decision

1. Exchange time, receive time, virtual time and elapsed measurement time are different things. They are never subtracted from each other.
2. The engine reads no clock. Receive time is an argument, so a recorded session replays exactly.
3. Freshness uses the local monotonic clock. Skew between two inputs uses exchange time and assumes that both publishers share a clock. That assumption is part of the strategy's declaration.
4. Native timing uses the time-stamp counter with fences, converted at a rate measured against `CLOCK_MONOTONIC_RAW`. The cost of an empty measurement is reported, not subtracted.
5. Virtual time never appears as a latency. The page says so next to its playback controls.

## Rejected

- **Wall-clock time for ordering.** It can jump, and the sequence number already gives the order.
- **Comparing sequence numbers of two partitions.** They count different streams.
- **Subtracting timer cost.** Timer and measured code overlap in the processor, so a subtraction could report less than the truth.

## What would change this

Hardware receive timestamps with a synchronized clock would make one-way network latency measurable. This laptop has neither.
