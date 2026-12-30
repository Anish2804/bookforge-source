# Deployment

| Step | Result |
|---|---|
| Package | 0.2.2, 11.2 MB. Two offline builds from clean clones give 393 identical files |
| Contents | 21 components listed with their licences |
| Install | As a program and as containers. Containers healthy after 17.2 s, a killed service lost no job |
| Rollback | 5.2 s from a newer release, two of two results kept across a schema change. Three damaged packages refused |
| Upgrade between real packages | 0.1.0 to the package of `1da3c07` and back, all results kept. That is the service code of 0.2.1 before the version was set |
| Public page | 38 files equal to the release, 156 checks in three browser engines |
| Cost | None. A public repository with static pages |

Source commit of the package: `7160131`. Page digest: `bce44561a4388190`. Commands and trouble: [operations](../operations.md).

## Not done

- Development happens in a private repository. This copy of the sources and the page are public.
- No image is in a registry.
- The hosted workflow was not started, because the remaining free allowance could not be read. It starts by itself on a pull request, so the one for 0.2.1 was opened with that run skipped.
- One architecture, x86-64 Linux.
