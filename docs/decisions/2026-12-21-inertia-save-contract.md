# Inertia save contract (save v51)

Phase P1a of `docs/INERTIA_ARCHITECTURE.md`, which Jadyn approved on
2026-12-21. The coordinator folds this into `DECISIONS.md` (as D-023) at the
phase gate, so parallel branches never edit `DECISIONS.md` at once.

**Decided:** every saved field the inertia work needs is added now, at once,
with neutral defaults, so later slices add dynamics only and never bump the
save format themselves.

| Where | Field | Default |
|---|---|---|
| `CountryState::inertia` (`inertia.hpp`) | seeded flag, mass, effort and calibrated input per engine, industrial depth, institutional trust, doctrine, war exhaustion, ratchet tier and day per ratchet, slow and starting gravity | all 0, not seeded |
| `CountryState::government` (`laws.hpp`) | political capital, adopted laws, legislative cooldown | 0, none, 0 |
| `RegionState::war_damage` | battle damage still standing | 0 |
| `ForcesState` | grievances, crises, war goals | none |

Knowledge, the RFC's fourth stock, stays `research_level` rather than a
second copy.

`inertia.hpp` also holds the pure functions the slices will call (mass from
dollar GDP, build lag, pipeline step, stock step, ratchet step, bandwidth),
tested in `tests/test_inertia.cpp`. Nothing in the daily simulation calls
them yet. `make_inertia_snapshot` (`report.hpp`) is the read-only view the UI
binds to.

**Checked:** a five-year default game with forces, saved at the end, is
byte-identical to the same game on `d155e71` once the new keys and the
version line are removed. Older saves load with no inertia state
(`inertia_old_saves_load_with_no_inertia_state`).

**Revert:** drop the new fields and set `k_format_version` back to 50; no
behaviour depends on them yet.
