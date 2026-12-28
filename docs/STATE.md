# State (local, untracked)

- **Branch:** `feature/bookforge-core`. `main` and `develop` untouched.
- **Done:** P00 to P07 implemented. Holdout evaluated once for selection `0ecc986acb4e`; result in `docs/results/selection-holdout-v1.md`. Never retune on seeds 301, 302.
- **Engineering audit of P00 to P07:** fixes applied 2026-12-28; see the git log.
- **Licence:** MIT, chosen by the owner.
- **Next:** P08 transport (MoldUDP64, ITCH subset, UDP unicast and multicast, A/B merge).
- **Open idea:** selection v2 that conditions the fallback on declared constraints. Needs new holdout seeds.
- **Blocked:** hardware counters (`perf_event_paranoid=4`, must not be lowered). `emcc` absent, needed from P13.
- **Cost:** none.
