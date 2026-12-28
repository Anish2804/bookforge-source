# 7. Single-writer engine with lossy observers

Status: accepted

## Decision

1. Receive, decode, apply and publish run on one thread per partition. Capacity grows by adding partitions.
2. Strategies read a versioned latest value. Observers read samples from a bounded ring that drops when full.
3. The publication cell stores its payload as atomic words. A plain copy guarded by a version counter is a data race in C++, even when the result is discarded.
4. The AVX2 bitmap scan stays beside the benchmarks. The protocol states in advance what result would move it into the engine.

## Rejected

- **A queue between receiving and applying by default.** It adds a cache-line transfer and a second thread to every message. It is measured, so the choice can be revisited.
- **Locks around the book for readers.** A slow reader would delay the feed.
- **Unbounded observer queues.** They turn a stalled viewer into memory growth.

## What would reverse it

Receiving that takes longer than applying, or a single partition whose load exceeds one core.
