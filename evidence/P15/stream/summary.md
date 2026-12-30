# stream-20261230T050553Z

One engine on CPU 1 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. Synthetic traces of 1M messages, one in memory at a time, every final book equal to the reference.

- W3, 10,000,000 messages per repetition: 12.82, 12.93, 12.88, 12.94, 12.91 M messages/s.
- W4, 100,000,000 messages: 12.94 M messages/s. The last lap took -0.12% against the first, MET. Per lap, ns per message: [77.39, 77.51, 77.2, 77.24, 77.31, 77.27, 77.27, 77.22, 77.24, 77.3].
- Changing session, with 50,000 opening orders: median 2.75 ms, longest 4.28 ms, 3.46% of W4. Not included in the rates.
- Allocations while messages were timed: 0.

At 6.46 M messages/s, half of the W3 rate, from scheduled arrival to published view, 20,000,000 observations, 2,000 beyond p99.99:

| ns | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| latency | 113 | 181 | 34,391 | 4,673,015 | 5,187,724 | 5,280,307 |
