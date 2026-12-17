# Game design (condensed from the design map)

Source: "Geopolitical strategy game: design map", Draft 3, Dec 15 2026 (Grok Bot page; PDF copy provided by Jadyn on Dec 16). **Decided** = Jadyn's decision. **Proposal** = an earlier AI's idea, open to change. This file is the design source of truth in the repo; update it when Jadyn decides something new.

## The idea
Run one country in the real 2026 world (195 countries) on a 3D globe. Real economic models with explainable consequences, regions that can rebel and secede, and XCOM-style tactical battles only during wars and civil wars. Sober, modern-day, single-player, Paradox-style depth. Target the gaps in the SuperPower series: shallow systems, unexplained consequences, cheesy exploits, erratic AI, abstract battles.

## Decisions (Jadyn, Dec 15 2026)
1 Real 2026 world · 2 Continuous time with pause/speed · 3 All 195 countries from the start · 4 Civil wars are tactical battles too · 5 Engagements split into company-sized fights, each auto-resolved or played; scaling to 100k+ units is a known risk · 6 Air and naval warfare eventually · 7 3D globe · 8 Own UI and text renderer · 9 Sober tone · 10 Modern day · 11 Single-player · 12 Paradox-style depth · 13 Data-driven from the start, mod tools later · 14 Setup: Windows PC, VS Community 2026, Git, CMake.
Also decided: tactical battles set aside for now (Dec 15); stray border strokes at the globe edge and the planet backdrop are parked; no other people's code, assets, or libraries like raylib; MSVC; GitHub Actions on Windows and Linux.

## Systems (status in the design: P = Proposal)
- **Time (P):** fixed one-day step; economy settles monthly/quarterly; deterministic; sim never depends on the screen.
- **World and map:** countries (Decided); regions as the unit of unrest with own population, industry, approval, makeup, terrain (P); cities/key sites (P); terrain (P); globe with overlays for economy, mood, military, diplomacy (Decided). Data must be licensed for this use and checked before import.
- **Government (P):** regime types, laws with multi-system effects and political-capital cost, approval vs elite/military support, factions, elections/coups/succession, corruption, institutions. Rule: the player gets leverage, not control.
- **Economy (P):** Cobb-Douglas output `Y = A·K^α·L^(1−α)` by region and sector; input-output supply chains; supply/demand prices for food, energy, metals, consumer goods, arms; Phillips curve + Taylor rule `i = r* + π + 0.5(π−π*) + 0.5·gap`; Okun employment; taxes by type with elasticities; debt `d' = d·(1+r)/(1+g) − pb` with risk premium; gravity trade model with exchange rates; Gini inequality. Rule: real model structure, calibrated, cause chain always visible; simplify and say so in help text.
- **Resources and investment (P):** industry, infrastructure (decays), research (raises A), education, healthcare, welfare/housing, natural resources. Money now, payoff later, limited budget.
- **Population (P):** demographics per region, groups, inequality, mood, state-driven events.
- **Stability and rebellion (P):** drivers vs responses; stages grumbling → protests → strikes/riots → insurgency → civil war/secession; rebel regions take their industry, tax, units.
- **Diplomacy (P):** relations from history/trade/ideology/actions; treaties with obligations; sanctions through the trade model; espionage; international bodies; war needs justification; reputation (nukes, broken promises).
- **Military (P):** force structure, procurement, logistics, mobilization, nuclear deterrence, war support. Tactical: grid, AP, cover, LOS, fog; units from the strategic army; terrain from region; one shared combat rule set for played and auto-resolved fights; early headless scaling benchmark; compact flat-array unit records.
- **AI (P):** goals, budget, memory; same rules and economy as the player; stated war reasons; difficulty from smarts not cheats; every decision logs its reason.
- **Modes (P):** sandbox, scenarios, loss and optional victory conditions, history screen.
- **UI (P):** globe with overlays and side panels; tables, graphs over time, cause-chain view; advisor/news feed; sound later.

## Build order (Proposal)
Phase 0 Foundation · Phase 1 World data and globe · Phase 2 First playable slice · Phase 3 Deeper country · Phase 4 The world acts · Phase 5 War, strategic layer · Phase 6 Tactical land · Phase 7 Tactical air/naval · Phase 8 Content, mods, polish.

**Slice 1 goals:** (1) start in the real 2026 world and pick a country; (2) panels for population, economy, budget, approval with graphs; (3) three levers: tax, social spending, security spending; (4) run the clock and see output, inflation, jobs, debt, regional mood respond via first-version models, other countries running simpler versions; (5) mismanage a region into protest and secession with reasons shown; (6) save/reload gives the identical result. Excludes war, diplomacy, tactical combat, sound.

## Design map status vs current code
Checked 2026-12-17 against `integration/playable-build` @ `f491736` by reading the code (grep plus line ranges) and running the local build. The design map's own status table describes build 1.0 (`main` @ `598b4be`).

| Design-map item | Map status (build 1.0) | State on integration (evidence) |
|---|---|---|
| Real regions instead of one region per country | not done | **Done (data).** `data/world/roster/regions.gsd` has 1,121 `[region]` entries across 195 countries, with 1 to 12 regions per country (14 countries have only 1). Regions carry only `unrest`, `population`, `gdp`, `unemployment` and `healthcare`. They have no terrain, ethnic makeup or industry fields yet. |
| Real population/economy/military figures | placeholders | **Mostly real.** Regional population and GDP come from open data (`data/world/roster/SOURCES.md`). Countries have `debt`, `inflation`, `tax_revenue_share`, `corruption` (CPI, 179 of 195), `government`, `leader`, `active_personnel` and `military_gdp_share` (`countries.gsd` header, lines 1-24). `tax_revenue_share` is display-only; the sim `tax_rate` stays at 0.5. The sim constants are still labeled PLACEHOLDER (`src/sim/include/gsg/sim/world_state.hpp:14`, 21 PLACEHOLDER tags). |
| Economy toward first-version models | placeholder | **Simplified, not the design equations.** There is no Cobb-Douglas, Taylor rule, Phillips curve, Okun, Gini or exchange rate (grep finds none). What exists: <br>• sector split agriculture/industry/services with anchor shares (`world_state.hpp:383-392`) <br>• bounded trend growth (`world_state.hpp:407-410`, `k_gdp_trend_cap`) <br>• interest rate drifting to 0.02 + inflation + 0.02·debt/GDP, which is a rule but not Taylor (`world_state.hpp:329-336`, `world_state.cpp:1676`) <br>• daily interest `debt·r/365` (`world_state.cpp:1197-1202`) rather than the `d' = d(1+r)/(1+g) − pb` law <br>• inflation from domestic prices (`world_state.cpp:1632`) <br>• tax split into income/production/consumption plus budget balance (`world_state.hpp:902-925`) <br>• goods trade balance and international trade gated by relations (`world_state.cpp:2411`) |
| Time: economy settles monthly/quarterly | Proposal | **Not implemented.** Every system runs daily in `WorldState::advance_day` (`world_state.cpp:2672-2698`). There is no monthly pass on integration (the monthly AI pass in #7 is not integrated). |
| Panels with graphs, why-a-number-changed | not yet | **Partial.** The panels exist: top bar, inspector, dense country overview (11 figures), policy (9 sliders) and diplomacy (`src/ui/include/gsg/ui/play_hud.hpp`, `blank_main.cpp:610-870`). There are **no graphs or time-series** anywhere in `src/ui` or `src/platform`. The sim records cause components each day (`EconomyPeriod`, `world_state.hpp:902`), but the UI does not show them. There is no cause-chain view. |
| Interface rework | not specified | Several panel, legend and contrast commits on integration (`4bd1b5f`, `d6a3beb`, `3ec0b21`, `5c5b685`). Visual quality is [PENDING: manual check by Jadyn]. |
| Rebellion / secession stages | grumbling → protests → strikes/riots → insurgency → civil war | **Simplified to 2 stages.** <br>• Unrest ≥ 0.75 for 30 days starts rebelling. <br>• 60 more rebelling days means secession into a breakaway country (`world_state.hpp:418-443`, `world_state.cpp:2052`). <br>• Rebelling regions lose their GDP share, spread unrest to sibling regions, lower approval and tie down army. <br>• There are no protest, strike or insurgency stages and no stated reasons. |
| Diplomacy | Proposal | **Partial.** The API has bilateral relations, directed stance, alliances, conserved aid, sanctions that block trade, and mutual war/peace (`world_state.hpp:1176-1192`). The HUD has sanction/lift/aid/war/peace/alliance buttons (`play_hud.hpp:89-94`). There are no treaties, espionage, reputation or war justification. |
| AI behavior | Proposal (goals, budget, memory, logged reasons) | **Minimal.** <br>• On integration, the only AI is army strength moving toward upkeep-affordable strength (`world_state.hpp:113`, `world_state.cpp:276-283`, `1152`). <br>• AI budgets (#7, `ad1b89d`) are not integrated. <br>• There is no diplomacy or war AI and no decision logging. |
| Save format | v40 | v41 (`src/sim/src/save.cpp:15`). Supports loading back to v2. |
| AI governments with budgets | not listed | On side branch `cursor/economy-contributions-45c6` only. Merges cleanly (`docs/audits/05-pr-reconciliation.md`). |

## Feature maturity matrix (integration @ f491736)
Status scale: complete / simplified / partial / placeholder / not implemented. "Tests" means tests in `tests/` that ran locally on 2026-12-17 (`gsg_tests`: 436 passed, 1 failed).

| System | Status | Evidence | Tests |
|---|---|---|---|
| Time, clock, pause/speed, determinism | complete (daily only) | `src/ui/src/sim_time.cpp`, `world_state.cpp:2672` | `test_clock`, `test_determinism`, `test_rng` pass |
| World data (195 countries, 1,121 regions) | complete for current fields | `data/world/roster/*.gsd`, `src/data` | `gsg_data_loader` passes. Standalone `src/data` ctest: see `PROJECT_STATUS.md` |
| Real-world statistics | partial | Roster fields above. Sim constants marked PLACEHOLDER | n/a |
| Economy (GDP, sectors, tax, budget, debt, interest, inflation) | simplified | `world_state.cpp:955`, `1632`, `1676`, `1721` | many pass. **`default_sliders_five_year_economy_stays_in_bounds` FAILS** (`tests/test_economy_horizon.cpp:48`, AFG treasury) |
| Resources and trade | simplified | `world_state.cpp:2142`, `2411`, `2521` | `test_resources`, `test_trade`, `test_goods_trade` pass |
| Investment (infrastructure, education, healthcare, research, welfare) | simplified | `world_state.hpp:1160-1175` setters | respective tests pass |
| Population and demographics | placeholder | `world_state.cpp:2130`. There are no groups or inequality | `test_population` passes |
| Government, laws, factions, elections | not implemented | `government`/`leader` are display-only (`countries.gsd` header) | none |
| Stability, rebellion, secession | simplified | `world_state.cpp:1346`, `2052` | `test_stability`, `test_rebellion`, `test_secession` pass |
| Diplomacy | partial | `world_state.hpp:1176-1192` | `test_relations`, `test_alliances`, `test_sanctions`, `test_aid`, `test_war` pass |
| Military (strategic) | placeholder | army strength, readiness, deterrence (`world_state.hpp:105-125`) | `test_military` passes |
| Tactical battles | not implemented | parked by decision (Dec 15) | none |
| AI governments | minimal | army-only AI. Budget AI unmerged (#7) | none on integration |
| Save/load | complete for current state | `save.cpp:15` v41 | `test_save_load` plus per-system round-trips pass |
| Globe, borders, picking, highlight | partial | `src/globe`, `src/render`, `src/borders`. Neighbor graph, LOD and fills are unmerged (#5) | standalone libs: see `PROJECT_STATUS.md` |
| UI panels | partial | `play_hud.hpp`, `blank_main.cpp` | compiled only. UI behavior is [PENDING manual check] |
| Graphs, cause-chain, advisor/news | not implemented | grep finds none | none |
| Modes (sandbox/scenario/victory) | not implemented | only New Game and Load in the menu (`blank_main.cpp:520-540`) | none |
