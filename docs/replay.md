# Journal and time travel

The recovery engine reads no clock and owns no socket. Recording its inputs in order is therefore enough to rebuild any state it was ever in.

## Commands

```
tools/bf replay shell                     # the burst demonstration; `help` lists the controls
tools/bf replay shell DIR
tools/bf replay compare DIR DIR           # first different input, first different state, final books
tools/bf replay verify-seeks --count 1000
tools/bf test journal-faults
```

The demonstration is synthetic: just over 100,000 messages for three instruments, in bursts at ten times the normal rate, with six faults.

## Journal

A directory of numbered segments of up to 8 MiB. Each holds a header with the full configuration, checksummed records, and an end marker once complete. The layout is in `src/replay/journal.cpp`, and `reference/journal.py` reads it independently.

`commit()` syncs the records, writes a marker, and syncs again. A readable marker therefore proves that what precedes it was on disk.

| Found on opening | Treated as |
|---|---|
| Unreadable bytes with no marker behind them | An interrupted write. Dropped and reported |
| Unreadable bytes before a marker, or inside a completed segment | Corruption. Reading stops |
| Missing segment, other configuration, damaged header | Error |
| A configuration whose books need more than 2 GiB | Refused before anything is allocated |

Existing bytes are never changed. A restarted writer syncs the old tail and opens a new segment.

`JournalWriter` syncs inside `append` when a segment is full, four times in all, so its caller waits for the disk. `BackgroundJournal` gives this work to a thread of its own, for callers that must not wait. The files are the same byte for byte. Its caller still waits when the disk falls behind by a full ring, 16 MiB by default.

| | `JournalWriter` | `BackgroundJournal` |
|---|---|---|
| `append` | Writes and syncs when its turn comes | Copies into a 16 MiB ring. Waits only if the ring is full or the input exceeds half of it, and counts that |
| Commit | `commit()` returns once the inputs are durable | `request_commit()` returns at once, and `durable()` tells what is safe. `commit()` waits |
| Lost in a crash | Everything after the last commit | The same, with up to a ring more waiting to be written |
| A failed disk | Reported by the call that met it | Reported by a later call, and final |

| Mode | When the buffer is full |
|---|---|
| Lossless | `append` writes it out before returning. The stall is counted |
| Sampled | The input is dropped and the number recorded. Such a journal cannot be replayed |

## Seeking

Position *n* is the state after the first *n* inputs. A seek loads the nearest checkpoint at or before the target and replays the rest. Checkpoints hold the complete state, including open gaps, deadlines, retained packets and trade history, so they may be taken anywhere.

Checkpoints and their index are caches, published by write, sync and rename. A damaged checkpoint is skipped for an earlier one, and a damaged index is rebuilt. Each checkpoint names its journal and the checksum of the last input it covers, so one from another recording is refused.

## Evidence

- **Seeks:** the complete state after a seek equals full replay byte for byte, for 1,000 positions in the demonstration. At least a quarter must lie inside a gap.
- **Against the live run:** six fault scenarios are recorded, and replayed books and cursors are compared with what the running engine logged.
- **Crashes:** both writers are killed 96 times each with SIGKILL and resumed. Every input they had acknowledged must be there and unchanged.
- **Faults:** every truncation length and every single-bit flip of a small segment, a file size limit in place of a full disk, damaged and foreign checkpoints, damaged index.

Checkpoint interval against seek time, for the demonstration (9.7 MB journal):

| Inputs between checkpoints | Checkpoints | Seek p50 | Seek p99 |
|---:|---:|---:|---:|
| 8,000 | 5.8 MB | 1.8 ms | 7.2 ms |
| 2,000 | 20.2 MB | 1.0 ms | 6.1 ms |
| 500 | 78.3 MB | 0.8 ms | 5.7 ms |

Below about 2,000 inputs, loading the state costs more than replaying, so more checkpoints mostly cost disk space. The files were in the page cache; a cold disk adds its own read time.

## Limits

- SIGKILL does not lose the page cache. Power loss is covered only by the synced commit protocol and the torn-write tests, not by cutting power.
- If one fault destroys both a record and every later marker, the damage looks like an interrupted write. The input count then shows what is missing, but nothing else does.
- `order()` information and queue order are restored exactly. Memory placement inside a book is not, and does not affect results.
- Requests the engine makes are not recorded. They follow from its inputs.
