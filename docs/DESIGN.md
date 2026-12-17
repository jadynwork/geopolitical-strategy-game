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

## Design map status vs current code (to reconcile)
The design map's status table describes build 1.0 = `main` @ `598b4be` (Dec 15). `integration/playable-build` @ `f491736` (Dec 16) is 33 commits later. Commit titles and README suggest it already covers several "Next from here" items. Each row below is [PENDING] until the reconciliation task checks the code.

| Design-map item | Map status (build 1.0) | Likely state on integration (from commit titles/README, unverified) |
|---|---|---|
| Real regions instead of one region per country | not done | "Group every country into at most 12 regions" (`36bf2a6`); 1,121 regions in roster |
| Real population/economy/military figures | placeholders | "Replace roster placeholders with open demographic and economic data" (`4ca007d`), debt/inflation/tax (`93adbc3`), military seeds (`d61b1ef`, `43a5b60`) |
| Economy toward first-version models | placeholder | tax split, budget balance, trade balance, sector GDP, inflation from prices, trend growth; not yet Cobb-Douglas / Taylor / debt-dynamics as specified |
| Panels with graphs, why-a-number-changed | not yet | "dense country overview", inspector/policy/diplomacy panels; graphs and cause chain unknown |
| Interface rework (flagged Dec 15 8:31 PM) | not specified | several panel/legend/contrast commits |
| Save format | v40 | v41 (readiness) |
| AI governments with budgets | not listed | `ad1b89d` exists on a side branch, not integrated |
