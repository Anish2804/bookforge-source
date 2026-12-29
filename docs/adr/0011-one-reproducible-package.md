# 11. One reproducible package for every way of running

Status: accepted

## Decision

1. A release is built from a commit in two clean clones at different paths, without a network. It exists only if both give the same files.
2. The container image is made from that package. It compiles and downloads nothing, so natively and in a container the same bytes run.
3. Releases lie side by side and are never changed. One symbolic link decides which is current. Working files and the service's data lie outside them.
4. Before a switch the installer checks every digest, runs the engine and starts the service on empty data. A release that fails is not switched to.
5. The catalog is backed up at each switch. An earlier release that cannot read a newer schema gets that backup, and later results return from their manifests.
6. A container refuses timing jobs.

## Consequences

- A package build takes about ten minutes, because everything is compiled twice.
- The standard release build is shipped, although link-time optimization is faster in the engine ([measured](../../evidence/P16/builds/summary.md)). All published engine numbers describe the standard build, and changing it would separate them from what users run.
- A rollback across a schema change loses drafts and failed jobs created since the switch. It keeps finished results.

## Rejected

- **Compiling inside the image.** It would need a network and package mirrors, and the result would differ from the native package.
- **Down migrations.** They are rarely exercised and can lose data silently. Results can always be read again from manifests.
- **Signing.** Without an established key, a signature would prove no more than the digests. It becomes useful with a public release channel.

## What would change this

A measured LTO campaign over the complete P11 protocol, including the tail, would justify shipping that build.
