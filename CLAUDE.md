# BookForge

Offline order-book layout optimizer plus reliable feed reconstruction. C++23 core, Python controller.

## Commands
- `uv sync --locked` once, then `tools/bf --help`. `tools/bf verify PNN` runs a phase gate and its stale dependencies.
- Fast loop: `tools/bf test unit && tools/bf test golden && tools/bf test differential --seeds 100`.
- After editing `requirements.json`, run `tools/bf trace`.

## Invariants
- `include/bookforge/book/contract.hpp` is the semantic contract. Every book must match `ReferenceBook` on outcome, change flags, queries and FIFO order. Rejections never mutate.
- `reference/oracle.py` and `ReferenceBook` stay independent of the layout templates. Never "fix" one to match a candidate.
- Golden `.expected` files are computed by hand, not generated from a book.
- No allocation, I/O or dispatch inside a timed mutation. Never report a percentile from batch averages.
- Reserved regimes in `configs/splits.json` appear only in holdout. A frozen selection is never retuned on holdout results.
- Lab originals under `$BF_LAB` are read-only. Never lower `perf_event_paranoid`; never commit to `main`.
- Unmeasured is reported as unmeasured. `VERIFIED` requires an existing evidence file.
