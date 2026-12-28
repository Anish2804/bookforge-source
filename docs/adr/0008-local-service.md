# 8. One process, SQLite, and manifests as the truth

Status: accepted

## Decision

1. The service is one process with an embedded database. There is one user and one machine to measure on, so a database server or a job queue would add failure modes and no capability.
2. Jobs run one at a time, each in its own process group. Two timed jobs would disturb each other, and a crash in native code must not end the service.
3. Results are files with a manifest; the database is a projection of them. A result can be checked, moved and rebuilt without the service.
4. The kernel ends the worker when its supervisor dies, so a restart never meets a leftover process still writing.
5. A view frame is a complete state. A slow client can then lose any frame without a protocol for repair.
6. The time-travel tool drives views. Replaying in Python would be a second implementation of recovery.

7. Two threads run request handlers. With 20 saturated readers on the reference machine, p95 was 163 ms with the framework's default of 40 threads, 30 ms with two and 23 ms with one. Two keeps a slow request from delaying every other one.

## Rejected

- **Storing results directly from the worker.** A crash between two inserts would leave half a result that looks real.
- **Reconnecting to running workers after a restart.** Repeating a job takes seconds; adopting a process whose output pipe is gone is fragile.
- **Exactly-once job execution.** A job may run twice. It is published once, which is the property that matters.
- **Leaving out authentication because the service is local.** Any web page can send requests to a loopback port.
