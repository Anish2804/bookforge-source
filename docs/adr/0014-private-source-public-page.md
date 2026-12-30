# 14. Private development, public page

Status: accepted

## Decision

1. The public site is a separate repository that holds the built page and nothing else. The repository used for development stays private. A copy of its sources is published with the history up to 0.2.1 and snapshots after it.
2. Only files of a checked package are published. The publisher unpacks that archive, verifies its digest, scans every file for paths, names, addresses and keys, and refuses source and data files.
3. Each release carries `release.json` with the SHA-256 of every file. The public check downloads every file and compares.
4. Publishing needs the name of the target typed by a person. The phase gate rehearses and checks, but never publishes.
5. The publisher refuses a repository without its own `release.json`, so it cannot overwrite another site.
6. A rollback is a new commit. The scripts of the release before stay for one release, so a page that is already open keeps working.

## Consequences

- The WebAssembly module is public and can be downloaded and disassembled. It holds the book, recovery and replay code in compiled form.
- The host sends no custom headers. The content policy is therefore in the page itself, without the one directive that only works as a header, `frame-ancestors`.
- The host keeps files in caches for ten minutes. A visitor can see the old release for that long.
- Availability is the host's. The same files run from any directory, also offline.

## Rejected

- **Publishing from the private repository.** The free plan of the host does not offer it, and a mistake there could expose sources.
- **A server for the demo.** It would cost money or need the laptop, and the page needs none.
