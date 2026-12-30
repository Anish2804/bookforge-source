# Final audit, release 0.2.2

30 December 2026. This is a review by the project of itself, on the machine that produced the evidence. It is not a certification by anyone else.

## Verdict

All nineteen gates pass on the released source. 22 of 24 requirements are verified, two are partial. 12 of 16 performance targets are met, four are missed. The public page serves the files of the release, byte for byte.

## What was checked

| Area | Check | Result |
|---|---|---|
| Release | `tools/bf verify P18` | Passes. It recomputes percentiles from raw histograms and ratios from raw trials |
| Clean start | Two offline builds from fresh clones | 393 files identical |
| Correctness | Two independent references, 40,000 transitions in the gate run | No mismatch |
| Endurance | Two hours with faults | 737 million messages, every checked state correct |
| Security | Secrets, dependencies, sources, service access | No problem found |
| Page | Three browser engines | 1,594 checks, none failed |

## What the audit found and changed

| Finding | Action |
|---|---|
| The page said that recording holds the engine up for a fraction of a millisecond "at most". On a tired drive it was 61 ms | Page and documents state the condition, the drain target changed to missed ([a tired drive](../results/journal-drive.md)) |
| The README still counted three missed targets | The audit gate refused it. Now four |
| After a failure the audit read its own failed record and could never pass again. In 0.2.1 the record before it was put back by hand | It leaves its own record out, with a test that failed first |
| The page took its verdicts on the drive from the last run alone and showed the drain target as met | It shows the verdict over all gate runs |
| The limit of 1 ms for recording an input was met at first and broken by a gate run of 0.2.2, with 62 ms | Counted as missed, although the next run kept it. It is a limit of the project's own protocol and not one of the sixteen targets |
| `service restore` could report success and leave an empty catalog | Refused before anything is made, with tests |
| The page reported a changed best price for the wrong events | Corrected in 0.2.0, with a test that failed first |
| No planted defect covered the packed id table or the journal's ring | Two added, 30 of 30 caught |
| Figures written by hand had gone stale | Replaced. 67 figures are tied to evidence by `tools/bf docs verify` |

## Scorecard

Each category has a few yes-or-no criteria. The score is the number that hold. The project chose the criteria, so the scores show where the gaps are. They do not compare BookForge with other projects. Two categories about the owner's application material are not part of this copy.

| Category | Criteria | Holds | Gap |
|---|---|---:|---|
| Technical depth | Layout search, recovery, replay and browser build exist and pass their gates | 4 of 4 | |
| Interactive functionality | Every screen works in three engines; failures are shown; works offline | 3 of 3 | |
| Benchmark methodology | Fixed protocols, paired blocks, raw data kept, open-loop load, a second machine | 4 of 5 | One machine |
| Engineering transparency | Misses published, failed experiments published, figures tied to evidence | 3 of 3 | |
| UI/UX | Desktop, narrow screens, both themes, tried by users | 3 of 4 | No user test |
| HFT relevance | Real protocol, lost-data recovery, tail measured, real network, real market data | 3 of 5 | Loopback and synthetic data only |
| Production readiness | Install, backup, restore, rollback, monitoring, operated by others | 5 of 6 | Never run by anyone else |
| Code quality | Warnings as errors on two compilers, static analysis clean, reviewed by a second person | 2 of 3 | No outside review |
| Performance | The sixteen targets | 12 of 16 | [Limitations](BOOKFORGE-REMAINING-LIMITATIONS.md) |
| Correctness | Two references, golden files by hand, browser equal to native, no unsafe decision | 4 of 4 | |
| Reliability | Soak, process kills, full disk, power loss | 3 of 4 | Power never cut |
| Security | Scans clean, fuzzing clean, least privilege, outside test | 3 of 4 | No outside test |
| Tests | Line coverage above 90%, planted defects caught, sanitizers clean, branch coverage above 90% | 3 of 4 | Branches at 89.6% |
| Documentation | Links, commands and figures checked; decisions recorded; limits stated | 3 of 3 | |
| Reproducibility | Identical builds, commands per figure, locked tools, repeated elsewhere | 3 of 4 | One machine |
| Maintainability | One gate per phase, changes tested in a clean clone, hosted runs | 2 of 3 | The hosted workflow never ran |
| Accessibility | Automated rules, keyboard, contrast, screen reader user | 3 of 4 | No screen reader was used |
| Deployment | Identical public files, rollback tried, free hosting, own security headers | 3 of 4 | The host sends none |

What each gap needs, and whether it is free, is in [the limitations](BOOKFORGE-REMAINING-LIMITATIONS.md).
