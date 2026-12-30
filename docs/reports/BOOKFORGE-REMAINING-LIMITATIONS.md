# Remaining limitations

## Missed targets

| Target | Why | Free? | What it needs |
|---|---|---|---|
| View at p99.9 within 10 µs, measured 13 to 24 | The machine itself pauses. A control without engine code misses the limit too | Yes, outcome uncertain | A processor kept free by a kernel boot option, allowed by the owner |
| Observer within 2% at p99 | A second active core is enough to raise p99 at half load | Partly | View from another machine, or a processor with more cores |
| Layout choice at p99 for unseen workloads | The rule knows a session's limits, not how its tail behaves | Yes | A new rule, fixed in advance, and new regimes. The old ones are spent and must not be reused |
| Journal at 1.25 M messages/s at all times | The drive slows down after a few gigabytes of steady writing | No | A drive with a steady write rate. A smaller format would help and is work, not cost |

## Partial requirements

BEN-01 and PRF-01, explained in [requirements](BOOKFORGE-REQUIREMENTS-STATUS.md).

## Not tested

| What | Free? | What it needs |
|---|---|---|
| A real network | Needs a second computer | `bf_reflect` on both, see [engine](../engine.md) |
| A phone | Yes | Open the public page and go through the screens |
| A screen reader | Yes | Orca comes with Ubuntu |
| Loss of power | No | A machine that may lose its data. Do not try it on a computer in use |
| ARM, Windows, macOS | No | Such a machine |
| The hosted workflow | Probably | Read the remaining free minutes first |
| Hardware counters for the whole engine | Yes | One run of `perf` with the owner's password |
| Review, attack or use by somebody else | Yes | Somebody else |

## Known fault

`tools/bf evidence audit` counts its own failed record from the run before as a finding. After a failure, correct the cause, put the last passing `evidence/P18` back from git and run it again. It then writes its new result there. The remedy is to leave that directory out of the check, with a test, in the next version.

## By design

- Synthetic data. The project makes no statement about real markets or profit.
- One local user. The service is not made for an open network.
- The evidence comes from the machine that is judged. The audit finds mistakes and changed files, not a consistent forgery.
