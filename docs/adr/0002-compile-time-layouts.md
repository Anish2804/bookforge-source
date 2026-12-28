# ADR 2: Layouts are types; page policy and prefetch are run-time variants

**Decision.** ID, price, queue and record policies are template parameters. Page backing and prefetch distance are chosen before the timed loop. The 756 valid configurations therefore need 108 binaries, and the registry records which ones share code.

**Why.** It removes dispatch from the timed path without compiling identical code repeatedly. A dense array with a hierarchical best index is the same code as a bitmap ladder with one, so they share a binary openly.

**Constraints.** A sorted vector with a hierarchical bitmap is rejected: positions shift on insert, so no stable price-to-bit mapping exists (108 raw entries). Memory limits count two books, because recovery rebuilds beside the live one.

**What would change this.** Evidence that sharing a binary alters inlining enough to change a ranking.
