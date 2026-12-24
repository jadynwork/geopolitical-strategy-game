# Decisions

Decisions that change what the simulation or its tests judge. Each entry says
what was decided, why, and what would reopen it.

## D-013: Venezuela is exempt from the five-year bounds (2026-12-17)

`default_sliders_five_year_economy_stays_in_bounds` does not judge Venezuela
(`tests/test_economy_horizon.cpp`, `kCrisisExemptions`). Its starting figures are
real: inflation is above 100% and the roster clamps it to 100%, and its economy
contracted over several years in the 2010s and 2020s, as the IMF and World Bank
record it. A placeholder economy with a fixed band cannot reproduce that path
without an arbitrary shock, so the band fails on a real crisis rather than on a
modelling error.

Venezuela's other values are still checked by every other test: the loader,
the roster validator, the save and load checks, and the determinism checks. The
exemption covers the five-year growth, inflation, unemployment, debt and approval
bands only.

Reopen this when the economy model can follow a crisis path or when the sourced
statistics pipeline supplies a starting path that the bands can judge. The debt
brake in D-014 does not reopen it: the exemption covers growth, inflation and
approval, which the brake does not address.

## D-014: The fiscal response is a one-sided debt brake (2026-12-17)

When debt/GDP runs above its starting ratio, the next settlement cuts
non-military spending by the relative drift times 10, at most 10% a settlement.
Below the start, the brake does nothing, and spending rises only through the
sliders (`apply_macro_day`, `MacroParams::k_fiscal_response` and
`k_fiscal_step`).

Why one-sided: a two-sided reply raised spending whenever debt fell below its
start. Debt falls for reasons other than policy (inflation and growth erode the
ratio, and surpluses repay it), so the raise added to the deficit. In Dominica
that pushed the budget to −13.6% of GDP, the treasury ran dry, and the reply
raised spending again.

Why 10: at gain 2 Dominica still reached 1.05 of GDP in year two against a 1.00
band. The reply is proportional, so a small drift gets a small cut.

Reopen this when the cash flow change is made (borrowing each settlement to
cover a deficit, instead of draining the treasury first), since the brake then
should need a smaller gain. Also reopen it if a sourced fiscal rule (for
example a debt ceiling or a spending limit) is added.

## D-015: Each country has one national game GDP, shared by its regions (2026-12-17)

A country's regions sum to a single national game GDP. Each region carries a
population share of it. Debt is stored as the published debt/GDP ratio times the
national figure. Before this, each region carried a full copy, so national GDP
and debt scaled with the number of regions: Hungary's stored debt was 61,070
with 43 regions, and it is 1,420 on the same ratio now.

Four countries have no sourced GDP and use the model default of 1,000 game units
(ERI, PRK, SSD, VAT), recorded in `observed/gaps.json` under `gdp_model_default`.

Reopen this when the statistics pipeline supplies a sourced size measure. The
data thread owns that value, and the default should be replaced then.

## D-016: Overview figures use sourced per-person GDP, per-year costs, and no fake day-one samples (2026-12-17)

The play overview fed three figures that were wrong before the first day:

- **GDP per person** divided the game's GDP index by population. The index is
  in game units (1,000 is the reference), so the quotient was 0.00 for every
  country. The overview now shows `gdp_per_capita_usd` from the PR 16 pack, with
  its sourced or estimated tag. Countries without a row (VAT, ERI, PRK, SSD)
  show unavailable, not a model ratio.
- **Upkeep and budget balance** are daily amounts. Shown to one decimal they read
  0.0 for most countries. The overview now shows them per year (days × daily
  amount). The budget graph also skips the sample taken before the first day,
  which had plotted a fake zero.
- **Army upkeep before the first day** used the uncalibrated scale, about 35
  times the first day's figure. The formula now applies the military scale that
  calibration sets, so day one matches the first day.

The trade figures (exports, imports, current account, reserves) show the sourced
starting shares until the first calibrated day, because the daily flows start
then.

Left as they are: the program sliders (agriculture, energy, materials, research,
stability, education, healthcare) default to 0. That is the sim's default for
program spending, not a data gap, since no source sets a starting level. The
"Stability" overview line shows the stability programme's spending for the same
reason. Changing those defaults is a gameplay call.

Reopen this when the overview layout is rewritten (the labels should say "per
year") or when the sim gets a sourced starting level for the program sliders.

## D-017: Program sliders start at a neutral level, research from the pack (2026-12-17)

In a new game the seven program sliders (education, healthcare, research,
stability, agriculture, energy, materials) start at a neutral 0.25 instead of
0. A new game with them all at zero is not a neutral economy: it has no
programs at all. Program spending is therefore part of the starting budget, and
the fiscal calibration balances it with the other costs, so the starting debt
stays where it was.

Research starts from the sourced R&D spending share (PR 16
`rnd_expenditure_pct_gdp`, 116 countries). The slider reads that share against
`k_research_share_at_full` = 0.10, so a 5% share starts at 0.5. This is
approximate: the calibrated cost scale moves the realised share by country.
Exact seeding needs the calibration to solve for the research level, which waits
on the macro calibration. The 79 countries without a row keep the neutral level.

No sourced spending share exists in the pack for education, health, stability,
agriculture, energy or materials. Those start at the neutral 0.25 everywhere.
That is a placeholder, labelled as such in `EconomyParams`.

The model default stays 0 (`k_default_*` in `EconomyParams`), so the model tests
keep their baseline. The game start is `WorldState::seed_starting_programs`, the
same call in the app, the headless run and the five-year test.

Reopen this when the pack gains sourced spending shares for these programs, or
when the calibration can solve for research exactly.

## D-018: Harsh tax and spending cuts lead to protests, then revolt (2026-12-18)

Before this, a player could tax 95% and spend nothing for two years and stay
calm: Nigeria settled at 0.24 unrest, under the 0.45 grumbling line. Two causes.
Spending below the default calmed nobody but upset nobody either, and the
linear tax push (0.0018 a day at 95%) only lifted the settling point by 0.18
against the recovery pull of 1% of the gap a day.

Now:

- Spending below the default 0.5 adds unrest at the same rate spending above it
  removes it (`k_placeholder_spend_unrest_relief`, 0.004 per unit).
- Tax above `k_harsh_tax_rate` (0.70) and spending below
  `k_harsh_spending_level` (0.30) each add `k_harsh_policy_unrest` (0.015) per
  unit past the limit, on top of the linear terms.

Measured on Nigeria with the real roster (unrest stage after the days shown):

| Tax / spending | Result |
| --- | --- |
| 0.95 / 0.0 | protests, then every region in revolt by day 120; 36 of 37 regions break away within 6 months |
| 0.95 / 0.5 | protests from about day 180, no revolt in 2 years |
| 0.5 / 0.0 | protests by day 180, then revolt and breakaways |
| 0.8 / 0.5 or 0.5 / 0.2 | calm, about 0.33 |
| 0.62 / 0.35 (AI's furthest austerity) | calm, about 0.15 |

The AI never targets more than 0.62 tax or less than 0.35 spending, so the
harsh terms are zero in AI play. Only the symmetric spending-cut term reaches
AI countries, and default play still kept all 195 countries whole over five
years on three seeds. The five-year test now fails if any region rebels or
breaks away, and `test_unrest_policy.cpp` checks the harsh case and the AI's
furthest austerity.

Reopen this when a sourced unrest model replaces the placeholder levers, or if
playtesting finds the 0.95 / 0.0 collapse too fast to react to.

## D-019: Rebels are a force the owner fights in its own region (2026-12-18)

Fix log items 2 and 3. The design map says rebel regions take their share of
industry, tax, army units and resources, and the Gao reference is a fight
against rebels where securing sectors lowers unrest. Before this a rebelling
region could not be fought and any capture raised unrest.

- The day a region starts rebelling, its population share of the owner's
  army strength defects to it (`RegionState::rebel_strength`,
  `k_rebel_army_share` = 1.0). Rebel regions already paid no tax and their
  resource sites already paid the owner nothing; that stays.
- A company of the owner that enters, or stands in, a rebelling region with a
  rebel force starts an engagement against "<region> rebels"
  (`Engagement::rebels`). Rebel fighters scale with the rebel strength like a
  garrison does (2 points is one full garrison), at militia quality.
- An owner win removes `k_secure_unrest_relief` (0.20) × territory secured
  from the region's unrest; a rebel win adds `k_rebel_win_unrest` (0.02). Rebel
  dead come off the rebel strength. The region never changes hands in these
  fights; the rebellion ends through the existing rule (unrest under 0.40).
- When a rebellion ends the force disbands. When the whole country rebels and
  the government changes, it rejoins the army. On secession the breakaway
  keeps it on top of its GDP share of the owner's army.
- AI countries send idle companies, keeping one at the capital, against their
  largest rebel force.

Rebels are not a country, so they have no treasury, diplomacy or companies of
their own, and they never attack out of their region. The save format is v48;
older saves load with no rebel force.

Reopen this when rebels need to raise companies of their own, take
neighbouring regions, or be supplied by a foreign country.

## D-020: Battles leave wounds, experience and damage behind (2026-12-18)

Fix log item 7.

Battle results used to reach the sim only as dead, wounded (both gone for
good), lost vehicles and captures. Now:

- Wounded leave the line into `Company::wounded`. Each day 4% of them return
  (at least one) and 1% are invalided out, so about four in five come back
  within a few weeks. Reinforcing a company back to full establishment sends
  the rest home.
- Each company keeps its named lead squad (`Company::lead_squad`): survivors
  of its last battle, with their wounds (`health01`) and experience. The next
  battle fields the same soldiers. Wounds heal 0.03 a day out of combat; the
  dead are gone from the squad. The tactical layer tracks the commanded
  side's squad, so a company gets its squad from the first battle it is the
  commanded side of.
- Company experience gain comes from the battle: 0.02, plus up to 0.06 for
  kills per soldier fielded, plus 0.02 for winning (about 0.06 on average,
  close to the old flat 0.05, which stays the fallback). Each squad survivor
  gains 0.04 plus 0.04 per kill.
- The share of the battlefield's cover reduced to rubble (`damage01`, about
  0.06–0.14 on average by terrain) costs the region
  `k_battle_infrastructure_damage` (0.05) × damage01 infrastructure. A battle
  that wrecks a quarter or more of it (`k_battle_site_damage_threshold`, about
  1 battle in 25) knocks the region's best resource site down a level.

The save format is v49; older saves load with nobody wounded and squads named
at the next battle.

Reopen this when towns and sites appear on the battlefield as their own
targets, or when wounded need medical spending to recover.

## D-021: AI countries declare war, rarely and with a reason (2026-12-19)

Fix log item 8. Only the player could declare war. Now an AI country can,
through the same `set_war` the player uses, and every declaration is kept
with its reason (`ForcesState::war_declarations`, saved from v50) and reads
as "<aggressor> declares war on <target> <reason>".

An AI only declares against a country it borders, after the first 180 days of
a game, at most once every two years, with at least two ready companies, and
never while already at war. Each AI decision (every 30 days) checks four
reasons in order, each turning into war on a seeded roll:

- Defend an ally: the neighbour is at war with its ally (30%).
- Take back a breakaway: the neighbour seceded from it, and it is stronger (10%).
- Hostile border: relation at or below -0.5 and twice the neighbour's army (5%).
- Turmoil: a militarist government (`government_personality`) with twice the
  army of a neighbour whose approval is under 0.45 or which has a region in
  rebellion (5%).

In a 5-year game from the roster with default play this gives about 6 AI wars
(all turmoil wars, since relations start neutral). Two AI countries at war
make peace after a year, or when a capital falls. AI countries keep 3
companies at peace and raise 4 plus one per 5 points of army strength at war,
up to 12 (was a flat 6 at most).

Reopen this when relations come from real data, or when wars need goals
(take a region, then stop) instead of a one-year limit.

## D-022: Vehicles lost in battle cost Materials (2026-12-19)

Fix log item 18. The battle screen said equipment losses consume Materials;
the sim only removed the vehicles. Now each vehicle a company loses costs its
owner `k_materials_per_vehicle` (2, against a region's default stock of 100)
of Materials, drawn from the owner's regions in proportion to their stocks
and capped at what they hold. The battle report keeps what each side spent.
Garrisons and rebels have no vehicles and spend nothing.

Reopen this when equipment is produced and stockpiled as its own good.

## D-023 to D-034: Inertia and compounded accomplishment (2026-12-21)

Jadyn approved `docs/INERTIA_ARCHITECTURE.md` on 2026-12-21, and its phases
landed as PRs #93 to #100 plus the P4 tuning. Each decision keeps its full
note, with every constant, in `docs/decisions/`; the summary here says what
changed and what would reopen it. All constants are still PLACEHOLDERS that
the proof scenarios (`gsg_headless --proof`, ctest label `proof`) hold in
place.

- **D-023 Save contract (v51)** (`2026-12-21-inertia-save-contract.md`): every
  saved field the inertia work needs was added at once with neutral defaults,
  so later slices added dynamics without format bumps. Later bumps: v52
  anchors, v53 law day counters, v54 starting sliders.
- **D-024 Stocks and build lag (v52)** (`2026-12-21-inertia-stocks-and-build-lag.md`):
  effort pipelines with a lag that grows with mass, and industrial depth,
  trust and doctrine stocks that move toward a target set by effort and set
  potential output, so a cut no longer erases two years of building within
  months. Reopen when knowledge gets its own build lag.
- **D-025 Laws as sticky commitments (v53)** (`2026-12-21-laws-as-sticky-commitments.md`):
  nine laws that hold slider bands and speed their engine, paid for with
  political capital, with a cooldown and an unrest cost on change. Reopen
  when AI governments adopt laws (left out: see D-028).
- **D-026 War exhaustion, goals and rebuilding** (`2026-12-21-war-exhaustion-goals-and-rebuilding.md`):
  AI wars end on exhaustion or a held goal, with D-021's one-year timer kept
  as a three-year safety stop; battle damage costs output until Materials
  rebuild it; wounded heal only in the rear. This reopens D-020 and D-021 as
  their own reopen clauses asked.
- **D-027 Bandwidth, ratchets and mass** (`2026-12-21-bandwidth-ratchets-and-mass.md`):
  effort shares a bandwidth set by mass and trust; light countries build
  faster; spending flows give only a quarter of a change's old boost; six
  ratchets lock in milestones with effects; laws get their special effects.
  The D-014 debt brake is skipped for a Fiscal Rule holder.
- **D-028 AI gravity, crises and durable alliances** (`2026-12-21-ai-gravity-crises-and-durable-alliances.md`):
  AI stances follow other countries' stocks against their start, with a
  reason; a rising neighbour raises AI military; most war reasons first build
  a grievance and a 60-day crisis the target can defuse (D-021 reopened
  again); trusted alliances survive a dip. AI law adoption waits: AI
  governments trim programs toward zero, so most bands would move the
  five-year baseline.
- **D-029 to D-033 The five pages** (`policy-page-inertia`,
  `overview-engines-and-milestones`, `military-page-doctrine-and-exhaustion`,
  `diplomacy-page-stances-and-crises`, `trade-page-resilience`): what each
  page now shows, and the old figures it replaced (D-016's Stability line,
  the Deterrence row, the placeholder trade pairs, the Military page's
  population graph).
- **D-034 Tuning and lock-in proofs** (`2026-12-21-inertia-tuning-and-lock-in.md`):
  see that note.

Region overlays for war damage and rotation (P3f) wait for the region view
(#88).

## D-035: AI countries pass laws and judge peace offers (2026-12-21)

AI governments enact and repeal laws by need, then by personality, and a peace
offer from the player is accepted only for the reasons that end a war between
two AI countries. Reopens D-028 (AI law adoption was left out) and D-026. Full
note: `docs/decisions/2026-12-21-ai-laws-and-peace-offers.md`. Reopen when wars
need negotiated terms, or when AI countries should adopt a second favourite.

## D-036: HQ, supply depots and the supply trace (2026-12-21)

Fix log item 17, and the refit half of `docs/INERTIA_ARCHITECTURE.md` 2.9.
Each country's capital is its national HQ. It can also build supply depots
($150M, $15M a year, at most 8) in its own regions; a depot serves whoever
holds its region, so a captured depot changes sides. Each day the sim traces
each army owner's supply (`gsg/sim/supply.hpp`):

- **The network** is every region the country or an ally holds, not in
  rebellion, connected overland to the capital or a depot. It is fully
  supplied. Held ground with no overland route (an island, an exclave) is
  supplied by sea unless it touches an enemy's ground, which makes it a
  pocket cut off at the front. A country that has lost its capital and holds
  no depot runs the war from its most populous region left.
- **Past the network**, supply reaches 300 km into enemy ground (800 km from
  a depot), times (0.5 + infrastructure) of the region it leaves from, and
  fades over the last 200 km. Battle damage to infrastructure shortens it.
- **Effects.** Wounded return and vehicles refit only in the rear and at
  supply 0.75 or better (wound return also scales with supply). Refit
  rebuilds one vehicle a day per company from the owner's Materials at
  D-022's rate, and counts as Materials strain while at war. Morale rests
  lower out of supply, and below 0.5 men fall out sick or hurt (they join the
  wounded). AI countries at war build a depot by their worst-supplied
  company, up to 3.

Depots are saved as optional keys (`depot_count`, `depot.N.region`): older
saves load with none and the save version is unchanged. Supply itself is
derived each day and not saved. The war room shows depots on the map, a
depot row on the Resources card, and OUT OF SUPPLY or LOW SUPPLY on the
player's company labels. Region overlays for supply wait for the region
view work.

Reopen when supply should carry fuel, ammunition and food as goods (fix log
item 19), or when sea lanes and naval blockades exist.

## D-037: War support and armies living on Food, Energy and Materials (2026-12-21)

Fix log item 19, the war-support and supply-goods parts. **War support** is
derived from the inertia war exhaustion, not a second meter (never saved):
`0.6 + 0.2 · trust + 0.25 while defending a declared war − 1.5 · exhaustion`,
clamped to [0, 1] (`gsg/sim/war_support.hpp`). At war, under 0.35 every region
the country holds gains up to 0.002 unrest a day; under 0.2 it accepts a
peace offer, and two AI countries settle, as they already did on exhaustion.

**Army goods** come from the owner's national stocks, drawn from its regions
in proportion to what each holds: soldiers eat 0.0003 Food a day (three
civilians' worth), vehicles burn 0.05 Energy a day on the march and 0.1 in
combat (on top of Energy slowing armour), and each battle fires 0.004
Materials per soldier and 0.5 per artillery battery (on top of D-022's lost
vehicles; the battle report keeps them apart). Under a quarter of the default
stock, hungry troops count as under-supplied (D-036's morale and attrition),
and short ammunition weakens a company in battle, to half strength with none.

Not covered yet: espionage, nuclear weapons, international bodies, and a
scaling test for very large armies. Reopen when equipment and ammunition
become goods of their own.

## D-038: Rules and tuning read from data files (2026-12-22)

Fix log item 28. Unit specs, the law catalogue and resource site economics
live in `data/world/rules/units.csv`, `laws.csv` and `sites.csv`, and the
`double` constants of the `*Params` structs (475 of them) in `tuning.csv` as
`Struct.k_name,value` rows. The game and the headless runner load the folder
at startup; a bad file stops startup with the file and row named. The
compiled values stay as the defaults, so tests and tools run without data,
and the shipped files hold exactly those values (tests check every field).

The constants became `static inline double`, so the code still reads them by
name. Fifteen are used in constant expressions (the ratchet band tables, the
days per year, two resource-stock seeds) and stay `static constexpr` for now;
integer counts and day thresholds also stay in code. Rules are global and
not saved: a save loads under the rules in force. Values computed at program
start from a constant don't see a later file; none do today.

Reopen when a mod or scenario needs its own rules folder, or when a save
must carry the rules it was played under.

## D-039: Regimes, factions and elite support (2026-12-22)

Fix log item 20, step 1 (docs/POLITICS_PLAN.md). Every country has a
**regime**: the roster's government type sets it (republics and
constitutional monarchies Democracy, absolute monarchies and one-party states
Autocracy, unknown Hybrid), and an optional `regime` key overrides it for
republics and monarchies that are hybrid or authoritarian in practice (76 roster entries,
after the EIU Democracy Index categories). Four **factions** (Business,
Labour, Security, Rural) each hold support in [0, 1] that closes on a target
at 2 per year; targets come from the sliders, laws and results (tax and
output gap and inflation; welfare, health, joblessness and food prices;
military and policing spending and war exhaustion; farm spending, food and
energy prices and unrest). **Elite support** is their influence-weighted
mean, with a per-regime influence table. It multiplies political capital
regeneration by `0.5 + elite support`, and pulls approval toward itself at
0.25 a year in hybrid regimes and 0.5 in autocracies (not in democracies).

Saved as optional keys `politicsN_regime` and `politicsN_support`. Saves
without them load unseeded (Hybrid, even support, no faction effects), so
they play on as before. The scalar constants are in the tuning file (D-038);
the per-regime influence and approval-pull tables stay compiled.

## D-040: Elections, coups and crackdowns (2026-12-22)

Fix log item 20, steps 2 and 3. **Democracies vote** every 4 years, the first
vote staggered across the first 4 years so the world does not vote on one
day; 180 days of approval under 0.25 call a snap vote 60 days out. The vote
share is approval plus 0.1 per point of Labour and of Rural support over 0.5,
with a ±3-point swing from a hash of the country and the day (not the world
RNG, so saves and the proofs stay comparable). 45% wins: +5 political
capital (the cap is 10) and +0.03 approval. **Losing is a setback** (decided
for Jadyn while they were away, 2026-12-22; easy to change in hold_election): political capital to 0, the
newest law repealed, approval reset to 0.5, and two years in which capital
regenerates at half speed. The new government governs the way its strongest
faction wants (Business growth, Labour populist, Security militarist, Rural
austerity), which changes how an AI country sets its sliders, picks laws and
weighs war.

**Hybrid regimes and autocracies** risk a coup once elite support stays under
0.30 with Security under 0.35 for 120 days; then a 15% roll each month. A
coup zeroes political capital, costs 0.1 approval, adds 0.15 unrest
everywhere ("Change of government"), raises Security support to 0.7, turns a
hybrid regime into an autocracy and installs a militarist government. The
player keeps the country. A **crackdown** (`order_crackdown`, outside
democracies, every 180 days at most) raises policing by 0.2, costs 0.15
Labour support and 0.03 unrest, and closes the coup risk.

The country a proof scenario scripts (`set_scripted_laws`) faces no
elections or coups, which would repeal its scripted laws mid-plan; the other
194 countries vote and plot in the proofs as in the game. Saved in the
optional `politicsN_clock` key. Events (election ahead, snap
election, won, lost, coup risk, coup, crackdown) go to a feed for the news,
not saved; putting them and a Factions card on screen is for the screen
layout work. The roster override list grows to 76, adding Gulf and other
monarchies that are not democracies in practice.

## D-041: One text renderer; stb_truetype stays (2026-12-22)

Fix log item 29, decided for Jadyn while they were away (easy to reverse).
The battle screen no longer loads fonts or calls stb_truetype itself: its HUD
draws with gsg::text's Mono and MonoBold faces, the same JetBrains Mono the
war room uses, so the game has one text renderer. JetBrains Mono Medium,
used only by the battle HUD, is removed; side-by-side 1600x900 battle
captures show no loss of legibility. stb_truetype (public domain, a single
header in src/text/third_party, compiled only in src/text/src/truetype.cpp)
stays as the one piece of outside code, because writing a TrueType
rasterizer gains nothing a player sees. Replacing it later touches only
truetype.cpp. Faces: Inter for the interface, JetBrains Mono for numbers,
map labels and the battle HUD, Tabler icons.

## D-042: Battle ground, light and labels (2026-12-22)

Fix log items 22 and 24, made while Jadyn was away; every number is a
one-line change. **Town battles** are built from walled mud-brick
compounds, after the Gao reference. Each block between the two roads holds
one or two yards with 1 to 3 houses against the walls, a gate onto each
road and a breach or two. The attackers' corner keeps its open deployment
tiles, and there is one shipping container instead of two, with 14 loose
props instead of 30. A final pass joins every closed pocket of open ground
to the rest of the map by felling a tree, clearing a rock or breaching a
wall, never cutting a house. Woodland, jungle and arctic maps had such
pockets before this change. A test now walks every biome over 40 seeds.
**Light**: the sun sits about 40° up instead of 50°, at 1.42 strength
instead of 1.22, with sky fill at 0.70 instead of 0.84 and bounce at 0.34
instead of 0.42. Unit contact shadows are at 0.58 instead of 0.4. The tone
curve gets a stronger S-curve (0.5 instead of 0.35), and saturation is 0.86
instead of 0.8. **Labels**: unit labels are placed after the HUD panels and
step around them and around each other. A label with no free spot is left
out, unless it belongs to the selected or targeted unit.

## D-043: Buildings and trees standing on the region map (2026-12-22)

*Decided for Jadyn while away; every number below is a one-line change.*

The close region map was a flat photo. Each theater now gets **props**:
buildings and trees placed from its own imagery (`gsg/terrain/props.hpp`)
and drawn by the DX12 globe as real 3D geometry with ground shadows.

**Where they go.** At 10–15 m a pixel a mud-brick town and a rocky desert
look alike, so buildings only go inside Natural Earth towns, urban outlines
and airports, grown through connected built-up texture for up to 2.5 km (the
real town runs past the Natural Earth point). Inside a town every 36 m cell
gets one building if its pixel is a lit, textured, non-green roof. Trees go
on dark green crowns that are darker than the ground all round them, which
leaves out rivers, marsh edges and smooth desert. At most 60,000 buildings
and 50,000 trees per theater; Gao gets about 8,900 and 10,500, Kupyansk
(synthesized) about 22,000 and 50,000, in about a second on one core. Real
packs are scattered at load ("Placing buildings and trees"), synthesized
ones on the stream's worker thread.

**How they look.** Buildings are boxes 12–26 m by 10–22 m, one or two
storeys (3–7 m) with a few 10–20 m blocks in the densest cores, turned to
the local street grid. Trees are faceted crowns 6–13 m across. They stand
at 0.55 of the map's vertical exaggeration (about 1.6x up close): at the full
3x a house was a dark tower. Roof and crown colours come from the imagery
under them, roofs a little brighter than the ground. They grow out of the
ground between map detail 0.70 and 0.86 and are not drawn further out. The
props' sun comes from the south-west, not the hill shade's north-west: the
tilted camera looks north, so with the north-west light it saw only shaded
walls and the first Windows snapshot showed Gao as dark specks. Shadows
(26% dark) fall to the north-east beside each prop; they are the same mesh
squashed onto the ground, darkening each pixel once (stencil bit 2; the line
passes now read only bit 1).

This was checked on Linux by placement previews and tests
(`gsg_terrain_props_preview`, `test_props`). The drawing itself can only be
seen in the Windows CI's WARP snapshots (11 and 13 are the close views).

## D-044: Battle view on DX12, CPU renderer kept as fallback (2026-12-22)

Fix log item 23. The battle screen now records its 3D view as plain data
(`gsg/tactical/gpu_frame.hpp`: the static ground and props once per map, the
units and ground overlays as a draw list each frame) when it runs in GPU
mode, and `gsg::render::BattleGpu` draws it on DX12. The HUD stays on the
CPU, drawn on a transparent image with premultiplied alpha and composited
over the GPU view.

- **Same look, ported rather than redesigned.** The HLSL is a line-by-line
  port of the CPU shading: the material detail and bump functions, the same
  integer hash noise, sun, sky and bounce terms, ground ambient occlusion
  (uploaded as a texture), the unit lift and outline, and the tone curve,
  grade and vignette. A side-by-side CI capture keeps the two comparable.
- **Real shadows for everything.** The CPU path shadowed only props, with a
  flat blob under units. The GPU path renders a 4096² sun shadow map each
  frame from props and every moving mesh, sampled with a 3×3 grid of
  bilinear comparisons, so soldiers and vehicles cast real shadows on the
  ground, walls and each other.
- **Fallback.** The game tries the DX12 pipeline on the first battle. If it
  fails to build, or a frame throws, the window logs why and goes back to
  the CPU renderer for the rest of the session. `GSG_BATTLE_CPU=1` forces
  the CPU renderer.
- **Checked without a PC.** `gsg_battle_snapshot` renders five biomes both
  ways on the WARP software adapter in the Windows CI job and writes
  `<scene>_cpu.bmp` and `<scene>_gpu.bmp`, printed into the log with the
  globe previews.

## D-045: Crises the player can answer (2026-12-22)

A country threatened by an AI country can hold talks, pay, mobilise or call the
bluff, and anyone else can mediate or promise to defend it. Each answer uses a
different strength (trust, treasury, army) and shows the chance of war it leads
to. A crisis turns
the border between the two countries red on the map. Extends D-028 and D-032. Full note:
`docs/decisions/2026-12-22-crises-the-player-can-answer.md`. AI countries answer
too since D-061. Reopen when the player can start a crisis.

## D-046: Wars end in land settlements (2026-12-22)

*Decided for Jadyn while away; every number is in the tuning file.*

Land taken in a war is **occupied**: it works for whoever holds it, but the
game remembers whose it was. A peace names the regions that change hands and
the rest go back. Two AI countries settle on the war goals the aggressor
holds, so no AI war erases a country unless it reclaims a breakaway. The
player picks region by region on the Diplomacy page, and the other side says
yes up to a limit that rises as its war goes badly. Taking a country's last
region no longer ends the war: the player sets the terms. Reopens the
"negotiated terms" clause of D-035. Full note:
`docs/decisions/2026-12-22-land-settlements.md`. Reopen when peace should
carry money, demilitarized zones or land that was never captured.

## D-047: AI countries make offers (2026-12-22)

*Decided for Jadyn while away.* AI countries with a reason now come to the
player with an alliance, a trade agreement, or goods one side is short of. The
sorts take turns, the best case first, at most one every 60 days and one a year
per country, on a card that says why and what it brings. A country at war with the player
offers peace as soon as it would take its own terms. Nothing is random, and a
stronger, more trusted player is courted by more countries. Full note:
`docs/decisions/2026-12-22-ai-offers.md`. Reopen when AI countries should make
each other offers, or when an alliance should bind the player to fight.

## D-048: What wears a strength down, and who can't be attacked cheaply (2026-12-22)

The design notes ask that national strengths compound and can also be lost.
Until now they only drifted toward a spending target.

**Wear.** Unrest, war exhaustion and harsh taxes or cuts take a yearly share off
trust; war damage and trade that is cut off take one off industrial depth
(`InertiaParams::k_wear_*`). This is the only way below a milestone's floor, so
a milestone can be lost, but only to real trouble. In default play every one of
these is zero, so the five-year bounds hold unchanged.

**Workers.** Industry builds up to 25% faster with idle hands and slower at full
employment. Soldiers beyond the starting army take workers out of the economy
(see D-058 for how that army is measured).

**Key suppliers.** Developed oil, gas and mineral sites raise the depth target,
and 10% of world output of any of them makes a country an Indispensable supplier
(lost under 6%). An AI needs a 3:1 army to attack one it trades with. Cutting
trade first removes that protection.

**Battles.** A region with 15% or more of its country's output is decisive, in
countries with four regions or more.

**On screen.** Each strength on the Policy page shows the two things moving it
most, in points a year, and sliders carry a mark where a law stops them.

The save version stays 54: the army baseline is an optional key, set on the
first day when a save lacks it.

## D-049: Battles without a grid, and new battle models (2026-12-22)

Jadyn: "We can probably lose the blocky models and grid movement in the
tactical view as well. Turns should take moves, but the grid is a little
absurd."

- **Movement is a distance, not a number of tiles.** Battles stay turn-based
  with 2 AP. One AP buys a stretch of movement (`Unit::mobility`), spent in
  any direction and in as many legs as the player likes; what is left stays
  usable until the unit shoots or the turn ends. Reach and paths come from an
  any-angle search over a fine hidden raster, checked against the real shape
  of walls, bags and trunks (`gsg/tactical/ground.hpp`). Tiles remain only as
  the way maps are generated.
- **Cover, sight and blasts are measured.** Cover comes from what stands
  within reach of the soldier on the side the shot comes from. Sight uses
  three rays across the shoulders. Grenades have a radius. Moving near cover
  snaps to it, so the player doesn't have to be exact.
- **What the player sees.** A smooth outline round the ground the unit can
  reach and still act from, a fainter one for its full reach, a dashed path,
  shields on usable cover, and distances in metres.
- **Balance.** Over 540 auto-resolved battles attackers win 86% (89% with the
  grid) in 4.6 turns (4.7). A resolve takes about twice as long as before
  (roughly 67 ms on the build container).
- **Models.** Soldiers are posed on a small skeleton (standing, kneeling,
  running, falling, weapon up or lowered) and skinned with smooth bodies,
  kit and weapons for their role. Vehicles are a BMP-2, BTR-60, T-72 and
  pickup with gunner, with bevelled plates, running gear and turrets that turn
  to aim. All built in code (`shape.hpp`, `soldier_model.cpp`,
  `vehicle_models.cpp`), no imported assets. At battle distance they use about
  2,000 triangles a soldier and up to 9,000 a vehicle; closest zoom uses the
  full version. A model is rebuilt only when its pose changes.
- **Plants and crates.** Trees, palms and bushes have leaves instead of
  smooth blobs; crates are boarded and drums have rims.
- `gsg_tactical_model_shot` draws contact sheets of the models for checking.

## D-050: The battle screen in the game's own style (2026-12-22)

Jadyn: "Not bad, but we need the tactical view to reflect the ui changes weve
made across the game. Its far too jumbled and complicated leading to a
suboptimal gaming experience."

- **Same language as the war room.** Inter instead of the monospaced face,
  sentence case, plain words, dark cards with a thin edge, cyan for the
  player and red for the enemy, one main button. Laid out for 1280 x 720 and
  grown in quarter steps like the other screens. The panels are drawn from
  plain view structs in `src/tactical/src/battle_hud.*`.
- **Three things on screen.** Top: both sides as two bars with the number
  still standing, a mark where a side breaks and runs, and whose turn it is.
  Left: the squad as portraits with health, actions left and a badge for
  specialists. Bottom: the selected soldier and the orders, as on the map.
  The company strength and strategic feedback panels, the build and frame
  rate text, the squad list and the detail panel are gone. Auto-resolve and
  retreat are on the pause card.
- **A clear field.** No name plates. A small mark over each fighter, health
  only when hurt, hit chances over the enemies while aiming, and one tip for
  what a click would do ("Good cover, 7 m, 1 action left"). Shields show only
  around the spot under the pointer, control points only in the last five
  turns, when they decide the fight. The made-up background gunfire is gone:
  every shot on screen is a real one.
- **Pace.** A banner announces the player's and the enemy's turn. The others'
  turns play half again as fast, and `Enter` skips through them. The view
  comes back to the selected soldier when the player's turn starts.
- **Keys.** Orders have letters as on the map (`M` `F` `P` `W` `G` `H` `R`);
  `1` to `7` still work.

## D-051: Spy networks and reputation (2026-12-22)

*Decided for Jadyn while away.* Countries build spy networks that take about a
year to grow, warn of a crisis before it opens, and can steal technology, leak
war plans, sabotage or stir up unrest, each with its odds shown first. Getting
caught, breaking an agreement or attacking without cause costs reputation, one
number that every AI country reads and that takes years to recover. AI
countries spy only on the player for now. Full note:
`docs/decisions/2026-12-22-spy-networks-and-reputation.md`. Reopen when AI
countries should spy on each other, or once playtests can set the odds.

## D-052: Nuclear weapons deter, and cost everything to use (2026-12-22)

*Decided for Jadyn while away.* The nine arsenals of 2026 are in the game, from
published estimates. They shield their owners and, less, their allies when an AI
country weighs a war. Any country with the industry can build its own over years,
in secret, at the risk of being found out. Using them is answered in kind and
ends every alliance. An AI country goes first only when the player is
overrunning it, and the risk is shown. Full note:
`docs/decisions/2026-12-22-nuclear-deterrence.md`. Reopen when alliances are in
the starting data, or when AI countries should use them on each other.

## D-053: The Security Council votes and the IMF lends (2026-12-22)

*Decided for Jadyn while away.* The council starts with its real members, five
of them with a veto, and seats rotate every January. A country can only be
brought up for something it did. Nine votes condemn it, put it under sanctions,
or allow a war on it without the reputation cost. The screen shows how each
member would vote and why it fails, and the player can lobby, run for a seat, or
veto. A country that runs out of money can borrow from the IMF on two years of
budget terms. AI countries bring resolutions only against the player for now.
Full note: `docs/decisions/2026-12-22-world-bodies.md`. Reopen when AI countries
should accuse each other, or once playtests can set the numbers.

## D-054: What sets the game apart, civil war first (2026-12-22)

Jadyn agreed to four ideas for standing out from SuperPower 3, Red Lines and
Systemic War, and to build civil war first:

1. Civil war is the signature: a region your policies wrecked rebels, and you
   fight your own people in its towns.
2. Policy shows up in battle (ammunition, morale).
3. Battles hit home (approval, elections, allies).
4. After a war the game tells the story back, from the first decision to the end.

Civil war goes first because it builds on what is already here: the five unrest
stages, rebels as a force (D-019) and the squad battles. The wording is in
`docs/DESIGN.md`, "What sets it apart".

**Not decided:** what the squad view is for, and whether skipping it should
cost something. Those are listed in `docs/DESIGN.md` as open ideas. Don't build
on them until Jadyn picks. (Jadyn has since settled that the player builds up
whole companies, not one elite squad.)

`docs/DESIGN.md` comes from the `audit/claude-infra` branch, without its
status tables, which described the code on Dec 17.

## D-055: Companies you build up, favor and can lose (2026-12-22)

**What Jadyn decided (Dec 22).** The player builds up whole companies, not one
elite squad. How good a company is depends on how well the country has been
built. There are tiers, so one can get attached to a company, move it around the
map and feel its loss. More can be poured into one company at the expense of the
others. Vehicles and units come at different price points, perhaps with the kind
of research and design SuperPower has. Gear can also be bought from other
countries, depending on relations with them.

**Proposals, not yet confirmed.** Everything below is a first version to play and
change. All numbers are in `data/world/rules/tuning.csv` (`CompanyParams`) and
`data/world/rules/equipment.csv`.

- **Four tiers** read from a company's experience: Militia, Regular (20%),
  Veteran (50%) and Elite (80%).
- **The country sets the floor.** Schools and public trust decide what recruits
  bring and how far peacetime training goes. Training stops at Regular: Veteran
  and Elite are earned in battle only.
- **Favorites cost the others.** A country trains only so much a day, shared among
  its companies. A favored company takes three shares and the pick of recruits.
  Nothing is added, so favoring every company is the same as favoring none.
- **Three price points per unit type.** Cheap, standard and modern sets, one choice
  for each unit type in a company. Standard is `units.csv` unchanged, so nothing
  moves for a company nobody re-equips. Learning new gear takes it out of action.
- **Modern sets are scarce.** Industry decides how many a country keeps in service
  (industrial depth times size squared; at the start about 35 for China, 17 for the USA,
  16 for Germany, 2 for Ghana). Past that, a company can only take them over from another
  one, which gets the old sets back. Licences raise the limit, and sets bought
  abroad don't count against it.
- **Refilling dilutes.** Recruits fill the ranks quickly but pull the average
  experience down, and a company can drop a tier.
- **Loss has weight.** A company that is wiped out is gone with its name and
  record. Losing a Veteran or Elite one raises war exhaustion and lowers the
  morale of the others. The news list says who was lost and what they had done.

**On screen.** Tier and chevrons on the unit bar and under both names on the
battle card. A Company card (`K`) holds the record, the way to the next tier,
Favor, Refill and the equipment choices. The recruiting card has one switch for
the price point. The Military page lists the companies, best first.

**Doctrine.** The army's doctrine follows its companies' experience. Drill alone
no longer raises it past the default: a company counts for more only once it has
fought or is a Veteran. Without that rule, peacetime training moved milestones by
months.

**AI countries** follow the same rules: they refill, favor their most experienced
company and modernize it in peacetime while the treasury holds twenty times the
price.

**Saves.** Version 54 with optional keys; older saves load with standard gear and
no records.

**Next.** A vehicle designer: research opens generations, and the player trades
firepower, armor and speed within a budget. Designs become rows beside the ones
in `equipment.csv`.

## D-056: Civil war is fought town by town, over what caused it (2026-12-22)

The first idea of D-054. Before this a rebelling region was one passive force
that a single won battle ended, and the reason people rose was not kept.

- **Towns.** A region in revolt is fought over 3 or 4 places: its real towns
  (`data/world/roster/region_towns.csv`, 4,579 towns in 2,431 regions, Natural
  Earth), filled up with districts of the main one ("Kumo", "Gombe rail
  yards"). The rebels start with the outer half. Each battle is for one place, named on the map,
  the battle card and the squad battle, on town ground (rail yards are
  industrial).
- **Causes.** A region remembers what raised its unrest. While the main cause
  still hurts, people join the rebels and replace the fallen. Once it stops,
  nobody does, and support drains until the revolt fades. Fighting without
  fixing the cause only buys time.
- **Rebels.** Soldiers who changed sides plus locals, whose number follows
  unrest and population. They come for a company they outnumber. From the civil
  war stage they also attack every 8 days, are better organised and bring gun
  trucks. A place nobody defends just falls. An uprising left alone for 30 days
  digs in: a Regular company then loses about four attacks in ten, a Veteran one
  in seven. Experience counts for more in every battle to make that gap.
- **End.** Retaking the last place ends the revolt. A region can only secede
  when the rebels hold all of it.
- **Who rises first.** The same national policy lands harder on regions that are
  poorer, more jobless or war-damaged than the rest of the country. Without
  this all 37 Nigerian regions rose in the same week.

Rules and numbers are in `civil_war.hpp` (placeholders, in the tuning file).
Details: `docs/decisions/2026-12-22-civil-war.md`.

Changed on 2026-12-24 after playing civil wars to the end:

- **Squads get replacements.** The dead of the lead squad were never replaced, so a
  company of 100 could field one soldier. The company now fills their places, as far
  as it has the men: 8 soldiers from 56 men up, 4 at 28 or fewer. Survivors keep
  their names, wounds and experience.
- **A beaten company falls back to a calm region,** or stays where it is when there
  is none. It could land in the next revolt, or surrender over one town in a country
  of one region.
- **Locals fight without soldiers.** In a country whose army was spent, a revolt had
  no fighters: any company ended it on arrival, and left alone it never took a town.
- **The strongest company fights** when several are in a region, and the rebels count
  all of them before they attack. A company in training or told to defend does not
  start battles.
- **Losing every region is a defeat.** The news said the revolts had faded, and
  approval went back to normal for free. It now says the rebels overthrew the
  government, and costs what a lost election does (D-040).

## D-057: Military reach guards allies and trade routes (2026-12-22)

The notes ask for military strength that compounds into force projection and
corridor control. Until now power projection only calmed unrest at home.

A country that projects power (Forward Basing, or a credible deterrent) now
counts for more when an AI weighs attacking its ally: 80% of its army instead of
50%. It also keeps trade routes open for itself and its allies: 15% more of any
newly blocked trade still gets through, on top of Strategic Reserves and
Sanction-resistant. The Trade page says who guards the routes.

There is no map of sea lanes or straits. The sim has no trade routes to place on
one, so control is a national property, not a place. Reopen this if routes are
modelled. (D-064 adds them.)

**Key suppliers, corrected.** D-048 counted world output of a resource as at least
10% of what every deposit could give. At the start of a game nothing is built, so
four countries became Indispensable suppliers within 105 days on their first
wells and mines. The floor is now 30% (`k_site_world_floor`): over two years of
default play only Russia gets there, after seven months of building oil.

The small-country proof now checks deterrence too: with one ally every land
neighbour is deterred from attacking the built-up Estonia, and in the control
at least one is not.

## D-058: Armies start at their real size and follow the military budget (2026-12-22)

An army used to grow toward 40 points per region at a full budget, whatever its
sourced troop numbers were. Region counts are map detail, not strength: with 83
regions, Russia went from 1.45 million soldiers to 28.9 million within a year of
default play. No ally could deter that, so small countries had no answer to a
large neighbour.

- **Size.** `InertiaState` keeps the starting army, as a share of the people, and
  the budget that paid for it (optional save key `army_base`). A budget held still
  keeps that army; twice the budget supports twice the army. It is built or stood
  down at 0.5% of the starting army a day (`k_army_build_rate`), for the player
  and AI countries alike. A country with no army can raise one from 0.1% of its
  people.
- **Cost.** The budget lines were tuned for the old sizes, so upkeep counts an
  army relative to its starting one. The starting army costs what it did.
- **AI budgets.** An AI's peacetime military budget is the one its country
  started with, not one shared default. Cuts and build-ups are in proportion to it, and a
  deficit cuts it half as hard as before.
- **Older saves** start from the army they hold when loaded.

Measured over four years of default play, seed 1: Russia stays between 1.4 and
1.6 million soldiers, and AI countries declare 19 wars against 22 before. The
five-year bounds hold unchanged. Placeholder worlds without sourced troops, and
breakaway countries, keep the old rule.
Screens show armies in soldiers ("1.4M"), no longer in points of 10,000.

## D-059: Real shortages and surpluses (2026-12-23)

Every country made more food, energy and materials than it used. In a two-year
game as France all 195 were past 120 days of stock by day 180, which is where
governments stop buying, so goods deals dried up after four months.

- **Output follows the land.** In a new game a country makes `base + gain ·
  richness ^ power` of its own use: food from arable land per person, energy from
  oil and gas, materials from minerals and timber (`region_geo.csv`). The part
  above the base sits in the regions that hold the land or deposit, so taking an
  oil region takes its energy. France makes 1.5 times its food and half its
  energy; Saudi Arabia, Russia and Norway live off energy; Japan and Korea are
  short of everything. All figures are `GoodsParams` in `tuning.csv`, and they
  are game estimates like the deposits they come from.
- **Ways out.** The matching program adds up to 50% output, each resource site
  level 10% in its region, and infrastructure and research raise everything.
- **One national store**, shared by population and full at 180 days.
- **Private trade is fair.** It used to empty the first country in the list.
  Buyers now draw on every seller open to them, by what each has spare and how
  friendly it is, and a seller with too many orders fills the same share of each.
  Sellers keep 30 days.
- **Living on the market costs a little.** Private imports hold a country at 0.95
  days, just under the one-day shortage line. A government deal lifts it. With
  every partner cut off, Japan's economy ends two years about 10% smaller than
  with trade open.
- **Armies** check food, fuel and ammunition against a day of the country's use,
  not a flat 100 a region, which would have starved countries of small regions.
- **Saves** gain two optional keys (`goods_yield`, `domestic_prices`); the version
  stays 54. Raised prices feed the next day's inflation, so a save now keeps them.
  Older saves keep the old even output.

Measured with `gsg_diag_balance --years 5`, which now prints this table: 0 of 195
countries break a bound in any year, with the bounds unchanged. At the end of year
five 81 countries are short of food, 135 of energy and 113 of materials, 55 to 107
can sell each good, and the world makes about 11% more than it uses. That margin is
deliberate: shortages should come from who will trade with whom, not from a world
that runs dry.

Reopen when use per person differs between rich and poor countries (today it is
the same everywhere, so rich importers look less dependent than they are), or when
coal is split from minerals: it counts as a material here, not as energy.

## D-060: The Trade page becomes a market (2026-12-22)

Jadyn: "you can trade with other nations dependant upon your relationship with
them. We should whip up a whole marketplace tab. Could also include
tech/vehicles/specialized units in the trade area. Tie those together somehow."

**Decided (Jadyn):** a marketplace tab, trade that depends on the relationship,
and tech, vehicles and specialized units traded there alongside goods.

**Proposal** (Claude's, built this way until Jadyn says otherwise):

- **One place to trade.** The Market replaces the Trade page, and the country
  menu's buy and sell rows become one that opens the market on that country.
- **Four terms.** Closed (war, sanctions, cold relations, or fighting the
  seller's friend), stranger (equipment at a 25% markup), partner (a trade
  agreement or relations of 0.35: list price, troops and trainers), ally (10%
  less, and licences).
- **Dependence.** Foreign equipment needs the seller's spare parts. Fall out
  with the seller and those sets lose up to half their strength over 120 days.
  A licence ends that.
- **Same rules for everyone.** AI countries buy goods, equipment, trainers,
  licences and troops from each other. They never sell to or buy from the
  player unasked.

Strangers sell modern sets, not older ones as first proposed: every country can
already build basic and standard sets (D-055), so nobody would buy them.

Full note: `docs/decisions/2026-12-22-market.md`. Designs are traded since D-062.
Reopen when AI countries should ask the player for arms.

## D-061: AI countries answer crises too (2026-12-23)

The design notes let any threatened country lower a grievance, not only the
player. AI countries now answer once per crisis with the player's own moves and
prices, picked by what lowers the chance of war most and by their government's
character. An ally promises to fight when that alone stops the attack, the
player's allies included. Extends D-045; wars between AI countries fall from
about 20 to about 12 in four years. Reopen when wars feel too rare.

## D-062: Vehicles the player designs (2026-12-22)

**What Jadyn decided (Dec 22).** Various vehicles at different price points, or
the kind of research and design SuperPower has. D-055 is the first half, this is
the second.

**Proposals, not yet confirmed.** All numbers are in
`data/world/rules/tuning.csv` (`DesignParams`).

- **Three traits, few points.** A design is a tank, carrier, artillery piece or
  scout car with 1 to 5 points each in firepower, armor and speed. Nine points
  make the ordinary vehicle of its generation. Each point more or less moves one
  trait by 15% (speed 12%). A point more costs 10%, a point less saves 5%, so the
  choice is what to give up, or how much to save. At 10% both ways a stripped-down
  modern tank beat the standard one and cost less. Build time follows the price.
- **Research opens generations.** Weapons research is the research level plus a
  part for industry and size. It opens modern designs at 0.45, which the USA,
  China, South Korea and Germany have at the start, and next-generation ones at
  1.0, which nobody has. Research past the threshold adds up to three points.
- **Next-gen exists only as designs.** It is 30% stronger than modern equipment at
  half again the price, so long-run research spending ends in something no price
  can buy at the start.
- **Money and time.** Development costs ten sets of the design and takes 180 to
  360 days for a modern one, faster with more research spending. A country works
  on one design at a time and keeps three per vehicle type. Retiring one leaves
  its sets in service.
- **Modern and next-gen designs count against the modern set limit** of D-055.
- **Names** come from what the design is best at ("Hammer 2" is a firepower
  tank), so a name says something at a glance.
- **AI countries** develop a design for the vehicle they use most when research
  opens a generation they have none in, and equip their best company with it. Spare
  sets, built or bought, go to the other companies. Each one builds for firepower
  or for armor and gives up speed for it.

**How it is stored.** A design's id says everything about it
(`USA:tank:3:532:2`), so depots, refits, licences and the market take it like any
row of `equipment.csv`. The world keeps only its progress and whether it was
retired. Saves stay at version 54 with optional keys.

**On screen.** A Design card (`N`) on the map's command bar. Finished designs
appear on the Company card and as "Yours" when recruiting.

**On the market (proposal, extends D-060).** A country with an export industry
sells its finished designs like ordinary modern sets, and licenses them to allies.
The buyer gets spare parts from the designer only, and a licence is for its own use.
A retired design is sold from the depots only. AI countries buy the best they can
afford when it is at least 10% stronger than what they have (`k_ai_upgrade`), and
skip what their own industry can match. The page keeps one card for each
unit type, with every country's designs as rows inside it, so it reads the same
with two designs or forty.

## D-063: Deficits are borrowed, and the treasury keeps a reserve (2026-12-23)

Starting budgets run a planned deficit: inflation and growth shrink old debt, so
a country can borrow a little each year and keep the same debt to GDP. But the
deficit came out of cash first and became debt only at zero. With a player who
changed nothing, Japan's $177B was gone in about 275 days, and 70 of 195
countries were at zero within two years. A surplus went to debt first, so money
once spent never came back either.

- **Rule.** Calibrated countries hold a reserve of 5% of GDP
  (`k_starting_cash_share`, the cash they start with). While cash is under it,
  the day's deficit is borrowed, and a surplus fills the reserve before it pays
  debt. Cash above the reserve is used before borrowing.
- **Player spending stays spent.** Only the budget is refinanced. Orders, aid
  and unit upkeep still come out of cash.
- **Shown to the player.** The Treasury card says "borrowing $X a year" while
  the deficit is borrowed.
- **Runaway debt.** The reserve shrinks as debt to GDP climbs over its start and
  is gone at 5% above it (`k_reserve_debt_drift`), so such a country spends its
  cash instead of paying interest to hold it. Without this, Bahrain passed the
  five-year debt limit (10% over its start). Its data gives it tax revenue of
  2.8% of GDP, without oil income, so it has almost no spending to cut. With it,
  Bahrain ends at 1.77 of GDP against a limit of 1.79. The limits are unchanged.

Measured with a player who changes nothing: Japan holds $178B for two years and
its debt goes from 1.99 to 1.95 of GDP. Four island states (Antigua and
Barbuda, Nauru, Palau and Tuvalu) still run out, because their starting
units cost more than they can pay.

This does what D-014 left open. Its gain of 10 is kept: no country needs a
weaker brake now, and Bahrain is still close to its limit.

## D-064: Trade takes sea lanes, and straits can be closed (2026-12-23)

The notes ask for trade routes and corridors that a country can hold or lose.
D-057 left them out because nothing in the sim was a place at sea.

- **Lanes.** `data/world/roster/sea_lanes.csv` holds hand-drawn lanes between
  points at sea, bent to stay off the real coasts, and the points each country's
  trade leaves from. Landlocked countries use a neighbour's port. Each pair of
  countries trades by the shortest way; a kilometre overland counts as five by
  sea (`k_land_cost`). The ways are worked out once, when the map loads.
- **Straits.** Eight can be held: the Danish and Turkish Straits, Gibraltar, Suez,
  Bab el-Mandeb, Hormuz, Malacca and Panama. The holder is the strongest army
  among the countries on the shore, or an ally of one that projects power, at 80%
  of its army. Take the shore and you hold the strait.
- **Closing.** A strait is closed to every country at war with its holder, unless
  that country, or an ally that projects power, brings the stronger army and forces it
  open.
- **Cost.** Trade between two countries drops by the share its way gets longer
  (`k_detour_loss` 1.0), and stops when there is no other way. Germany loses about
  a third of its trade with China when Suez closes; Kuwait loses all of it with
  Japan when Hormuz does. It counts as blocked trade, so diversion, reserves and
  recovery work as they do for sanctions. Private orders for food, energy and
  materials (D-059) follow the same rule: a longer route carries that much less of
  what the buyer needs. Other sellers can fill the gap; a lone seller cannot.
- **On the map.** The globe shows the lanes the player's trade takes, wider where more of
  it passes, and a marker on each strait in the color of its holder. Pointing at
  one tells who holds it and how much of the player's trade needs it. A closed one is
  red, is in the news list, and the lanes visibly go around it.

Nothing is saved: holders and closures follow from who owns the shores and who
is at war. Four years of default play (seed 1) come out as before, 20 wars and
the same world output, because AI countries rarely fight a strait's holder.

Navies are not modelled, so army strength stands in for control of the water.
Reopen when ships exist.

## D-065: Days are worked out off the drawing thread (2026-12-23)

Month speed asks for 30 days a second. A day took about 75 ms on the thread that
draws and reads input, so the window froze for seconds at a time and never caught
up.

- **A second thread.** `DayRunner` works out one day at a time on a copy of the
  world. The window picks up a finished day between two frames and never waits
  for one.
- **The calendar gives way, not the picture.** When days take longer than the
  speed allows, the date moves slower. At most two days are ever owed.
- **Orders come first.** A click or a key press drops the day under way, which is
  worked out again from the world with the order in it. The same choices from the
  same save still give the same result. Code that changes the world in any other
  way (a drag, typed text, a timer) must call `day_runner.abandon()` first, or its
  change is lost.

A day is also about seven times cheaper. Countries are found by hash, not by walking
the list, and each step gathers every country's regions once. Saves after 1,100 days
are the same, byte for byte.

Reopen if a day takes longer than about 30 ms on a player's PC: the date then falls
behind month speed.

## D-066: A frame only draws the outlines that can be seen (2026-12-23)

The region outlines hold 63.7 million points, 3.8 million of them in Ontario with
its 37,206 islets. A revolt or a battle walked the whole outline on every frame: in
Ontario that took 33 seconds a frame on the test machine, and war damage across
Canada took three. The first sight of a crisis over a long border froze the window
for about a second on a player's PC.

- **Two ways to draw an outline.** `RegionShapes` gives a region's rings for a
  highlight or a tint, `SharedBorders` the border between two regions. Both leave
  out what is off the screen, past the horizon or too small to see, and keep what
  they worked out for the next frame. Code that runs every frame uses these and
  never walks `MapPlaces::regions` itself.
- **Islets need not show.** A highlight skips rings under 8 pixels, unless there
  is little else of the region to see.
- **Lines get coarser from higher up**, by about one to three pixels.

Nothing the simulation does depends on this.

## D-067: The map draws thinned borders (2026-12-23)

The border data has 19.5 million points for the countries and 63.7 million for the
regions, one every few metres of coast. The globe drew every country point on every
frame, a click on a long coast built a highlight of up to 880 MB on the window's
thread, and the copies made for drawing took about 1.5 GB of memory.

- **Points go by distance.** `thin_outline` leaves out the points that a straight
  line passes closely enough. The border data itself stays whole, and the region
  under the mouse is still found with all of it.
- **The globe's lines are within 200 m**, a third of a pixel on a 4K screen where
  they show. That takes 1.06 million points for the countries.
- **A highlight is within 5 m and has at most 250,000 points.** The 56 outlines that
  have more are thinned while the game loads, the rest on the click.
- **The tint follows its outline to about a pixel** with the whole country in view.

Reopen if the globe's lines should also show below 1,600 km: they need a smaller
distance there.

## D-068: The game keeps the borders once (2026-12-23)

The game held the border data as loaded, in doubles, and next to it every region's
outline in floats for drawing. With their indexes that was 2.1 GB, on a player's PC that
had about 2 GB left with the game running. Once loaded, the doubles did little but tell
which region a point is in. That walked every point of the outlines around it, 19 ms
near Ottawa, twice on every frame of the region view.

- **One copy, in floats.** `MapPlaces` takes the outlines out of the data while it
  loads and is the only place that holds them. A float is within a metre, less than
  the surveys. The map, highlights, the region under the mouse and shared borders all
  read this copy, so new code must not keep a `borders::Dataset` around.
- **Lookups skip most of an outline.** `OutlineIndex` keeps the latitudes that every
  64 points of a ring pass, so near Ottawa it takes 0.02 ms.
- **Only regions of several parts are joined.** Loading used to rebuild all 3,408
  outlines to drop borders inside them. Omusati in Namibia is the only one with any.

The borders now take 0.8 GB, and at most 1.4 GB while loading instead of 2.9 GB.

The answers are the same but for points within about 3 m of a border and for Tiran
island. The data gives it, and Sanafir next to it, to both Egypt and Saudi Arabia with
the same outline. Both now go to Egypt, where Tiran went to Saudi Arabia before.

Reopen if something needs the borders to better than a metre.

## D-069: Ground is loaded off the window's thread (2026-12-23)

In the region view the coasts and state lines around the camera come as a patch of
ground, and zooming out goes through several of them. Close up there are pictures of
the ground too. Both were made in the background, but the window's thread then copied
up to 50 MB and waited for the graphics card four to six times. For a patch it also
turned the outlines into up to 180,000 lines. The pictures were made on every core, so
the window had to wait for a core as well. On a player's PC single frames of a zoom-out
took 150 to 200 ms. These are the likely causes, but they could only be measured on a
test machine without a graphics card.

- **Ground arrives whole.** `GroundLoader` runs in the background too, with a queue of
  its own on the graphics card, and returns when everything is there. The window only
  swaps the finished ground in. New ground should take the same way.
- **One patch and one picture are on the card.** Coming back to an earlier place loads
  its picture again, and the ground is drawn without it until then.
- **The window goes first.** Threads that make ground call `give_way_to_window`, which
  lowers their priority on Windows.

Reopen if single frames in the region view still take more than 50 ms on a player's PC.

## D-070: Bought missiles can be launched (2026-12-24)

Jadyn bought missiles on the market and could not launch them: Smart missiles and
Guided rockets were only equipment for a company's platoons. Spare sets can now be
fired (`gsg/sim/missiles.hpp`). The numbers are a proposal, in `MissileParams`.

- **From the map.** In a war, right-click a state the enemy holds. The menu has a line
  for each missile the player owns, and says why when it can't be launched.
- **Smart missiles hit troops.** The strongest enemy company in the state loses a fifth
  of its men and vehicles, or the garrison does where no company stands. They reach
  400 km, from a region the player holds or one of the player's companies.
- **Guided rockets wreck the state,** its output and infrastructure, and tire the enemy
  of the war. They reach 1,200 km.
- **One set, one launch.** A neighbouring state is always in reach. Missiles never wipe
  a company out and do less to ruins, so ground still has to be taken by troops.

AI countries don't launch any yet. Nuclear strikes (D-052) stay separate. The save
format is unchanged: the depots, losses and damage were in it already.

## D-071: Small countries get something to do (2026-12-24)

Starting as each of the 195 countries showed that the smallest had no move left: Tuvalu's
army cost 18% of its GDP a year and its cash was gone in months, the cheapest thing it
could build cost 13 times its cash, and 32 countries had no site that would pay for itself
within ten years. A player there could only wait.

- **Armies they can pay for.** A starting army is cut until it costs 1% of GDP a year: cheap
  weapons first, then fewer platoons, down to one. Tuvalu's last platoon still costs 3.5%.
  Only ten countries change.
- **Small sites.** Under about $1.9B of GDP, a site shrinks with the economy, price and
  income alike (`site_scale`), so the first farm costs about 2% of GDP. Larger countries
  build what they did.
- **Tourism.** A sixth kind of site, only for the 32 countries whose other sites hardly pay,
  such as the Bahamas and Seychelles. About a third of their regions
  have it. Like the other deposits it is a game estimate made by `build_region_geo.py`, not
  a measurement. Older saves load with none built.
- **Asking for aid.** A country can ask an economy 100 times its size for 2% of its own GDP,
  at most $50M. It takes relations of 0.2 and costs one point of political capital and 0.1 of
  relations. Political capital grows by about one and a half points a year, and laws compete
  for it, so it cannot be farmed.
- **Sending aid.** The smallest package was 10 treasury units, which was everything a poor
  country had. In the real world it is now 0.5% of GDP for everyone.
- **Offers from nearby.** Equal offers of goods went out in alphabetical order, so the
  Bahamas heard from Angola, Albania and Argentina. Nearer capitals now go first: Cuba, the
  Dominican Republic and the United States.

Not solved: the Vatican has no shape on the region map, so it has no sites and its company
cannot march. Islands reach others on ships (D-072). Reopen the numbers when the yearly
income of trade agreements changes.

## D-072: Companies cross water on ships (2026-12-24)

Jadyn: islands such as the Bahamas had no way to start a war or send units to other
countries. Marches follow region borders, so 20 countries could reach nobody, and many
could not reach their own islands. All numbers are a proposal, in `ships.csv` and
`NavalParams`.

- **Ordering it.** The same order as a march. Where no road leads, the company goes to
  the port that gets it there soonest, a fleet with room fetches it and lands it at the
  best port, and it marches on from there. Companies bound for one landing share a fleet.
- **Room.** Carriers come in four tiers: transport boat (6 units, $3M), landing craft
  (16, $20M), landing ship (40, $150M) and assault ship (100, $900M). A unit with
  vehicles takes two, scout cars one. Warships carry nobody: patrol boat, frigate,
  destroyer. The two top classes need the industry that builds modern equipment.
- **Starting fleets.** Every country with a port gets one, by population and weight. The
  smallest get a boat that carries a small company. Older saves get theirs on the
  first day.
- **Fighting at sea.** Fleets at war fight within 120 km of each other if either has
  warships. Warships go down before the transports they guard, and men without room
  left drown. The loser runs for port, where ships repair.
- **Supply.** Transports lying off a coast supply it, and ground held overseas is
  supplied while its owner has transports. Enemy warships off its ports stop that.
  A company beaten on a beach goes back aboard.
- **The way there.** Ships find their way on a grid of the real coasts
  (`sea_grid.txt`, 0.2 degrees). Straits closed to a country (D-064) are closed to its
  ships, so they go round or stay home.
- **AI.** A country at war with nobody it can reach by land lands its spare companies on
  the weakest shore, and buys ships when it has too few. AI countries still start wars
  only across land borders, or for an ally.

Fleets are saved under optional keys, so the save format stays the same. Straits are
still held by the strongest army on the shore, not by ships.

## D-073: The player's budget has a memory, and debt is on screen (2026-12-24)

Jadyn paid off the debt in a few poor years, then raised taxes and spending and
"started making bank", with no consequence and no way to see the debt. Replaying it
(`gsg_diag_policy`) showed why it always worked:

- The debt brake (D-014) cut the price of spending, not the services. Sliders kept
  their full effect, so a budget got cheaper for good each time debt rose.
- Tax was a share of GDP, and roads and research raised it a second time, so the
  surplus grew past 40% of GDP.
- Sliders worked in full the day they moved and nobody remembered where they had
  been. 70% tax cost almost nothing, and years without schools barely showed.

The country the player runs now has a memory (`gsg/sim/fiscal.hpp`). The numbers are a
proposal, in `FiscalParams`:

- **People compare with what they are used to.** Higher taxes and lost services cost
  approval and add unrest. A tax rise takes about 3 years to accept, a cut service 4.
  Better services are taken for granted after 1.
- **Taxes leak.** Collection climbs 25 points a year. Past 50%, part of the money is
  hidden and private investment falls.
- **Spending takes time.** A program grows 50 points a year and a cut works at once.
  Paying for more than is built adds inflation.
- **Lenders force real cuts.** Past 110% of the starting debt/GDP (60% at the least, 15
  points more with the Fiscal Rule) services shrink by up to 5% a month, down to 60%.
  They come back once debt is under the limit. Lenders wait while the country is at war.
- **The army is paid on credit until then.** An empty treasury alone costs no morale: the
  bill is borrowed the next morning. While lenders cut the budget and there is no cash,
  the army gets the same share of its pay, and morale settles as many points lower as the
  pay is short (70% pay: morale 40%, not 70%). It used to drop to 0 in four months of
  empty treasury, whoever lent. The company card shows morale, and the unit bar and the
  debt notice say when pay is cut.
- **A lost election undoes the budget:** taxes and services go back to what people are
  used to.

On screen: debt in the top bar; a Debt card on the Policy page with what adds to it, when
lenders step in and when it is paid off; what taxes and cuts cost in approval; and slider
bars filled up to what works today. The clock stops, also at month speed, when lenders
start cutting, when strikes over the budget start, and when a vote is lost or about to be.

France over 5 years, before and after:

| Plan | Before | After |
| --- | --- | --- |
| Three lean years, then 70% tax and high spending | surplus of 23% of GDP | debt 83%, then back to 113%; 15% interest; voted out |
| 70% tax, nothing else | debt 118% to 32%, approval 49% | debt 118% to 96%, approval 36% at worst, voted out |
| 60% tax and 45% spending, reached over a year | not run | debt 118% to 100%, approval 40% at worst, voted out in year 4 |
| Nothing | not run | debt 118% to 112%, approval 45% |

AI governments move their sliders in a narrow band and keep the old rules, brake included,
so default play and the proofs are unchanged. The memory is saved under an optional key:
the save version stays, and an older save starts it from the sliders as they stand.
