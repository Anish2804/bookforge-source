# 6. Record inputs, treat checkpoints as a cache

Status: accepted

## Decision

1. The journal stores what the engine received, timer calls included. State is always derived.
2. Checkpoints contain the whole state rather than being limited to moments without a gap. Gaps are what a user wants to inspect, and the retained packets needed for later conflict checks would be lost at any boundary.
3. Checkpoints and index can be deleted without losing information.
4. Commit is two syncs around a marker. One sync would leave a marker that might be on disk before the data it vouches for.

## Rejected

- **Recording events after decoding.** It would hide conflicts, duplicates and malformed packets, which are the reason to look back.
- **Truncating a torn tail on restart.** It is simpler, but it modifies evidence of the crash.
- **Memory-mapped writing.** It gives no point at which data is known to be stored.
