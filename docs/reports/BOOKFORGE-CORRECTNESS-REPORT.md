# Correctness

## Claim

Every book gives the same outcome, change flags, queries and queue order as the reference. No strategy is allowed to act on a book known to be incomplete. Both were tested, not proven.

## Evidence

| Question | Check | Result |
|---|---|---|
| Do the references agree? | A Python and a C++ reference without shared code, on 40,000 transitions | No mismatch |
| Are both wrong in the same way? | Three traces with results worked out by hand | Equal |
| Do all layouts agree with them? | 756 layouts against the reference, 97 million events | No mismatch |
| Does the decoder agree? | 20,000 random frames and 100,000 messages, two decoders | Equal |
| Is a repaired book right? | 66 disturbed runs judged by an independent program | 11,760,640 decisions, 0 unsafe |
| Does it stay right for long? | Two hours, 738 million messages, 16,000 recoveries, checked against the truth | No difference |
| Does a journal survive a crash? | 192 process kills over both writers | No acknowledged input lost |
| Is the browser equal? | 40,632 states, 550 kernel runs in three engines | The same bytes |
| Would the tests notice a mistake? | 30 planted defects | 30 caught |

## Not covered

- Power loss. The journal relies on the disk honouring syncs.
- Real market data. It holds cases that a generator does not invent.
- A trade that arrives late does not repair the history that strategies saw. Readiness says so instead.
- Other processors, compilers other than GCC and Clang, other systems.

How the checks work: [recovery](../recovery.md), [replay](../replay.md), [hardening](../hardening.md).
