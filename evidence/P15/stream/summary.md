# stream-20261229T071737Z

One engine on CPU 0 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. Synthetic traces of 1M messages, one in memory at a time, every final book equal to the reference.

- W3, 10,000,000 messages per repetition: 9.81, 9.81, 9.87, 9.86, 9.80 M messages/s.
- W4, 100,000,000 messages: 9.51 M messages/s. The last lap took +0.07% against the first, MET. Per lap, ns per message: [105.15, 105.09, 105.89, 104.97, 105.0, 105.08, 105.03, 105.08, 105.33, 105.22].
- Changing session, with 50,000 opening orders: median 3.88 ms, longest 9.85 ms, 3.63% of W4. Not included in the rates.
- Allocations while messages were timed: 0.

At 4.91 M messages/s, half of the W3 rate, from scheduled arrival to published view, 20,000,000 observations, 2,000 beyond p99.99:

| ns | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| latency | 131 | 177 | 4,676 | 157,460 | 315,767 | 454,190 |
