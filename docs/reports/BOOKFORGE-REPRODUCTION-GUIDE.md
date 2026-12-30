# Reproduction

Needs x86-64 Linux, GCC 13, CMake, Ninja, `uv`, and for the page Node. Browser and WebAssembly tools: [the page](../web.md) and [portable](../portable.md).

## Ten minutes

```
uv sync --locked
tools/bf doctor
tools/bf test unit
tools/bf test golden
tools/bf test differential --seeds 100
tools/bf docs verify
```

## One figure

| Figure | Command | Time here |
|---|---|---|
| Hand-written book | `tools/bf bench baseline --workload W2` | under 1 min |
| Engine, scaling, UDP, observers, journal | `tools/bf bench matrix --profile native` | 5 min |
| Tail over long runs | `tools/bf bench tail` | 4 min |
| Journal and receiving | `tools/bf bench io` | 7 min |
| Recovery | `tools/bf test recovery` | under 1 min |
| Page in three browsers | `tools/bf test browser` | 2 min |

Each command replaces its evidence file. The old one stays in git.

## Everything

`tools/bf verify P16` runs every gate up to the package, about five hours with fuzzing and the two-hour soak. P02 needs the owner's lab data. P17 and P18 need the published page.

The two evaluations on unseen workloads refuse to run again: their result stands. To repeat the search, draw new regimes.

## For figures worth comparing

- Mains power, nothing else running, no terminal that keeps drawing.
- Let the drive rest after large builds, or the journal looks four times slower ([why](../results/journal-drive.md)).
- Compare ratios, not times. A different processor gives different times.
- Tail figures vary between runs by a factor of ten. Run more than once and report every run.
