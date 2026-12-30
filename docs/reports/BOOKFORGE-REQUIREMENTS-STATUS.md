# Requirements

22 of 24 are verified, two are partial. The full table with evidence is [traceability](../TRACEABILITY.md), generated from `requirements.json`.

## Partial

| Requirement | What is missing | Free to resolve? | What it needs |
|---|---|---|---|
| BEN-01, native harness with workloads W0 to W4 | W4, 100 million messages, runs as a stream of sessions of one million | Not on this machine | More memory. One trace of that size does not fit in 8 GB, and reading it from disk would time the disk |
| PRF-01, integrated engine with observer isolation | Observers and the view tail miss their targets | Uncertain | Tail: a processor kept free by a boot option, which the owner has to allow. Observers: another machine for the page |
| PRF-01, continued | No hardware counters for the whole engine | Yes | One run of `perf` with the owner's password, as was done for the books |

## Closed since 0.1.0

| Requirement | How |
|---|---|
| PRF-02, hardware counters | The owner ran the recorded command with `perf`. The setting of the kernel was not changed |
| PUB-01, public page | Published with the owner's permission, compared file by file |
| AUD-01, release audit | `tools/bf verify P18` |

No acceptance criterion was changed to reach a status.
