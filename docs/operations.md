# Operations

Installing, running, watching and undoing a release. Everything stays on one machine and on loopback.

## Build a release

```bash
tools/bf package --offline       # artifacts/release/: package, static site, SHA256SUMS; and the image bookforge:VERSION
```

The build clones the current commit twice into different directories, builds each without a network and requires identical files. It uses the package caches of uv and npm and the browser toolchain in `.tools`, so these must have been filled once.

A package holds the programs, the timing binaries, the built page, the sources the service reads, `release.json` (version and commit), `sbom.cdx.json` (CycloneDX 1.6) and `SHA256SUMS`. The digests show damage. They do not prove who made the package, because it is not signed.

## Install, upgrade, return

```bash
tools/bf release install artifacts/release/bookforge-VERSION-linux-x86_64.tar.gz --root ~/bookforge --sha256 DIGEST
~/bookforge/current/tools/bf service --data ~/bookforge/state run
tools/bf release status   --root ~/bookforge
tools/bf release rollback --root ~/bookforge     # stop the service first
```

Needs Ubuntu 24.04 or another x86-64 Linux with glibc 2.38, uv, and Python 3.12. The timing binaries need AVX2.

A package is unpacked next to the running release, checked against its digests and started once. Only then does the link `current` change, in one step. The first start on a machine generates the datasets into `work/`, about 600 MB. If anything fails, `current` stays as it was. The catalog is backed up before every switch.

A rollback checks the earlier release again and lets it open the catalog. If the catalog has a newer schema, the backup of the switch returns, and results finished since then are added from their manifests. Drafts and failed jobs created since the switch are lost; the replaced catalog stays in `state/replaced-*`.

`tools/bf test rollback` repeats this with a made-up next version. The step between two real packages was tried by hand on 30 December 2026: 0.1.0, rebuilt from its commit with the digest of its release (`7260f1afbb06`), then the package of commit `1da3c07`, then back. One job ran at each stop and all three results were there at the end. Both versions read a journal of 0.1.0 and gave the same 201 states over its 11,521 inputs.

## Containers

```bash
export BF_VERSION=0.2.1
docker compose -f deploy/compose.yaml --profile service up -d --wait      # http://127.0.0.1:8733
docker compose -f deploy/compose.yaml --profile viewer up -d --wait       # http://127.0.0.1:8734, static page only
docker compose -f deploy/compose.yaml --profile monitoring up -d --wait   # service and Prometheus on http://127.0.0.1:9090
docker compose -f deploy/compose.yaml --profile lab run --rm lab          # the two-line feed laboratory, no network
docker compose -f deploy/compose.yaml exec service cat /state/run/session.json   # the token for the page's sign-in
docker compose -f deploy/compose.yaml --profile "*" down                  # keeps the volume; add --volumes to delete the data
```

Containers run as user 10001 with a read-only system, no capabilities, and limits on memory and processes. Only the volume `state` and small memory file systems can be written. Timing jobs are refused inside a container, because its numbers could be mistaken for native ones.

The monitor reads metrics with a token of its own that opens nothing else.

## Static copy

`bookforge-VERSION-site.tar.gz` needs no installation and no network:

```bash
tar xf bookforge-VERSION-site.tar.gz && python3 -m http.server 8080 --bind 127.0.0.1 --directory bookforge-VERSION-site
```

## Public page

The demo is served from a separate public repository that holds only built files. `configs/public.json` names it.

```bash
tools/bf package --offline
tools/bf publish --dry-run                              # contents, privacy scan, staged release and rollback; changes nothing remotely
tools/bf publish --authorize Anish2804/bookforge-demo   # publishes; only with the owner's agreement
tools/bf test public                                    # compares every published file and uses the page in three browsers
```

To return to the release before, revert the last commit of the public repository and push. The host serves it within minutes, and visitors may see a cached copy for ten more. To take the page down, switch off Pages in that repository's settings.

Free static hosting for public repositories has soft limits: 1 GB per site and 100 GB of traffic per month. The page is about 3 MB.

## Alerts

| Alert | Meaning | Do |
|---|---|---|
| `ServiceDown` | No answer to a scrape for 30 s | `docker compose ps` and `logs service`. Start it again: finished work is published and an interrupted job is retried once |
| `JobStuck` | A running job has not reported for 10 s | Restart the service |
| `QueueFull` | 16 jobs have been waiting for 5 minutes | Cancel some, or wait. New jobs get 503 |
| `DiskLow` | Less than 1 GiB above the reserve | Back up, then move old directories out of `jobs/` |
| `ServerErrors` | A 5xx answer in the last 5 minutes | Search the log for the `request_id` of the answer |

Prometheus shows alerts on its own page. Nothing is sent anywhere.

## Routine

| Task | How |
|---|---|
| Drain | Stop submitting, wait until `bookforge_jobs{state="running"}` and `queued` are 0, then stop |
| Stop | SIGTERM or `docker compose stop`. A running job ends and is retried at the next start |
| Back up | `tools/bf service --data DIR backup FILE`, and copy `DIR/jobs` |
| Restore | `tools/bf service --data NEW_DIR restore FILE`, copy `jobs` into it, then `rebuild` |
| Update a dependency | Change `pyproject.toml` or `web/package.json`, lock again, run `tools/bf test security` and `tools/bf verify P16` |
| Update a base image | Change its digest in `deploy/`, then `tools/bf test deploy-local` |

## Incidents

1. Keep the state: copy `state/` before any repair.
2. Find the time and the `request_id` or `trace_id`, then the log line, then the job directory with `worker.log` and `manifest.json`.
3. A wrong book or decision: `tools/bf replay shell JOB_DIR/journal` reproduces it step by step. Keep the journal as a test.
4. A bad release: roll back first, investigate afterwards.

A vulnerability: `tools/bf test security` names the package. If no fixed version exists, decide whether the affected code is reached, record it in the threat model of [service.md](service.md), and stop the service if it is.

## Continuous integration

`.github/workflows/checks.yml` runs `tools/bf ci` for pull requests, with read-only rights, no secrets and actions pinned to commits. It has not run on a hosted runner: the free allowance of the account could not be read, and a run that might cost money is not started. The same command passes in a clean clone. Timing, browser and container checks run only on the developer's machine through `tools/bf verify`.

## Several machines

Not built. The parts that would carry over: a job is one immutable request with an idempotency key, a result is a directory whose manifest lists every digest, and publication checks these digests and happens once. A second machine would need a lease with an expiry on each job instead of the present parent-child relation, a fencing number so that a late worker cannot publish, and a content-addressed copy of its result directory. Timings from different processors must never be compared as one campaign.
