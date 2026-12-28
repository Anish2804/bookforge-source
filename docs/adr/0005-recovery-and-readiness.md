# 5. Recovery is driven by evidence, readiness by declared inputs

Status: accepted

## Decision

1. **Time and packets are arguments.** The engine reads no clock and owns no socket. The same input gives the same transitions, so every fault can be replayed.
2. **READY is derived, never assigned by a recovery path.** One function compares what is known to exist with what has been applied. A late packet, a retransmission and a snapshot all go through it.
3. **Books freeze at the last verified message.** Two sets of books per partition are allocated at start. A rebuild cannot fail for lack of memory or expose a half-built book.
4. **History has its own coverage mark.** A valid book does not imply a valid rolling count.
5. **Decisions carry generations.** Comparing generations catches an input that failed and recovered between decision and use. Comparing states would not.

## Trade-offs

- Double the book memory. For the 100,000-order case that is preferred to rebuilding in place under suspension.
- Refusing replies to superseded attempts wastes some correct data. In exchange, no reply needs to be reasoned about after its request was abandoned.
- After a conflict the whole partition is rebuilt, even if only one instrument was affected, because the snapshot is the only trusted source for all of them at one boundary.

## Rejected

- **Trusting the first of two conflicting copies.** Arrival order says nothing about correctness.
- **Continuing instruments that look healthy during a hole.** The missing message may belong to them.
- **Reporting only the selective policy without a history check.** It is faster to resume and wrong.
