# Recovery and readiness

A partition is one sequenced stream that may carry several instruments. A missing message has an unknown instrument, so a hole makes the whole partition uncertain.

## States

| State | Meaning | Leaves when |
|---|---|---|
| COLD | Nothing received | First valid frame |
| WARMING | Session known, completeness not | Everything announced is applied, or a hole appears |
| READY | Every message known to exist is applied | Any doubt |
| SUSPECT | Hole, silence or unknown session | The other line fills the hole, or the wait (500 µs) ends |
| REPAIRING | Retransmission requested, 2 ms per attempt, 3 attempts | Filled, or escalated |
| REBUILDING | Snapshot requested, 20 ms per attempt, 3 attempts | A valid snapshot joins the live stream |
| FAILED | Automatic recovery gave up | Operator calls `rebuild`, or a new session |
| STOPPED | Session ended and complete | Never |

Every change raises a generation that never restarts, even across sessions. READY returns as soon as nothing known is missing, whichever source supplied it.

| Doubt | Response |
|---|---|
| Hole within the window (4,096 messages) | Wait, then retransmission, then snapshot |
| Hole beyond the window | Snapshot at once. The merger follows the live stream meanwhile, so the snapshot has something to join |
| Copies disagree before delivery | Neither is used. A retransmitted copy decides |
| Copies disagree after delivery, undecodable message, or an event the book rejects | Snapshot, which must reach past the doubtful message |
| No valid frame for 5 ms | SUSPECT only. Silence cannot show what was lost |
| Frame from an unknown session | SUSPECT until a trusted source confirms the session. Packets of earlier sessions are ignored |

Replies carry the attempt they answer. A reply to a superseded attempt is refused even when its data is right, so a server slower than the timeout always ends in a snapshot.

## Snapshots

A snapshot holds every resting order in queue order, the first sequence it does not include, and a CRC-32. The format is in `include/bookforge/recovery/snapshot.hpp`. It is loaded into a second, preallocated set of books, validated, and swapped in only if every check passes. The old books stay readable at their last verified message until then.

- Aggregate snapshots are refused: later cancels name orders, not price levels.
- A snapshot does not contain original order sizes or arrival times. After a rebuild `order()` reports the remaining size as the original.
- It has no trade history either, which is why readiness tracks history separately.

## Readiness

A strategy declares its inputs: partition, instrument and, for rolling calculations, a history window. The gate checks state, trading status, frame age, history coverage and exchange-time skew between inputs. Skew assumes the publishers share a clock. Sequence numbers of different partitions are never compared.

A decision records the generation of each input and an expiry. Rechecking it before use refuses it if any input changed state, even if that input is ready again. Data can still change after a message is sent, and nothing here covers that.

## Evidence

`tools/bf test recovery` runs 19 fault scenarios in virtual time over synthetic data. `reference/recovery.py` judges each run from its packet log alone, without engine code. It works out what a receiver could have known at each step and compares every allowed decision with the published truth.

Pausing, on identical traces, five seeds each, four strategies, about 20 ms observed. Blocked time is the mean per run, wrong allows are the total. "Global" pauses everything; "dependent" pauses only strategies that use the damaged partition.

| Fault | Policy | Blocked strategy-ms | Allowed on wrong history |
|---|---|---:|---:|
| Lost on both lines, retransmitted | global | 2.75 | 0 |
| | dependent | 2.06 | 0 |
| | dependent + history | 2.06 | 0 |
| | global + history | 2.75 | 0 |
| Server silent, snapshot needed | global | 30.17 | 2,221 |
| | dependent | 22.62 | 2,221 |
| | dependent + history | 23.64 | 0 |
| | global + history | 31.18 | 0 |

The fair comparison is between the two policies that respect history: pausing by dependency saves about 24 to 25% here. That figure mostly restates the example, in which three of four strategies use the damaged partition. When the other partition fails, two of four do and the saving is 50%. The policies without history looked slightly more available only because they counted trades they had not seen.

Native repair time, on the machine described in `evidence/P04`, once the last missing bytes are in memory:

| Case | p50 | p99 | Target (p99) |
|---|---:|---:|---:|
| 1 to 64 missing, up to 1,024 waiting | 43 µs | 116 µs | 1 ms |
| 100,000-order snapshot | 6.0 ms | 8.1 ms | 500 ms |

## Limits

- Fault timing is simulated. Waits in the scenarios follow from configured latencies, not from a real network.
- A wrong message delivered identically on both lines is caught only if it cannot be decoded or the book rejects it.
- One thread owns a partition. Handing views to other threads belongs to the integration phase.
- Repairing trade history from late originals is not implemented. History becomes complete again only by waiting one window.
