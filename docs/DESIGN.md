# Game design (condensed from the design map)

Source: "Geopolitical strategy game: design map", Draft 3, Dec 15 2026 (Grok Bot page; PDF copy provided by Jadyn on Dec 16). **Decided** = Jadyn's decision. **Proposal** = an earlier AI's idea, open to change. This file is the design source of truth in the repo; update it when Jadyn decides something new. What the code does today is in `README.md`, and why it does it that way is in `DECISIONS.md`.

## The idea
Run one country in the real 2026 world (195 countries) on a 3D globe. Real economic models with explainable consequences, regions that can rebel and secede, and XCOM-style tactical battles only during wars and civil wars. Sober, modern-day, single-player, Paradox-style depth. Target the gaps in the SuperPower series: shallow systems, unexplained consequences, cheesy exploits, erratic AI, abstract battles.

## Decisions (Jadyn, Dec 15 2026)
1 Real 2026 world · 2 Continuous time with pause/speed · 3 All 195 countries from the start · 4 Civil wars are tactical battles too · 5 Engagements split into company-sized fights, each auto-resolved or played; scaling to 100k+ units is a known risk · 6 Air and naval warfare eventually · 7 3D globe · 8 Own UI and text renderer · 9 Sober tone · 10 Modern day · 11 Single-player · 12 Paradox-style depth · 13 Data-driven from the start, mod tools later · 14 Setup: Windows PC, VS Community 2026, Git, CMake.
Also decided: tactical battles set aside on Dec 15 and built from Dec 17 on; stray border strokes at the globe edge and the planet backdrop are parked; no other people's code, assets, or libraries like raylib; MSVC; GitHub Actions on Windows and Linux.

## What sets it apart (Jadyn, Dec 22 2026)
**Decided.** The gap to fill is what people wanted from SuperPower 2 and 3: run any country, with depth that holds up. Two unreleased games are after the same gap ([Red Lines](https://store.steampowered.com/app/5543670), [Systemic War](https://store.steampowered.com/app/3270430)), and both fight in real time. Ours is turn-based, closer to XCOM: you strengthen a country through policy and trade, then take the units you put together into a squad battle. Four ideas push that further, starting with civil war:

1. **Civil war is the signature.** You wreck a region's economy, it rebels, and you fight your own people street by street in its towns.
2. **Policy shows up in battle.** Cut the budget and the squad runs short of ammunition. Lose public support and morale cracks.
3. **Battles hit home.** Losing a well-known unit or wrecking a city moves approval, elections and allies.
4. **The game tells the story back.** After a war it shows the chain from your first decision to how it ended.

## Open ideas: what the squad view is for (not decided)
Jadyn's question: the region view gives the RTS feel, but the squad view one step below it can be skipped completely. Should that change? Ideas on the table, none agreed yet:

- Don't force the squad view, but make skipping it cost something.
- Each view gets a job. World map: build the country. Region view: move companies, cut supply, choose where to attack from, which sets up the squad fight. Squad view: the few moments that decide things.
- Only key battles, one to three a war (a capital, a bridge, a rebel leader). Everything else auto-resolves.
- Prizes auto-resolve can't win: capture the general, save the factory intact, get the hostages out.
- A squad that is yours: named soldiers who gain skills, carry scars and can die for good, trained and equipped by your schools, industry and trade deals.
- What happens down there reaches home: a rescue lifts approval, a massacre on camera costs allies.
- **Answered:** the player builds up whole companies, not one elite squad (Jadyn, Dec 22). A company's quality comes from how well the country is built. The company tiers work records the details.

## Companies you build up (Jadyn, Dec 22 2026)
- **Decided.** The unit you get attached to is a whole company. Its quality depends on how well the country is built, companies have tiers, you can pour resources into one at the expense of the others, vehicles come at different price points, and losing one has weight.
- **Proposed, and built that way for now (D-055).** Four tiers (Militia, Regular, Veteran, Elite), three price points of equipment, favored companies that train faster while the others train slower, and a company that is wiped out is gone for good. Every number is in `data/world/rules/`.
- **Design your own vehicles.** Jadyn raised SuperPower-style research and design as one way to do price points. Proposed, and built that way for now (D-062): share a few points between firepower, armor and speed; research opens modern designs, and next-generation ones that no money can buy at the start.

## The market (Jadyn, Dec 22 2026)
**Decided.** You trade with other nations depending on your relationship with them, on a marketplace tab that also covers tech, vehicles and specialized units, tied together.

**Proposal** (how it is built, D-060). Everything bought ends up in the economy or in one of your companies: good policy builds industry, industry builds equipment, equipment earns money and friends, and friends sell better equipment for less.

- Strangers sell equipment at a markup, partners at the list price, allies for less. Rivals sell nothing.
- Partners also lend out whole companies and send trainers. Trainers stop at Regular; Veteran is earned in battle.
- Allies also sell licences to build a design yourself.
- Vehicles you design (D-062) can be sold and licensed too, and other countries sell theirs.
- A seller you fall out with stops the spare parts, and its equipment wears down.
- You sell your own equipment too, and arming a country at war angers its enemies.

## Systems (status in the design: P = Proposal)
- **Time (P):** fixed one-day step; economy settles monthly/quarterly; deterministic; sim never depends on the screen, and the screen never waits for the sim (D-065).
- **World and map:** countries (Decided); regions as the unit of unrest with own population, industry, approval, makeup, terrain (P); cities/key sites (P); terrain (P); globe with overlays for economy, mood, military, diplomacy (Decided). Data must be licensed for this use and checked before import.
- **Government (P):** regime types, laws with multi-system effects and political-capital cost, approval vs elite/military support, factions, elections/coups/succession, corruption, institutions. Rule: the player gets leverage, not control.
- **Economy (P):** Cobb-Douglas output `Y = A·K^α·L^(1−α)` by region and sector; input-output supply chains; supply/demand prices for food, energy, metals, consumer goods, arms; Phillips curve + Taylor rule `i = r* + π + 0.5(π−π*) + 0.5·gap`; Okun employment; taxes by type with elasticities; debt `d' = d·(1+r)/(1+g) − pb` with risk premium; gravity trade model with exchange rates; Gini inequality. Rule: real model structure, calibrated, cause chain always visible; simplify and say so in help text.
- **Resources and investment (P):** industry, infrastructure (decays), research (raises A), education, healthcare, welfare/housing, natural resources. Money now, payoff later, limited budget.
- **Population (P):** demographics per region, groups, inequality, mood, state-driven events.
- **Stability and rebellion (P):** drivers vs responses; stages grumbling → protests → strikes/riots → insurgency → civil war/secession; rebel regions take their industry, tax, units.
- **Diplomacy (P):** relations from history/trade/ideology/actions; treaties with obligations; sanctions through the trade model; espionage; international bodies; war needs justification; reputation (nukes, broken promises).
- **Military (P):** force structure, procurement, logistics, mobilization, nuclear deterrence, war support. Tactical: turn-based free movement (no grid since D-049), AP, cover, LOS, fog; units from the strategic army; terrain from region; one shared combat rule set for played and auto-resolved fights; early headless scaling benchmark; compact flat-array unit records.
- **AI (P):** goals, budget, memory; same rules and economy as the player; stated war reasons; difficulty from smarts not cheats; every decision logs its reason.
- **Modes (P):** sandbox, scenarios, loss and optional victory conditions, history screen.
- **UI (P):** globe with overlays and side panels; tables, graphs over time, cause-chain view; advisor/news feed; sound later.

## Build order (Proposal)
Phase 0 Foundation · Phase 1 World data and globe · Phase 2 First playable slice · Phase 3 Deeper country · Phase 4 The world acts · Phase 5 War, strategic layer · Phase 6 Tactical land · Phase 7 Tactical air/naval · Phase 8 Content, mods, polish.

**Slice 1 goals:** (1) start in the real 2026 world and pick a country; (2) panels for population, economy, budget, approval with graphs; (3) three levers: tax, social spending, security spending; (4) run the clock and see output, inflation, jobs, debt, regional mood respond via first-version models, other countries running simpler versions; (5) mismanage a region into protest and secession with reasons shown; (6) save/reload gives the identical result. Excludes war, diplomacy, tactical combat, sound.
