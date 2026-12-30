# Remaining limitations

## Missed targets

| Target | Why | Free? | What it needs |
|---|---|---|---|
| View at p99.9 within 10 µs, measured 13 to 135 in ten gate runs | The machine itself pauses. A control without engine code misses the limit too | Yes, outcome uncertain | A processor kept free by a kernel boot option, allowed by the owner |
| Observer within 2% at p99 | A second active core is enough to raise p99 at half load | Partly | View from another machine, or a processor with more cores |
| Layout choice at p99 for unseen workloads | The rule knows a session's limits, not how its tail behaves | Yes | A new rule, fixed in advance, and new regimes. The old ones are spent and must not be reused |
| Journal at 1.25 M messages/s at all times | The drive slows down after a few gigabytes of steady writing | No | A drive with a steady write rate. A smaller format would help and is work, not cost |
| Recording an input within 1 ms, the project's own limit. Measured 0.04 to 62 ms | The same drive. Once it falls behind, the journal waits | No | The same |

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
| Review, attack or use by somebody else | Yes | Somebody else |

## By design

- Synthetic data. The project makes no statement about real markets or profit.
- One local user. The service is not made for an open network.
- The evidence comes from the machine that is judged. The audit finds mistakes and changed files, not a consistent forgery.
