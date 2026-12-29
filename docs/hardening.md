# Hardening

What was done to break BookForge, what it proves and what it leaves open. `tools/bf verify P15` runs all of it and records the evidence in `evidence/P15/`.

## Commands

```
tools/bf test coverage
tools/bf test mutants
tools/bf test sanitizers
tools/bf test fuzz --profile release --resume    # 30 minutes per target, in shards that survive an interruption
tools/bf test soak --duration 2h
tools/bf test security                           # needs the network: the advisories are fetched
tools/bf bench overload
tools/bf bench stream
```

## Methods

| Check | What it does | What it cannot show |
|---|---|---|
| Coverage | Lines and branches of `src/` and `include/` reached by unit tests, merged over template instances. Limits: 90/85% for the core, 95/85% for decoder and recovery | That a reached line was checked |
| Planted defects | 28 single defects from `configs/mutants.json`, each in a disposable copy. The named unit test must fail | Defects nobody thought of |
| Sanitizers | Unit suite under ASan and UBSan, threaded feed and soak under TSan, five unit binaries under Valgrind | Races and errors on paths that were not run |
| Fuzzing | Eight libFuzzer targets with ASan and UBSan. They repair checksums, so inputs get past the first check, and compare with a second implementation or a round trip where one exists | Absence of defects; the evidence records executions and edges |
| Soak | Publisher, engine and auditor threads with loss, reordering, duplicates, bursts and stale snapshots. Books are compared with a reference during the run. The service works beside it and is killed three times | Other machines, real feeds, days of uptime |
| Security | Secrets in the whole history, advisories, lock files, licences, workflow permissions, dangerous calls, access tests of the service | Unknown vulnerabilities. The threat model is in [service.md](service.md) |

Coverage leaves out `net` and `platform`, which wrap system calls, and `portable`, which the native and browser comparison checks. Exception branches the compiler adds are not counted. Every uncovered line and branch is listed in `coverage.json`. Most uncovered branches are combinations a template instance cannot reach, or failures of system calls that cannot be provoked without privileges.

## Faults

| Fault | Expected | Checked by |
|---|---|---|
| Lost tail | Heartbeat reveals it, repair or snapshot follows | `heartbeat_reveals_a_lost_tail`, soak |
| Burst replacement | Books stay correct, readiness is withdrawn during the gap | recovery lab scenarios, soak |
| Stale snapshot | Refused, the old book stays | `bad_snapshots_leave_the_old_book_alone`, soak |
| Restart at each publication step | Nothing acknowledged is lost, nothing is published twice | `every_torn_write_leaves_a_readable_prefix`, 96 SIGKILLs in `test journal-faults`, `test_work_finished_before_a_crash_is_published_not_repeated` |
| Damaged index or checkpoint | Rebuilt or skipped, same state | `damaged_checkpoints_and_index_cost_time_not_correctness` |
| Full disk | The writer stops and only `resume` may continue. The service answers `storage_unavailable` and stays readable | `a_full_disk_loses_only_what_was_never_committed`, `test_a_full_disk_refuses_changes_and_keeps_answering` |
| Killed process | Job is retried once, children end | `test_a_crash_ends_the_children_and_the_job_is_retried_once`, soak |
| Hanging worker | Killed at its deadline | `test_a_timeout_kills_a_worker_that_ignores_the_signal` |
| Partial file | Refused or read up to the last commit | `files_that_change_under_an_open_journal_are_reported`, fuzzing |
| Interrupted stream | The client resumes without loss or repeats | `test_a_stream_can_resume_without_loss_or_repeats` |
| No network | The page keeps what it has and says what is missing | `web/tests/failures.mjs` |
| Stalled observer | Loses samples, engine unaffected | `a_stalled_observer_loses_samples_and_changes_nothing` |
| Missing privileges | An error that names the file, nothing is written | `missing_privileges_are_reported_and_change_nothing`, `test_a_directory_it_may_not_write_stops_the_start_with_a_reason` |

A full disk is simulated with a file size limit. The disk of the host is never filled.

## Defects found

| Defect | Found by | Kept as |
|---|---|---|
| A journal header could demand any amount of memory | Fuzzing | `a_journal_that_needs_too_much_memory_is_refused` |
| Opening a directory as a file ended the process | Fault test | `a_directory_in_place_of_a_file_is_an_error` |
| A saved state could name a trading status that does not exist | Fault test | `damaged_partition_state_is_refused_or_reproduced` |
| A full disk under the service was reported as an internal error | Fault test | `test_a_full_disk_refuses_changes_and_keeps_answering` |
| Three checks were missing: exact skew limit, writer after a failure, order size in a checkpoint | Planted defects | tests in `test_recovery.cpp` and `test_replay.cpp` |

## Beyond capacity

`bench overload` measures capacity, then offers bursts of 2, 5 and 10 times that rate over half load and measures backlog and drain time. 100 times cannot be offered on this machine. That row is arithmetic over measured service times. It counts only if the same arithmetic reproduces the offered bursts within 25%.

`bench stream` runs 10 million messages per repetition and 100 million through one engine. A trace that long does not fit in memory, so it is cut into sessions of one million. The cost of changing session is reported apart from the rate.

## Results

The gate run, on an i5-1135G7. Full tables: `evidence/P15/overload/summary.md` and `evidence/P15/stream/summary.md`.

| Check | Result |
|---|---|
| Coverage | Core 99.7% of 3,116 lines and 89.6% of 3,364 branches |
| Planted defects | 28 of 28 caught |
| Fuzzing, 30 minutes per target | 800 million executions over eight targets, no failure. New edges were still being found in the journal, command and book targets when the time ended |
| Soak, 2 hours | 738 million messages, 16,293 recoveries, 340 million positions and 759 whole books equal to the reference, 44 journals replayed. Memory +0.55%. Uncertain for 161 ms at most, READY 98.1% of the time |
| Security | No secret in 49 commits, no known vulnerability in 27 Python and 146 JavaScript packages on the day of the run |
| Bursts of 2 ms at 2, 5 and 10 times capacity | Drained in 3, 13 and 30 ms (median), 36 ms at worst |
| 100 times capacity for 0.5 ms, projected | 368,000 messages waiting, 79 ms to drain. Draining within 10 ms would need 39 M messages/s |
| 100 M messages in one engine | 9.8 M messages/s, last tenth 0.2% faster than the first. A change of session costs 3.8 ms with 50,000 open orders |

The laptop was suspended for 81 minutes in the middle of the soak. The two hours count running time only, and the pause is in the evidence. It is one run with an interruption, not two uninterrupted hours.

## Limits

- One x86-64 laptop with Linux. No ARM, macOS or Windows run.
- Hardware counters are blocked, so nothing here explains a time by cache misses.
- Bursts are offered to the engine, not through the network path. There the socket buffer bounds the backlog and the rest is lost, which the soak covers as loss.
- Power loss is not tested by cutting power.
