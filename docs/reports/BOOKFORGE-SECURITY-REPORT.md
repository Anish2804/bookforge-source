# Security

A review by the project itself. Nobody outside has tested it.

## Results

| Check | Result |
|---|---|
| Secrets in the history | None in 100 commits |
| Known vulnerabilities | None in 27 Python and 146 JavaScript packages on 30 December 2026 |
| Sources and workflow | 631 files, no finding |
| Service access and faults | 83 tests pass |
| Fuzzing with address and undefined-behaviour checks | 8 targets, 30 minutes each, no failure |
| Sanitizers | 197 tests, no report. Threads checked in the feed lab, the soak and the concurrency tests |
| Published files | 38 files, nothing private found. The page contacts no other origin |

## Protection

- **Parsers.** Sizes are checked before use. A journal cannot ask for more memory than its own length justifies.
- **Service.** It listens on this machine only, needs a session, checks host and origin, and limits jobs and their size ([service](../service.md)).
- **Containers.** No root, read-only file system, no capabilities, limits for memory and processes.
- **Releases.** Every file has a digest, checked before the switch. The rollback drill refused three damaged packages.

## Remaining risk

| Risk | State |
|---|---|
| The service has one local user and no roles | By design. Do not open it to a network |
| The static host sends no security headers of its own | The page carries its policy in the document. Other headers need another host |
| The network format is neither encrypted nor signed | As in the original protocols. Use a private network |
| Digests are not signed | They show damage, not a forged release |
