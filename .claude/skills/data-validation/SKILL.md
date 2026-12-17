---
name: data-validation
description: "Audit or fix numeric and structural validation in the GSG world loader (src/data/src/loader.cpp) and save/load (src/sim/src/save.cpp), including NaN/Inf, ranges, missing fields, versions, and corrupted files, with regression tests."
---
# Data validation

## Known state [checked f491736, not run]
- `parse_double` (`src/data/src/loader.cpp:98`) uses `std::from_chars` and checks error and full consumption only; no `std::isfinite`. `from_chars` accepts `nan`/`inf`, so range checks such as `parsed < 0.0` pass NaN.
- `src/sim/src/save.cpp:85` does check `std::isfinite`. The two boundaries differ.
- No NaN/Inf cases found in `tests/data/test_loader.cpp` or `tests/test_save_load.cpp` by grep.

## Steps
1. Inventory every numeric parse in loader, save/load, and borders loader; note finite, range, and full-consumption checks per field.
2. Prove the hypothesis with a failing test before any fix: a `.gsd` fixture with `nan`, `NaN`, `inf`, `-inf`, `infinity` per numeric field must be rejected before reaching `WorldState`.
3. If confirmed: record in KNOWN_ISSUES with impact; fix in one place (`parse_double` or a `parse_finite_double` used by all fields) with error text naming file, line, field; no silent zero.
4. Save/load tests: valid; invalid; missing field; unsupported version (v1 and v42); corrupted/truncated; non-finite; each older supported version that has a fixture.
5. Check README save-version text against `k_format_version`.

Done when every numeric ingestion path is covered by a non-finite test or the gap is recorded.
