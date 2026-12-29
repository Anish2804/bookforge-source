# Local service

A single-user HTTP service on `127.0.0.1`. It catalogues datasets, layouts, campaigns and results, runs one native job at a time and lets a client replay a recorded session. Nothing in the engine depends on it.

```bash
tools/bf service run                       # prints the address and the session file as one JSON line
tools/bf service watch                     # an engine on synthetic messages for the page to show while it runs
tools/bf service backup /path/catalog.db   # safe while the service runs
```

When the [page](web.md) is built, the service serves it at `/`. Its files are public, like those of any static site; the data behind the API still needs the session.

The generated contract is at `/api/v1/openapi.json`. Default port 8733; `--port 0` picks a free one; `--data DIR` before the action chooses another data directory (default `artifacts/service`).

## Processes

| Process | Owns | Ends when |
|---|---|---|
| service | database, API, one supervising thread | SIGTERM or SIGINT |
| worker, one per job attempt | its own directory `jobs/<job>/attempt-<n>` | done, 600 s limit, cancellation, or its supervisor dies |
| replay tool, one per open view | nothing; reads the journal | the view closes |

The worker starts native programs from argument lists built in code. A request can name a registered dataset, layout or scenario, never a path, flag or command.

## A result becomes visible once

1. The worker writes its files, syncs them, and writes `manifest.json` last, by rename. The manifest holds the size and SHA-256 of every file.
2. The supervisor checks every file against the manifest.
3. One transaction inserts runs, metrics, incidents and artifacts and marks the job `succeeded`.

After a crash the next start publishes work that had finished and retries work that had not, once. A manifest that fails its check ends the job as `invalid_manifest`, and nothing is catalogued.

`POST …/jobs` needs an `Idempotency-Key`. The same key and body return the first job; the same key with another body is refused with 409.

## Storage

SQLite in WAL mode with `synchronous=FULL`, foreign keys on, one writer connection and one read-only connection per thread. Migrations are numbered files, each applied in its own transaction; the previous database is copied to `before-schema-N.db` first. A database from a newer version is refused.

The database enforces what must hold whatever writes to it: a metric has a value or a reason, a frozen decision cannot change, and one group of data cannot reach two splits of a campaign.

Holdout datasets can be listed but not measured, because they were used once to judge the frozen selection.

### Backup and restore

```bash
tools/bf service --data NEW_DIR restore /path/catalog.db   # refuses to overwrite a catalog
tools/bf service --data NEW_DIR rebuild                    # adds results found in job directories
```

`tools/bf test storage-restore` kills the service, deletes its database files and restores them. Job directories survive in that test. Loss of the disk, file system damage and power failure are not simulated. Finished work comes back from manifests even without a backup. Drafts, and failed or cancelled jobs, come back only as of the last backup. A file that holds no catalog is refused. Backups are not scheduled and do not include job directories; copy `jobs/` as well to survive the loss of the disk.

## Streams

**Job events** (`GET /jobs/{id}/stream`, server-sent events). Ids are consecutive per job. A client that reconnects with `Last-Event-ID` gets what it missed. If that history is gone (200 events are kept) or the id was never issued, it gets one `snapshot` event with the current job instead.

**Views** (`WS /runs/{id}/views`). Each frame is a complete state of a recorded session, at most 20 per second in playback. A slow client loses frames, counted in `dropped`, and never sees a partial one. `refresh` is the position to reconnect with. Commands: `play` with `percent` of recorded speed, `pause`, `seek`, `step`. A frame shows a recording and cannot authorize anything; readiness for an action is decided only in the engine, see [recovery](recovery.md).

**Running engine** (`WS /live`). The service opens a Unix datagram socket beside its session file, readable by the same user only. An engine started with `--observer sampled --live SOCKET` sends its newest sampled view there, 20 times a second, from the observer's thread. Sending never blocks: a view that the service cannot take is counted in `refused`. The service checks every field, keeps the newest view and passes it to signed-in pages. Views are samples for looking at, not a record. `tools/bf bench page-live` measures what watching costs the engine.

## Threat model

Protected: the ability to run jobs, recorded sessions, and the integrity of results. Trusted: the user's account and the repository.

| Threat | Defence |
|---|---|
| Another machine | listens on 127.0.0.1 only. In a container it listens on that container's network, and compose publishes the port on 127.0.0.1 |
| Another local user | random token in a 0600 file under the user's runtime directory; never on a command line, in a URL or in the log |
| A web page in the user's browser | exact `Host` and `Origin` checks, `SameSite=Strict` `HttpOnly` cookie, CSRF token for changes, no cross-origin permission |
| Paths or commands in requests | identifiers with fixed patterns, unknown fields refused, artifacts resolved inside the data directory after following symlinks |
| Changed files | digests checked before cataloguing and before each download |
| Exhaustion | 64 KiB bodies, 64 concurrent requests, 16 waiting jobs, 32 streams, 8 views, 600 s per stream, view and job, 2 GiB of job files, disk reserve |

Unresolved: plain HTTP on loopback, so an administrator of the machine can observe traffic. A program running as the same user can read the token. A session lasts 12 hours or until the service stops. There is one user and no roles. The web framework depends on a telemetry library; its use is switched off in code and tested, and no exporter is installed.

## Operation

Logs are JSON lines on stderr with fixed fields. `trace_id` is created when a job is admitted and appears in its API record, log lines and manifest. `/metrics` serves Prometheus text and needs the session token.

| Alert when | Likely cause | Do |
|---|---|---|
| `/health/ready` is 503 | see `checks` in its body | `native_tools`: `tools/bf build --preset release`. `layout_binaries`: `tools/bf forge verify`. `disk`: free space. `runner`: restart |
| `bookforge_job_heartbeat_age_seconds` > 10 | supervising thread is stuck | restart; the job is retried once |
| `bookforge_jobs{state="queued"}` stays at 16 | jobs arrive faster than they run | cancel, or wait; new jobs get 503 with `Retry-After` |
| `bookforge_disk_headroom_bytes` < 1 GiB | job files | move old `jobs/` directories away after a backup |
| requests answer `storage_unavailable` | full disk or damaged catalog | free space, or restore a backup; nothing is written until then |
| any `class="5xx"` increase | defect or damaged file | search the log for the response's `request_id` |

`mains_power_required` on a job means the machine was on battery. Timings taken then would mislead, so none are.

## Limits

One machine, one user, one job at a time. Total counts scan the filtered rows. Comparisons across jobs are labelled `exploratory` and have no interval.
