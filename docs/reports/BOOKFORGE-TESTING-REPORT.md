# Testing

| Kind | Amount | Command |
|---|---|---|
| Unit, C++ | 197 tests in 24 programs, 2.57 million checks | `tools/bf test unit` |
| Python tools and references | 156 tests. A fresh clone runs 148, because eight need the timing programs | `tools/bf ci` |
| Golden traces | 3, by hand | `tools/bf test golden` |
| Differential | 100 seeds, 40,000 transitions | `tools/bf test differential --seeds 100` |
| Service | 83 tests | `tools/bf test api` |
| Browser | 1,594 checks: Chromium 592, Firefox 502, WebKit 500 | `tools/bf test browser` |
| Public page | 156 checks in three engines | `tools/bf test public` |
| Fuzzing | 921 million runs over 8 targets | `tools/bf test fuzz --profile release` |
| Soak | 2 hours | `tools/bf test soak --duration 2h` |
| Planted defects | 30 of 30 caught | `tools/bf test mutants` |
| Clean clone | Every step passes, 195 s | `tools/bf test clean-ci` |

Core coverage by the unit tests: 99.6% of lines, 89.6% of branches. System calls and the network layer are left out of that figure and are covered by the lab and the soak.

## Gaps

- New paths were still being found in the journal, command and book targets when fuzzing ended.
- The fuzzing hours belong to the C++ source of development commit d3e00c3. That source has not changed since, so the last gate counted them again.
- The planted defects are those somebody thought of.
- The hosted workflow has never run. Its steps pass in a clean clone.
- No test by a person with a phone or a screen reader.
