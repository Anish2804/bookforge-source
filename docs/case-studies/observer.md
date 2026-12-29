# Case study: the observer was not the cause

**Question.** Watching the engine made its slowest updates several times slower. Is the watching code at fault?

**Short answer.** No effect of the watching code itself is established. Any activity on a second processor core does the same.

## First result, first wrong idea

The first measurement compared "observer running" with "machine idle" and found p99 at half load 4.4 times higher. The obvious suspect was the ring that carries samples to the observer.

That test changed two things at once: the observer's work, and the fact that a second core was awake.

## Separating them

Seven conditions, 30 blocks in random order, 3.75 million messages per second. The telling ones:

| Beside the engine | p99 (ns) | Against nothing |
|---|---:|---|
| Nothing | 1,714 | |
| Samples written, nobody reads | 1,815 | 1.33 (0.67–2.65) |
| A thread that wakes each millisecond and does nothing | 7,704 | 4.22 (2.53–7.04) |
| The same thread reading samples | 7,380 | 5.03 (2.80–9.05) |
| An unrelated process waking each millisecond | 7,995 | 7.47 (3.41–16.3) |

An unrelated process shares no memory and no code with the engine and has the same effect. That clears the ring.

A loop without any book code showed part of the mechanism. With another core active, each timer interrupt on the engine's core lasted 1.54 instead of 1.07 µs and the clock ran about 1% slower. Messages that arrive during a pause have to queue. The pauses grew by half a microsecond and p99 by about six, so most of the size stays unexplained. Hardware counters could say more, and this machine blocks them.

## What changed

- The benchmark has a permanent control: a second thread that wakes and does nothing (commit `3cd92c1`).
- The target compares with an idle machine and is still **missed**. The control explains the miss. It does not remove it.
- One run suggested an extra cost at p99.9, 1.64 (1.05–2.56). It did not come back in later runs. It was one of eight comparisons, so one such result by chance is no surprise.

Current figures are in [the engine document](../engine.md#results), and the whole experiment in [the investigation](../results/observer-investigation.md).

```bash
tools/bf bench matrix --profile native --resume
```

## Next test

An isolated core without timer interrupts. It needs a kernel boot option, a system change that this project leaves to the owner.
