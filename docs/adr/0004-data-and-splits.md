# ADR 4: Synthetic L3 data with reserved regimes

**Decision.** Layout work uses a seeded generator that produces only legal events. Splits are disjoint by seed, and four regimes appear only in holdout.

**Why.** The seven lab scenarios are trade prints with no side or order identity. Inventing order identity would fabricate evidence, so they serve sequencing and fault tests only.

**Limits.** Results are synthetic generalization tests. They say nothing about a specific exchange session.

**What would change this.** A licensed order-level session, split chronologically.
