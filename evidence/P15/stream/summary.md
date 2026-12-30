# stream-20261230T005008Z

One engine on CPU 0 of a 11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz, governor powersave, mains power. Synthetic traces of 1M messages, one in memory at a time, every final book equal to the reference.

- W3, 10,000,000 messages per repetition: 12.90, 12.84, 12.82, 12.30, 10.43 M messages/s.
- W4, 100,000,000 messages: 12.27 M messages/s. The last lap took -0.33% against the first, MET. Per lap, ns per message: [81.84, 81.41, 81.49, 81.36, 81.53, 81.43, 81.46, 81.59, 81.59, 81.57].
- Changing session, with 50,000 opening orders: median 2.97 ms, longest 4.43 ms, 3.55% of W4. Not included in the rates.
- Allocations while messages were timed: 0.

At 6.41 M messages/s, half of the W3 rate, from scheduled arrival to published view, 20,000,000 observations, 2,000 beyond p99.99:

| ns | p50 | p95 | p99 | p99.9 | p99.99 | max |
|---|---:|---:|---:|---:|---:|---:|
| latency | 111 | 184 | 16,812 | 40,740 | 206,984 | 293,027 |
