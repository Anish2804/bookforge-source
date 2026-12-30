# Before and after

0.1.0 is the evidence of commit `494ce3f`, 0.2.2 that of `7160131`. Both ran on the same laptop: i5-1135G7, 4 cores, 8 GB, Ubuntu, governor powersave, mains power. The workload is the synthetic `balanced` session, seed 73, where nothing else is said.

| Metric | 0.1.0 | 0.2.2 | Difference | Percent | Samples | 95% interval | Evidence | Command |
|---|---:|---:|---:|---:|---|---|---|---|
| Engine throughput, one message per datagram | 7.44 M/s | 8.93 M/s | +1.49 | +20.0% | 10 blocks × 1 M | none | [P11/matrix](../../evidence/P11/matrix.json) | `tools/bf bench matrix --profile native` |
| Engine against the hand-written book, time ratio | 0.825  | 0.901  | +0.077 | +9.3% | 10 pairs | 0.82–0.83 → 0.90–0.91 | [P11/matrix](../../evidence/P11/matrix.json) | `tools/bf bench matrix --profile native` |
| Planned arrival to view at half load, p50 | 0.137 µs | 0.115 µs | -0.022 | -16.1% | 1 M per block | none | [P11/matrix](../../evidence/P11/matrix.json) | `tools/bf bench matrix --profile native` |
| Planned arrival to view at half load, p95 | 0.179 µs | 0.153 µs | -0.026 | -14.5% | 1 M per block | none | [P11/matrix](../../evidence/P11/matrix.json) | `tools/bf bench matrix --profile native` |
| Planned arrival to view at half load, p99 | 0.425 µs | 0.720 µs | +0.295 | +69.4% | 1 M per block | none | [P11/matrix](../../evidence/P11/matrix.json) | `tools/bf bench matrix --profile native` |
| Planned arrival to view at half load, p99.9 | 13.260 µs | 14.527 µs | +1.267 | +9.6% | 1 M per block | none | [P11/matrix](../../evidence/P11/matrix.json) | `tools/bf bench matrix --profile native` |
| Hand-written book, one update, p50 | 49.6 ns | 49.2 ns | -0.4 | -0.8% | 10 M | none | [P04/baseline](../../evidence/P04/baseline.json) | `tools/bf bench baseline --workload W2` |
| Hand-written book, one update, p99 | 117.8 ns | 113.3 ns | -4.5 | -3.8% | 10 M | none | [P04/baseline](../../evidence/P04/baseline.json) | `tools/bf bench baseline --workload W2` |
| Hand-written book, one update, p99.9 | 288.9 ns | 287.3 ns | -1.6 | -0.6% | 10 M | none | [P04/baseline](../../evidence/P04/baseline.json) | `tools/bf bench baseline --workload W2` |
| Hand-written book, throughput | 32.04 M/s | 31.08 M/s | -0.96 | -3.0% | median of the blocks | none | [P04/baseline](../../evidence/P04/baseline.json) | `tools/bf bench baseline --workload W2` |
| Memory per live order, engine book | 146.8 B | 125.8 B | -21.0 | -14.3% | 50,000 orders | none | [P11/matrix](../../evidence/P11/matrix.json) | `tools/bf bench matrix --profile native` |
| Two partitions, speedup | 1.83 × | 1.84 × | +0.01 | +0.5% | 10 pairs | 1.79–1.86 → 1.80–1.87 | [P11/matrix](../../evidence/P11/matrix.json) | `tools/bf bench matrix --profile native` |
| Four partitions, speedup | 2.87 × | 2.77 × | -0.10 | -3.5% | 10 pairs | 2.82–2.93 → 2.72–2.83 | [P11/matrix](../../evidence/P11/matrix.json) | `tools/bf bench matrix --profile native` |
| Four partitions, throughput | 36.1 M/s | 46.5 M/s | +10.4 | +28.7% | 10 blocks | none | [P11/matrix](../../evidence/P11/matrix.json) | `tools/bf bench matrix --profile native` |
| UDP, highest rate without loss | 500 k/s | 500 k/s | +0 | +0.0% | ramp | none | [P11/matrix](../../evidence/P11/matrix.json) | `tools/bf bench matrix --profile native` |
| UDP p99 at 250,000/s | 4.93 µs | 4.84 µs | -0.09 | -1.8% | 5 M | none | [P11/matrix](../../evidence/P11/matrix.json) | `tools/bf bench matrix --profile native` |
| UDP p99.9 at 250,000/s | 127.8 µs | 416.5 µs | +288.7 | +225.8% | 5 M | none | [P11/matrix](../../evidence/P11/matrix.json) | `tools/bf bench matrix --profile native` |
| Sampling observer, p99 ratio at half load | 9.56 × | 15.01 × | +5.45 | +57.1% | 30 pairs | 6.55–13.94 → 11.86–18.99 | [P11/matrix](../../evidence/P11/matrix.json) | `tools/bf bench matrix --profile native` |
| Journal drain, worst repetition | 1.76 × | 2.02 × | +0.26 | +14.8% | 5 × 1 M | none | [P11/matrix](../../evidence/P11/matrix.json) | `tools/bf bench matrix --profile native` |
| Idle processor use | 0.051 % | 0.050 % | -0.001 | -2.0% | 3 readings | none | [P11/matrix](../../evidence/P11/matrix.json) | `tools/bf bench matrix --profile native` |
| Gap recovery, p99 | 65.3 µs | 68.7 µs | +3.4 | +5.2% | 4,000 gaps | none | [P09/recovery](../../evidence/P09/recovery.json) | `tools/bf test recovery` |
| Snapshot rebuild, p99 | 3.14 ms | 3.21 ms | +0.07 | +2.2% | 200 | none | [P09/recovery](../../evidence/P09/recovery.json) | `tools/bf test recovery` |
| 100 M messages in one engine | 9.38 M/s | 12.75 M/s | +3.37 | +35.9% | 100 M, one run | none | [P15/stream](../../evidence/P15/stream.json) | `tools/bf bench stream` |
| Service, 20 saturated readers, p95 | 29.2 ms | 27.9 ms | -1.3 | -4.5% | about 8,100 requests | none | [P12/load](../../evidence/P12/load.json) | `tools/bf bench service` |
| Service, 20 saturated readers, p99 | 35.3 ms | 31.9 ms | -3.4 | -9.6% | about 8,100 requests | none | [P12/load](../../evidence/P12/load.json) | `tools/bf bench service` |
| Page, largest contentful paint, worst | 2.02 s | 2.17 s | +0.15 | +7.6% | 5 loads per page | none | [P14/audit](../../evidence/P14/audit.json) | `tools/bf web audit` |
| Page, layout shift, worst | 0.0104  | 0.0000  | -0.0104 | -100.0% | 5 loads per page | none | [P14/audit](../../evidence/P14/audit.json) | `tools/bf web audit` |
| Page, initial JavaScript, compressed | 82.2 KiB | 83.8 KiB | +1.5 | +1.9% | one build | none | [P14/build](../../evidence/P14/build.json) | `tools/bf web build` |
| Unit checks, C++ | 1.94 M | 2.57 M | +0.63 | +32.5% | one run | none | [P15/sanitizers](../../evidence/P15/sanitizers.json) | `tools/bf test unit` |
| Browser checks | 1588  | 1594  | +6 | +0.4% | 3 engines | none | [P14/browser](../../evidence/P14/browser.json) | `tools/bf test browser` |
| Core line coverage | 99.74 % | 99.57 % | -0.17 | -0.2% | one run | none | [P15/coverage](../../evidence/P15/coverage.json) | `tools/bf test coverage` |
| Planted defects caught | 28  | 30  | +2 | +7.1% | each once | none | [P15/mutants](../../evidence/P15/mutants.json) | `tools/bf test mutants` |
| Unsafe decisions | 0  | 0  | +0 | +0.0% | 11,760,640 decisions | none | [P09/recovery](../../evidence/P09/recovery.json) | `tools/bf test recovery` |

Samples describe one side. Times are medians over blocks, "worst" excepted. Where the interval is "none", the evidence holds none, and a small difference means nothing. The method is in [ADR 3](../adr/0003-measurement-rules.md).

## How to read it

- **Improved by a change.** Throughput, median latency and the long stream (link-time optimization, one load per wire field, a smaller id table). Memory per order (three bytes per id instead of four).
- **Not improved.** The hand-written book itself is unchanged, so its rows show the noise between days. The UDP p99.9 is such a figure as well: 417 µs here and 14 µs in the evidence of 0.2.1, with the same receiver. UDP, recovery, idle and service figures belong here too, whatever their sign.
- **Worse.** The engine's lead over the hand-written book fell from 18% to 10% less time, because the changes both share helped the hand-written book more. p99 at half load is higher in this pair of runs. It varies from 0.4 to 7.3 µs between ten gate runs. The page draws its largest element 0.15 s later in the simulated phone, still within 2.5 s.
- **Observer.** The two intervals overlap. The target was missed before and is missed now.
- **Journal drain.** Both runs in the table met it. A gate run between them gave 0.48 on a tired drive, so the target counts as missed ([why](../results/journal-drive.md)).

## New in 0.2

| Measurement | Result | Evidence |
|---|---|---|
| Layout rule for unseen workloads, 24 drawn regimes, judged once | 5 of 8 targets met: all four for time per update, one of four for p99 | [P07/generalization](../../evidence/P07/generalization.json) |
| Processor cycles of the chosen layouts against the hand-written book | 16% to 41% fewer in six known regimes, 10 pairs each | [P11/counters](../../evidence/P11/counters.json) |
| Processor cycles of the complete engine against the same with the hand-written book | 12% fewer (11% to 13%), 10 pairs | [P11/engine-counters](../../evidence/P11/engine-counters.json) |
| Longest append, journal with its own thread against without | 0.14 against 27 ms, 24 M appends each. 62 ms in the gate run before, on a tired drive | [P11/io](../../evidence/P11/io.json) |
| p99.9 at half load over runs of 10 M messages | 22.9, 23.8, 23.7, 24.7 and 25.7 µs in five runs, limit 10 µs | [P11/tail](../../evidence/P11/tail.json) |
| Requirements verified | 19, now 22 of 24 | [Traceability](../TRACEABILITY.md) |
| Performance targets met | 11 of 16 with one unmeasured, now 12 | [Traceability](../TRACEABILITY.md) |
