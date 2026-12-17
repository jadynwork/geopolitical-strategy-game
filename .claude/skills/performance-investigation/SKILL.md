---
name: performance-investigation
description: "Measure, then optimize without changing behavior, a GSG hotspot such as WorldState::apply_international_trade_day. Use when a performance concern needs a benchmark and an output-equivalence check."
argument-hint: "[function or system]"
---
# Performance investigation

## Known state [checked f491736, not measured]
`apply_international_trade_day` (`src/sim/src/world_state.cpp:2411`) runs `trade_one` for food, energy, materials. Each scans buyer countries × all regions, and for each needy region scans seller countries × all regions, filtering by country id inside the loop (`:2450–2470`). With 195 countries and 1,121 regions, the innermost check can run up to about 195×1,121 ≈ 218,600 times per needy region per resource. The old "48 billion" figure is the all-regions-needy upper bound, not a measurement.

## Steps
1. Read the loops; write the real complexity in terms of needy regions, countries, regions, blocked pairs.
2. Build a benchmark: Release, roster data, fixed seed, N days, warm-up, ≥5 runs, median and spread, machine info. Commit it alone.
3. Capture a fingerprint: hash of serialized state after N days (`serialize_simulation`). Optimizations must reproduce it exactly, including floating-point summation order.
4. Candidate changes, one at a time: country→regions index; per-resource seller lists with positive surplus; skip blocked pairs early. Keep the original seller/region visiting order.
5. Re-run fingerprint and benchmark after each step. Any output change needs owner approval and a DECISIONS entry.

Done when the speedup is measured, the fingerprint is identical, tests pass, and someone else can re-run the benchmark.
