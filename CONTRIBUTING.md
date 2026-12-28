# Contributing

## Setup and gates
- `uv sync --locked` once, then `tools/bf --help`.
- Fast loop: `tools/bf test unit && tools/bf test golden && tools/bf test differential --seeds 100`.
- Before a change to C++ is merged: `tools/bf lint` and `tools/bf test sanitizers`.
- After a change to the page: `tools/bf web build && tools/bf test browser`. `tools/bf web audit` measures it, so leave the machine idle.
- `tools/bf verify PNN` runs a phase gate and any stale dependency. Timing gates take the machine exclusively, so leave it idle.
- After editing `requirements.json`, run `tools/bf trace`.

## Invariants
- `include/bookforge/book/contract.hpp` is the semantic contract. Every book must match `ReferenceBook` on outcome, change flags, queries and FIFO order. Rejections never mutate.
- `reference/oracle.py` and `ReferenceBook` stay independent of the layout templates. Never change one to match a candidate.
- Golden `.expected` files are computed by hand, not generated from a book.
- No allocation, I/O or dispatch inside a timed mutation. Never report a percentile averaged across batches.
- Reserved regimes in `configs/splits.json` appear only in holdout. A frozen selection is never retuned on holdout results.
- Lab originals under `$BF_LAB` are read-only. Do not lower `perf_event_paranoid` to obtain counters.
- The page shows a native number only from a file under `evidence/`, with its source. Missing is shown as unavailable, never as zero.
- Anything unmeasured is reported as unmeasured. `VERIFIED` requires an existing evidence file.
