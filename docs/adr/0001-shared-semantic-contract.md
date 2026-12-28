# ADR 1: One semantic contract for every book

**Decision.** Session bounds (order capacity, legal prices, legal IDs), rejection order, change flags and FIFO rules live in `include/bookforge/book/contract.hpp`. Every book, including the reference, rejects the same out-of-profile event.

**Why.** A bounded ladder could otherwise look fast by refusing legal input that a slower design accepts.

**Consequences.** A replacement always joins the tail of its new level. An exact reduction removes the order. Totals-only designs run in a separate league because they cannot answer queue-position queries.

**Rejected.** Per-layout capability flags at run time: they would put branches in the timed path and make outcomes incomparable.

**What would change this.** A venue profile whose replacement rules preserve priority. That needs a new versioned profile, not an option.
