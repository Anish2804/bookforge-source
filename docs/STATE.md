# State

Checkpoint for resuming work. Verify `git status` and recent evidence before trusting it.

- **Branch:** `feature/bookforge-core`, pushed to the private origin. `main` and `develop` are untouched.
- **Passing:** P00 to P05 gates. All 108 distinct candidate binaries match the reference on ten workloads.
- **In progress:** P06 race under `configs/protocols/race-v2.json`. Resume with `tools/bf forge race --split validation --resume`; completed work is reused from `artifacts/forge/race.jsonl`.
- **Next:** `tools/bf forge freeze`, commit `evidence/P07/frozen.json`, then `tools/bf forge evaluate --split holdout`. Never change the search after reading holdout results.
- **Not started:** P08 to P18. Their commands exit with `NOT_IMPLEMENTED`.
- **Blocked:** hardware counters (`perf_event_paranoid=4`, must not be lowered). `emcc` is absent and is needed from P13.
- **Cost:** no paid resource used. The only workflow is manually triggered.
