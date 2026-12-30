# stream-20261230T133441Z

One engine on CPU 1 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. Synthetic traces of 1M messages, one in memory at a time, every final book equal to the reference.

- W3, 10,000,000 messages per repetition: 13.01, 12.94, 12.34, 12.25, 12.78 M messages/s.
- W4, 100,000,000 messages: 12.75 M messages/s. The last lap took +1.14% against the first, MET. Per lap, ns per message: [78.01, 77.84, 78.11, 78.3, 78.35, 78.46, 78.62, 78.81, 78.72, 78.9].
- Changing session, with 50,000 opening orders: median 2.74 ms, longest 4.16 ms, 3.38% of W4. Not included in the rates.
- Allocations while messages were timed: 0.

At 6.39 M messages/s, half of the W3 rate, from scheduled arrival to published view, 20,000,000 observations, 2,000 beyond p99.99:

| ns | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| latency | 112 | 157 | 9,316 | 89,947 | 342,857 | 436,631 |
