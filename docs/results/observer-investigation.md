# Why an observer raised p99 at half load

The first engine matrix reported p99 4.4 times higher with an observer running. It compared an observer with an otherwise idle machine, so it could not separate the observer's work from the effect of a second active core.

## Interventions

30 randomized blocks at 3.75 M messages/s, one message per datagram, medians in ns. One-off experiment on 2026-12-28 with a modified benchmark driver; the thread-only case is now a permanent control (`--observer wake`).

| Beside the engine | p50 | p99 | p99 against nothing (95%) |
|---|---:|---:|---|
| Nothing | 136 | 1,714 | |
| Samples written, no second thread | 138 | 1,815 | 1.33 (0.67–2.65) |
| Thread waking every 100 ms | 136 | 1,991 | 1.55 (0.93–2.58) |
| Thread waking every 1 ms, no samples | 137 | 7,704 | 4.22 (2.53–7.04) |
| Thread waking every 1 ms, with samples | 138 | 7,380 | 5.03 (2.80–9.05) |
| Thread spinning, no samples | 138 | 8,039 | 4.74 (2.88–7.80) |
| Unrelated process waking every 1 ms | 137 | 7,995 | 7.47 (3.41–16.3) |

An unrelated process shares neither memory nor code with the engine and has the same effect. The ring and the publisher are not the main cause.

## Mechanism

A spinning loop without any book code, 12 blocks, medians:

| Other core | Pause per timer interrupt | Effective clock |
|---|---:|---:|
| Idle | 1.07 µs | 4.18 GHz |
| Waking every 1 ms | 1.54 µs | 4.13 GHz |
| Spinning | 1.23 µs | 4.12 GHz |

With another core active, timer interrupts on the engine's core last longer and its clock is slightly lower. Messages that arrive during a pause wait for it. This explains the direction of the effect but not all of its size: the pauses grow by about half a microsecond, p99 by about six. What else happens after a pause was not measured, because hardware counters are blocked.

## Confirmation under the protocol

The gate run with protocol v2 reproduced the main effect: the control alone raises p99 5.24 times (3.45–7.97), a sampling observer 6.60 times (3.86–11.3). Compared directly with the control, the sampling observer is inconclusive at p99, 1.26 (0.89–1.79), and higher at p99.9, 1.64 (1.05–2.56). That interval barely excludes no effect and is one of eight such comparisons, so it is a possible cost of the observer's own work, not an established one.

## Second run

The next gate run, on 29 December 2026, gave 3.96 (2.13–7.36) for the control and 3.88 (2.12–7.11) for the sampling observer against an idle machine. Against the control the sampling observer had 0.98 (0.87–1.11) at p99 and 0.93 (0.69–1.24) at p99.9, so the possible cost at p99.9 did not reappear.

## Ten gate runs

Sampling observer against the control at half load, p99.9, from 28 to 30 December: 1.64, 0.93, 1.00, 1.13, 0.77, 1.23, 1.15, 1.11, 1.23 and 1.45. The interval lies above one in the first run (1.05–2.56) and in the last (1.02–2.07), below one in none. A small cost of the observer's own work at p99.9 is therefore likely, and its size is not settled. At p99 the ten ratios lie between 0.92 and 1.26.

## Consequences

- The target compares with an idle machine and stays missed: with an observer running, updates really are slower on this laptop.
- The benchmark now also compares observers with the control, which shows what their own work costs.
- A core without timer interrupts would need a kernel boot option. That is a system change and was not made.
