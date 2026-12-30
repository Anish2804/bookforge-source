# Documentation

Start with the [handbook](../PROJECT_DEEP_DIVE.md) for the whole project, or with a case study for one problem.

Figures that come from a measurement are copied from `evidence/` by `tools/bf docs render`. `tools/bf docs verify` checks them, and every link, path and command.

## Case studies

- [The layout search](case-studies/layout-search.md)
- [A lost message](case-studies/lost-message.md)
- [The observer](case-studies/observer.md)

## Subsystems

| Document | Content |
|---|---|
| [Engine](engine.md) | Threads, publication, measurements and limits |
| [Recovery](recovery.md) | Merging two lines, repair, snapshots, readiness |
| [Replay](replay.md) | Journal, checkpoints, seeking |
| [Service](service.md) | Jobs, catalog, security of the local API |
| [Page](web.md) | Screens, modes, design, accessibility |
| [Browser build](portable.md) | WebAssembly, equality with the native build |
| [Hardening](hardening.md) | Faults, overload, fuzzing, soak |

## Reference

- [Commands](cli.md), [HTTP API](api.md), [wire profile](wire-profile.md)
- [Operations](operations.md): install, upgrade, containers, alerts, publishing
- [Requirements and targets](TRACEABILITY.md)

## Decisions

- [ADR 1: One semantic contract for every book](adr/0001-shared-semantic-contract.md)
- [ADR 2: Layouts are types; page policy and prefetch are run-time variants](adr/0002-compile-time-layouts.md)
- [ADR 3: Measurement rules, and two mistakes that shaped them](adr/0003-measurement-rules.md)
- [ADR 4: Synthetic L3 data with reserved regimes](adr/0004-data-and-splits.md)
- [5. Recovery is driven by evidence, readiness by declared inputs](adr/0005-recovery-and-readiness.md)
- [6. Record inputs, treat checkpoints as a cache](adr/0006-record-inputs-not-states.md)
- [7. Single-writer engine with lossy observers](adr/0007-single-writer-engine.md)
- [8. One process, SQLite, and manifests as the truth](adr/0008-local-service.md)
- [9. The browser runs the native sources, and equality is tested on bytes](adr/0009-browser-build.md)
- [10. The page is static and reads evidence files, not the service](adr/0010-static-page-over-evidence.md)
- [11. One reproducible package for every way of running](adr/0011-one-reproducible-package.md)
- [12. Measure every eligible layout, use the cost model only to explain](adr/0012-measured-search-over-model.md)
- [13. Every time value names its clock](adr/0013-clocks.md)
- [14. Private development, public page](adr/0014-private-source-public-page.md)
- [15. Root for perf alone, and a live view the engine never waits for](adr/0015-counters-and-live-view.md)
- [16. Trust a layout only where it was measured to win](adr/0016-trust-layouts-where-they-were-measured.md)
- [17. The disk gets its own thread, receiving does not get batches](adr/0017-the-disk-gets-its-own-thread.md)

## Results

- [Accessibility review of the page](results/accessibility-review.md)
- [Baseline v1, superseded](results/baseline-v1-superseded.md)
- [Engine matrix v1, superseded: observers were compared only with an idle machine](results/engine-matrix-v1-superseded.md)
- [What makes the slowest 0.1% slow at half load](results/half-load-pauses.md)
- [What the journal does on a tired drive](results/journal-drive.md)
- [Why an observer raised p99 at half load](results/observer-investigation.md)
- [The page beside the engine](results/page-observer.md)
- [The second selection rule on held-out sessions](results/selection-generalization-v1.md)
- [Frozen selection on held-out sessions](results/selection-holdout-v1.md)

## Reports on the release

- [Before and after](reports/BOOKFORGE-BEFORE-AFTER.md)
- [Correctness](reports/BOOKFORGE-CORRECTNESS-REPORT.md)
- [Deployment](reports/BOOKFORGE-DEPLOYMENT-REPORT.md)
- [Final audit, release 0.2.2](reports/BOOKFORGE-FINAL-AUDIT.md)
- [Performance](reports/BOOKFORGE-PERFORMANCE-REPORT.md)
- [Remaining limitations](reports/BOOKFORGE-REMAINING-LIMITATIONS.md)
- [Reproduction](reports/BOOKFORGE-REPRODUCTION-GUIDE.md)
- [Requirements](reports/BOOKFORGE-REQUIREMENTS-STATUS.md)
- [Security](reports/BOOKFORGE-SECURITY-REPORT.md)
- [Testing](reports/BOOKFORGE-TESTING-REPORT.md)
- [Page](reports/BOOKFORGE-UI-UX-REPORT.md)

## Releases

- [0.2.2](releases/0.2.2.md)
- [0.2.1](releases/0.2.1.md)
- [0.2.0](releases/0.2.0.md)
- [0.1.0](releases/0.1.0.md)
