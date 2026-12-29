# stream-20261229T010038Z

One engine on CPU 3 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. Synthetic traces of 1M messages, one in memory at a time, every final book equal to the reference.

- W3, 10,000,000 messages per repetition: 9.51, 9.72, 9.77, 9.61, 9.78 M messages/s.
- W4, 100,000,000 messages: 9.82 M messages/s. The last lap took -0.23% against the first, MET. Per lap, ns per message: [101.75, 101.61, 102.28, 101.62, 101.65, 101.93, 101.58, 102.69, 101.53, 101.52].
- Changing session, with 50,000 opening orders: median 3.78 ms, longest 5.45 ms, 3.61% of W4. Not included in the rates.
- Allocations while messages were timed: 0.

At 4.86 M messages/s, half of the W3 rate, from scheduled arrival to published view, 20,000,000 observations, 2,000 beyond p99.99:

| ns | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| latency | 133 | 208 | 12,328 | 36,190 | 172,698 | 244,151 |
