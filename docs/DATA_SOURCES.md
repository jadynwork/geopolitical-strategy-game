# Data sources

The authoritative provenance file is `data/world/roster/SOURCES.md` (retrieved 2026-12-16). This page summarises it; re-check before relying on it.

## Checked in SOURCES.md at f491736 [checked f491736]
- Roster: 193 UN members + Holy See + Palestine = 195 countries; `regions.gsd` has 1,121 region blocks (grep count).
- Static snapshot, not a live feed. Conversion script `tools/build_roster.py` reads a local cache that is not committed.
- Active military personnel: World Bank `MS.MIL.TOTL.P1`, latest year in 2018–2020 (no later year in that vintage).
- Military spending share: World Bank `MS.MIL.XPND.GD.ZS` (SIPRI), latest year in 2018–2025.
- Missing 2018–2026 observations use the roster median (listed per series in SOURCES.md).
- `unrest` is a uniform stand-in of 0.10 for every region, not a measurement.
- Interest, approval, infrastructure, education, crime keep sim defaults.
- SOURCES.md states regional populations sum to the rounded national total. The prior audit's "population mismatch" claim is therefore [PENDING]; verify with the data.
- Licenses section exists (World Bank CC BY 4.0, GHSL CC BY 4.0, TI CPI terms, geoBoundaries per-country licenses in `data/borders/ATTRIBUTION.md`).

## Categories to keep distinct
sourced · converted from a source · median fallback · uniform stand-in · sim default · missing.
