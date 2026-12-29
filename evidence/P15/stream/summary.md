# stream-20261229T115958Z

One engine on CPU 1 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. Synthetic traces of 1M messages, one in memory at a time, every final book equal to the reference.

- W3, 10,000,000 messages per repetition: 9.47, 9.83, 9.82, 9.75, 9.27 M messages/s.
- W4, 100,000,000 messages: 9.38 M messages/s. The last lap took +0.01% against the first, MET. Per lap, ns per message: [106.52, 107.27, 106.45, 106.54, 106.5, 106.33, 106.47, 106.44, 106.77, 106.52].
- Changing session, with 50,000 opening orders: median 3.89 ms, longest 5.61 ms, 3.55% of W4. Not included in the rates.
- Allocations while messages were timed: 0.

At 4.88 M messages/s, half of the W3 rate, from scheduled arrival to published view, 20,000,000 observations, 2,000 beyond p99.99:

| ns | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| latency | 131 | 200 | 11,336 | 64,761 | 198,095 | 241,307 |
