# Inertia and compounded accomplishment: architecture RFC

Status: **draft for approval**. No game code changes with this document, and no
implementation work starts until it is approved (directive section 5).

Source: Jadyn's "Systems Design Directive: Inertia & Compounded
Accomplishment" (2026-12-20). Audited on `integration/playable-build` at
`6bf0f79` (after PRs #78, #87, #89), with the open PRs #82, #88, #90 and #91 at
their current heads. File and line references are to that tree unless a PR is
named.

The thesis in four lines (this is also the header every worker brief starts with):

1. Flows become stocks with build lag and slow decay; thresholds become ratchets.
2. Three non-fungible engines (economy, legitimacy, military) share one finite
   national bandwidth, so cash cannot buy everything.
3. Size is physics: big countries have mass and turn slowly, small ones turn fast.
4. The passive world stays in equilibrium, determinism and saves stay exact,
   and baseline CI stays green.

---

## 1. Equilibrium and dominance audit

Five places where the game reverts to baseline too fast, lets money substitute
for everything, scales size linearly, or keeps battles away from the macro
trajectory. Measurements use `gsg_headless` built from `6bf0f79` on Linux, real
roster, seed default, the player set to the country measured.

### F1. Program spending is a flow that the output gap erases within months

- Regional GDP gets three demand terms straight from the slider values, not
  from anything accumulated: `program` (mean of infrastructure, education,
  healthcare, research and agriculture sliders, `src/sim/src/world_gdp.cpp:63-77`,
  applied at `:139`), the sector spend index (`:140-142`) and the trend term
  (`:144-163`, also slider values).
- Once a country is calibrated, those demand terms open an output gap that
  `d_close` pulls back at `MacroParams::k_gap_closing` = 1.2 a year
  (`src/sim/include/gsg/sim/macro.hpp:70`, applied at `world_gdp.cpp:206`). The
  code says so: "Demand terms (spending, programs, sectors, trend, real rate)
  stay as flows; they open a gap that the closing term and the Taylor rule pull
  back" (`world_gdp.cpp:169-171`).
- The stocks that do accumulate are kept out of output. Regional education and
  healthcare build up (`world_economy.cpp:449-453`, decay 0.00005 a day,
  `world_state.hpp:847-853`), but their level terms are zeroed
  (`world_gdp.cpp:184-193`, "They join the level channel once those systems get
  calibrated dynamics", ECONOMY_PLAN stage 7). Only private capital `K`
  (5% depreciation, `world_macro.cpp:96-100`), infrastructure and
  `research_level` persist.

Measured (USA): education, healthcare, research and infrastructure sliders at 1
for two years, then back to their starting levels.

| Day after the cut | GDP, cut path | GDP, kept at 1 | Passive run |
|---|---|---|---|
| 0 (day 730) | 7,461.5 | 7,461.5 | 6,565.6 |
| 90 | 7,285.7 (−2.4%) | 7,480.4 | |
| 180 | 7,187.0 | 7,519.8 | |
| 365 | 7,144.9 | 7,662.3 | 6,653.5 |

Two years of maximum effort built a 13.6% lead. Cutting it lost 2.4% of GDP in
the first quarter with no shock at all, and 45% of the lead was gone within a
year. That is the thermostat the directive describes.

### F2. Readiness, unrest, relations and alliances all snap back

- **Readiness** moves 0.01 a day toward its slider target
  (`world_economy.cpp:310-312`, `k_readiness_step`, `world_state.hpp:696`), so a
  military that has been ready for a decade loses it in about 100 days of lower
  spending.
- **Unrest** recovers toward baseline by at least 1% of the gap a day
  (`k_unrest_recover_rate`, `world_state.hpp:653`, `world_society.cpp:61`).
  Every crisis heals on the same clock, whatever the state's record.
- **Relations** decay toward 0 at 0.0005 a day whenever neither side pushes a
  stance (`world_diplomacy.cpp:273-281`, `k_relation_decay_step`,
  `world_state.hpp:1017`).
- **Alliances** form on the first day both stances reach 0.5 and break on the
  first day either drops below it (`world_diplomacy.cpp:297-309`). A 30-year
  alliance has no more weight than one made yesterday.
- **The player's sliders jump instantly** (`set_research_spending` and its
  siblings just assign, `world_state.cpp:401-409`; each click moves 0.05,
  `blank_main.cpp:962`). AI governments move at most 0.02 a day
  (`world_ai.cpp:72-80`, `k_ai_slider_step`, `world_state.hpp:966`). The
  player is the only actor without friction.

### F3. Cash and debt substitute for everything; there is no shared bandwidth

- Every cost is paid from the treasury, and anything unpaid quietly becomes debt
  (`world_economy.cpp:319-381`). Nothing else limits how many programs run at
  once: no labour, no political tolerance, no administrative capacity.
- Measured: the same four investment sliders at 1 for two years raised GDP in
  every country tried and **lowered** debt in every one, compared with the
  passive run.

  | Country | GDP vs passive | Debt vs passive |
  |---|---|---|
  | USA | +13.6% | 6,539 vs 7,671 |
  | China | +12.6% | 882 vs 969 |
  | UK | +15.8% | 1,692 vs 3,753 |
  | Estonia | +13.9% | 0 vs 435 |
  | Singapore | +10.3% | 9,866 vs 11,157 |

  Maxing everything has no blind spot. The best strategy is the same everywhere.
- Military money buys domestic calm: deterrence and projection above the
  baseline lower unrest every day (`world_economy.cpp:466-482`,
  `UnrestCause::Military`), a direct substitute for legitimacy.
- Stability spending removes unrest only on the days it is paid
  (`world_economy.cpp:464-465`); nothing builds.
- Companies, reinforcements and resource sites are bought with treasury alone
  (`forces.cpp:705-710`, `:756-761`, `:803-808`). A new company always starts at
  experience 0 (`forces.cpp:720`), whatever the army has been through.

### F4. Size scales linearly; nothing models mass or agility

- Program costs are `k · slider · owned · budget_scale` with
  `budget_scale = national_gdp / (reference · owned)`
  (`world_state.hpp:100-106`, `world_economy.cpp:285-300`), so cost is simply
  proportional to national GDP. Region count cancels out.
- Program gains are per-region daily constants (`world_economy.cpp:449-453`):
  the USA's education moves exactly as fast as Estonia's at the same slider.
  The table in F3 shows it: a 10-16% response everywhere, superpower or not.
- Laws, the only lever that could carry friction, are dormant (see F5).
- AI armies: at most 6 companies for every AI country (`k_ai_max_companies`,
  `forces.hpp:295`, `forces.cpp:1529`). #90 raises it to 4 plus one per 5
  points of army strength, capped at 12, which still puts China and Libya under
  the same ceiling.
- AI personality is a hash of the ISO code (`world_ai.cpp:84-95`), not the
  country's size, history or situation.

### F5. Battles, Laws and AI behaviour are disconnected from the macro path

- **Laws are dormant.** `GovernmentState` is not on `CountryState` and is not
  saved (`src/sim/include/gsg/sim/laws.hpp:29-34`). The catalogue is three
  placeholder laws that add flat slider deltas (`laws.cpp:11-21`). Nothing calls
  them outside `tests/test_laws.cpp`.
- **Battles reach the economy only through losses and captures.** On the
  integration tip a battle costs 0.001 army strength per dead soldier, moves
  morale, adds a flat 0.05 experience and may capture the region
  (`forces.cpp:1107-1160`). #82 adds wounds, a lead squad, battle-derived
  experience and infrastructure damage; #91 adds a Materials draw per lost
  vehicle. None of them feed a national stock, a peace decision or another
  country's behaviour.
- **AI policy looks only inward.** The only cross-country input to AI
  governments is "am I at war" (`world_ai.cpp:244-247`). Nobody reacts to a
  rising neighbour, a trading giant or a trusted democracy.
- **Wars end only at the capital, or on a timer.** On the tip an AI sues for
  peace only when its capital falls (`forces.cpp:1636-1643`). #90 adds peace
  after a fixed year between two AI countries (D-021). Neither depends on
  casualties, damage, Materials or money, so wars are either slogs or arbitrary.

### Open PRs: state and fit

| PR | What | Save | Decision | Base | State |
|---|---|---|---|---|---|
| #82 | Wounds, lead squad, battle experience, battle damage | v49 | D-020 | `293b29a` | Open, merges cleanly into the tip |
| #90 | AI war declarations with a reason, AI company cap | v50 | D-021 | Stacked on #82 | Open, merges cleanly |
| #91 | Lost vehicles cost Materials | v50 (no bump) | D-022 | Stacked on #90 | Open, merges cleanly |
| #88 | Region view free camera, no loading screen, states as regions | none (platform only) | none | `741791b` (before #78, #87, #89) | Draft, merges cleanly; still adding coastline imagery |

`git merge-tree` reports no textual conflicts for any of the four against the
tip. #88 predates #78 and #89, which also touched the region view at state
scale, so its WARP snapshots must be re-run on the merged tree.

---

## 2. State, coupling and Laws

### 2.1 Rules that keep this honest

- **Calibrate, then move** (ECONOMY_PLAN rule 2). Every new stock starts at the
  value its starting sliders sustain, using the same offset pattern stage 2 uses
  for unemployment and chronic unrest (`RegionState::unemployment_offset`,
  `chronic_unrest`). With default sliders and no player, every stock stays at
  its start, so the five-year baseline does not move.
- **Stocks move GDP through the level channel.** Each stock gets a term in
  `StructureTerms` (`macro.hpp`), and GDP moves by the term's change since
  yesterday (`world_gdp.cpp:176-208`). A stock that stops growing holds output
  where it is; only decay brings it down. The demand flows `d_program`,
  `d_sector` and `d_trend` shrink to a small short-run stimulus.
- **Pure functions, fixed order.** New maths lives in a new header
  `src/sim/include/gsg/sim/inertia.hpp` with pure functions like `industry.hpp`
  and `macro.hpp`, called from one new daily step in a new
  `src/sim/src/world_inertia.cpp`. No rendering, Win32 or DirectX includes.
- **Every number is a labelled model parameter** in an `InertiaParams` struct,
  marked PLACEHOLDER until tuned against the proof tests in section 6.

### 2.2 Effort pipelines: build lag

Each engine has an effort pipeline, one saved double per engine:

```
input_e   = engine's slider intensity above its calibrated start (see 2.3)
effort_e' = effort_e + (input_e − effort_e) · dt / τ_build(mass)
```

`τ_build` is the build lag (about 180 days for legitimacy, 365 for industry,
270 for doctrine, before mass scaling). Raising a slider fills the pipeline
slowly, which is the early friction. Cutting it drains the pipeline over the
same lag, so the stock keeps growing for a while after the cut; then it decays.

### 2.3 Persistent national stocks (`CountryState::stocks`, saved)

Five new numbers per country, all in [0, 1], next to the regional education and healthcare stocks that already exist:

| Engine | Stock | Fed by (sustained effort) | Drained by | Starting value |
|---|---|---|---|---|
| Economy | `industrial_depth` | energy, materials and agriculture sliders, developed resource sites, gross capital formation | slow decay (about 3% a year), war damage, blocked trade | pack `manufacturing_va_pct_gdp` and `gross_capital_formation_pct_gdp` |
| Economy | `knowledge` (today's `research_level`, rescaled) | research slider, education stock | slow decay | pack `rnd_expenditure_pct_gdp` (as D-017 does now) |
| Legitimacy | `institutional_trust` | stability, education and healthcare sliders; approval above its start; low corruption; laws kept in force | harsh-policy days (D-018), law repeals, unrest stages, war exhaustion, defaults | roster approval and corruption (no sourced governance index exists in the pack) |
| Legitimacy | regional `education`, `healthcare` (exist today) | as today | as today | as today, recalibrated so the start is their equilibrium |
| Military | `doctrine` | veteran experience of the army's companies (#82), readiness held over time, knowledge | slow decay toward its ratchet floor | 0.3, the experience AI starting companies already get (`forces.cpp:1341`) |
| All | `war_exhaustion` | casualties (#82), regional damage (#82), Materials strain (#91), fiscal pressure (D-014 brake active, risk premium), war unrest | decays at peace (about 25% a year) | 0 |

Plus one region stock: `RegionState::war_damage` in [0, 1], fed by #82's
`damage01`.

Stock update, per engine:

```
stock' = stock + g · effort · bandwidth_efficiency · (1 − stock) · dt − δ · (stock − floor) · dt
```

`(1 − stock)` gives diminishing returns near the top. `floor` is the ratchet
floor (2.4). `δ` is small, so a stock built over five years is still mostly
there two years after the spending stops.

What each stock does:

- `industrial_depth`: raises the supply-chain adaptation rate and the share of
  blocked trade re-routed at once (`IndustryParams::k_adaptation_rate`,
  `k_immediate_diversion`, `industry.hpp:86-89`), and enters the output level.
  This is the "foreign dependency" flywheel: resilience at home and leverage
  abroad (2.7).
- `knowledge`: replaces `research_level` in TFP growth (`k_tfp_research_growth`)
  and production, as ECONOMY_PLAN stage 7 plans.
- `institutional_trust`: lowers the sovereign risk premium (raises
  `k_safe_debt_ratio` and lowers the slope, `macro.hpp:61-63`), speeds unrest
  recovery (scales `k_unrest_recover_rate`), raises the unrest a region tolerates
  before protests (the five unrest stage thresholds, `docs/decisions/2026-12-17-five-stage-unrest.md`), shortens law cooldowns and makes
  alliances durable (2.7).
- regional `education` and `healthcare`: join the output level channel
  (removing the zeroing at `world_gdp.cpp:184-193`); healthcare also sets how
  fast #82's wounded return.
- `doctrine`: sets the experience floor of newly raised companies (fixing
  `forces.cpp:720`), a readiness floor (`readiness ≥ 0.5 · doctrine`, so a
  veteran army does not forget everything in 100 days) and the credibility the
  AI reads (2.7).
- `war_exhaustion`: the only input to peace willingness (2.8) and a drag on
  approval and trust.
- `war_damage`: a level term that lowers the region's GDP until rebuilt (2.8).

### 2.4 Structural ratchets

A ratchet is a saved tier per stock (`std::uint8_t`) plus the day it was
crossed. It goes up when the stock passes `T_up` and only comes down when the
stock falls below a much lower `T_down`, so a crossed threshold feels permanent
without being impossible to lose. Crossing raises the stock's decay floor.

| Ratchet | Up at | Down below | Permanent change |
|---|---|---|---|
| Sanction-resistant economy | industrial_depth 0.60 | 0.40 | adaptation rate ×2, immediate diversion 0.5 → 0.7 |
| Indispensable supplier | its developed sites hold 10%+ of world output of a resource kind, or industrial_depth 0.75 | 6% / 0.55 | AI countries that import from it weigh a sanction or war against it as a cost (2.7) |
| Trusted borrower | trust 0.60 | 0.45 | safe debt ratio +0.3, risk-premium slope halved |
| Durable institutions | trust 0.75 | 0.60 | alliances survive stance dips (hysteresis), unrest stage thresholds +0.05 |
| Veteran doctrine (two tiers) | doctrine 0.45 / 0.70 | 0.35 / 0.55 | new companies start at experience 0.20 / 0.35; readiness floor rises |
| Credible deterrent | doctrine tier 1 and deterrence × credibility above its region's median | tier lost | #90's hostile-border and turmoil checks against it need 3× army, not 2× |

Each crossing (up or down) appends a `MilestoneEvent` to an ephemeral list on
`WorldState`, like `ForcesState::recent_reports`, so the UI can announce it
(section 3).

### 2.5 Shared bandwidth: why one country cannot max all three

Three finite pools, all derived from state that already exists or from one new
saved number:

1. **Fiscal headroom** (exists): treasury, debt and the risk premium. Kept as
   it is, but F3's free lunch goes away because the demand flows that paid for
   themselves shrink (2.1).
2. **Labour capacity** (exists in the macro core as `L*`, `macro.hpp:12`).
   Army personnel (10,000 people per strength point, the roster mapping in
   `world_state.hpp:117`) come out of `L*`, so a big army costs output, and
   industrial depth grows faster with labour slack (unemployment above natural)
   and slower at full employment.
3. **Political tolerance**: `GovernmentState::political_capital`, finally
   saved. It regenerates with approval and trust, is spent by enacting or
   repealing Laws (2.6), and is drained by unrest stages.

The coupling is one rule:

```
load       = Σ over engines of input_e (intensity above each engine's start)
capacity   = base_capacity(mass) · (0.7 + 0.6 · trust)
efficiency = min(1, capacity / load)          applies to every engine's stock gain
```

Pushing one engine hard is efficient. Pushing all three past capacity makes
each one build slower and drains political capital, which is the blind spot
the directive asks for. Trust raises capacity, so legitimacy is the engine that
makes the others cheaper, which is what the UK path should feel like.

### 2.6 Laws: sticky commitments over the sliders

Activate `laws.hpp` instead of adding a parallel system:

- Move `GovernmentState` onto `CountryState` and save it.
- A law now binds a **slider band** (a floor and/or ceiling the slider cannot
  leave while the law stands) and a **stock multiplier**, instead of flat
  deltas. Cutting a committed program means repealing the law first.
- **Enactment cooldown**: a national legislative cooldown after any enactment
  or repeal (about 120 days, × the mass lag factor, × (1.2 − 0.4 · trust)).
- **Friction on change**: enacting or repealing costs political capital and adds
  an immediate unrest shock in every region, scaled by `(1 − trust)`, recorded
  as a new `UnrestCause::LawChange` line. Repealing within a year of enacting
  also costs trust.
- **AI uses the same laws**, chosen by personality, so all 195 countries live
  under the same physics.

Starting catalogue (replaces the three placeholders; three per engine):

| Engine | Law | Binds | Multiplier and cost |
|---|---|---|---|
| Economy | Industrial Policy Act | energy and materials ≥ 0.40 | industrial_depth gain ×1.25; approval −0.0003 a day |
| Economy | Strategic Reserves Act | materials and energy stock kept at 60+ reserve days | sanction shock halved; upkeep +3% |
| Economy | Export Promotion | tax ≤ 0.55 | goods export share up; trust gain −10% |
| Legitimacy | Fiscal Rule | debt repayment ≥ 0.10; opt-in debt brake | risk premium −1 point at once; replaces D-014's automatic brake for its holder |
| Legitimacy | Civil Service Reform | anti-corruption ≥ 0.20 | trust gain ×1.3; all build lags −15% |
| Legitimacy | Universal Healthcare | healthcare ≥ 0.40 | wounded return faster (#82); approval up |
| Military | Professional Army | military ≥ 0.30 | doctrine gain ×1.4; army upkeep +10% |
| Military | Conscription | none | army ceiling +50%; labour capacity −; approval −0.0005 a day |
| Military | Forward Basing | military ≥ 0.35 | projection ×1.3; allies' AI counts its deterrence (2.7) |

### 2.7 External gravity: how AI countries read your strength

A derived national **gravity** `G = mass · (w_e · economy + w_l · legitimacy +
w_m · military)`, where each engine index is a mean of its stocks. To read
velocity, one saved slow average `gravity_slow` (one-year smoothing) gives
`dG = G − gravity_slow`.

Every 30-day AI period (the same cadence as `ai_turn`, `forces.cpp:1513`),
each AI country assesses a short list of salient countries: its neighbours, its
allies, and the ten highest-gravity countries. That keeps it near
195 × 15 checks a month. A pure function returns, per pair:

- **Dependency**: the other's share of world GDP in dollars (the weights
  `apply_industry_day` already uses, `world_gdp.cpp:332`) × the other's
  industrial depth × (1 − own industrial depth), plus the Indispensable supplier
  ratchet.
- **Threat**: the other's military index × credibility × proximity (1 for a
  neighbour, 0.3 elsewhere when the other holds Forward Basing or the Credible
  deterrent ratchet), minus alliance.
- **Trust affinity**: the other's legitimacy index.

Each is measured **against its value at calibration**, so the 2026 world as it
is stays the equilibrium and only change since day one moves AI behaviour. The
assessment moves things that already exist:

- **Courting**: the AI's stance toward a country it depends on rises, which
  already lifts relations and lets alliances form (`apply_relations_day`).
- **Security alignment**: a country threatened by a third party raises its
  stance toward a credible, trusted power, which is how alliance offers appear.
- **Defensive reaction**: a fast-rising neighbour (`dG` high, threat high) pushes
  the AI's military target up (`world_ai.cpp`) and its stance down.
- **Deterrence**: #90's war-readiness checks use effective strength,
  `own army / (target deterrence × credibility + allied projection)`, so a
  credible country and its allies are attacked less.

Every stance change carries a reason (`trade`, `security`, `trust`, `threat`,
`rising power`) in an ephemeral explain record, rebuilt by the same pure
function after a load, so the Diplomacy page can say why.

### 2.8 Wiring the four open PRs into the engines

**#82 (wounds, experience, damage)**

- `Company::wounded` return rate becomes `4% × (0.5 + national healthcare)`,
  and only away from the front (2.9). D-020's own reopen clause asks for this
  ("when wounded need medical spending to recover").
- Company and squad experience feed `doctrine`: the experience-weighted mean of
  the army's companies pulls doctrine up. It is a mean, not a sum, so a small
  army of veterans builds doctrine as fast as a large one, which is the
  small-nation density advantage.
- `damage01` also adds to the region's new `war_damage` stock. `war_damage` is a
  level term on regional GDP and is rebuilt only by spending the region's
  Materials stock, faster with a higher Materials slider. #82's direct
  infrastructure hit and site downgrade stay.

**#91 (vehicle losses cost Materials)**

- Refit: a company below establishment rebuilds vehicles in the rear by drawing
  Materials at #91's `k_materials_per_vehicle`, instead of only by buying.
  (Done with fix log item 17, D-036: refit also needs supply, see 2.9.)
- **Materials strain** = Materials drawn for the war over the last 90 days ÷
  national Materials stock. It feeds `war_exhaustion` and slows war-damage
  repair, so a long war competes with reconstruction for the same stock.

**#90 (AI declares war with a reason)**

- **Crises before war.** Each of #90's four reasons becomes a grievance that
  builds up while its condition holds, saved for at most a few pairs. At a
  threshold it surfaces as a **crisis** that lasts about 60 days, visible on the
  Diplomacy page and in the news. During it the target, player or AI, can lower
  the grievance: deterrence (2.7), an alliance, aid, lifting sanctions or a
  better stance, or by one of the direct answers of D-045 (talks, a payment,
  mobilising, calling the bluff). #90's seeded roll then decides only among crises that survived,
  so wars stay rare.
- **War goals.** Each declaration records a goal: a set of regions (the
  breakaway's regions, one turmoil border region, or the ally's lost regions).
- **Peace from exhaustion, not a timer.** Peace willingness
  `= war_exhaustion − goal progress`. When either side crosses the threshold it
  offers a settlement: goal regions it holds change hands, otherwise white
  peace. Two AI countries settle on their own; for the player it is an offer on
  the Diplomacy page. (Done with D-046.) This replaces #90's fixed one-year peace (D-021 asks for
  exactly this: "when wars need goals ... instead of a one-year limit"). The
  capital-fall rule stays.
- AI company cap: from mass and army strength, without #90's fixed 12.

**#88 (region view, states as regions)**

Platform-only. It is the surface for the spatial signals: war damage and
rebuild progress per state, companies that need rotation, and crisis borders.
No sim changes, so it can land in any order before the overlay PR (5).

### 2.9 Spatial logistics and slider coupling

- **Rotation.** A company "needs rotation" when wounded are more than 25% of its
  establishment or strength is under 60% (derived, not saved). Wounded return
  and vehicles refit only when it stands in a rear region (no neighbouring
  region at war with its owner); at the front only the 1% invalided rate runs.
- **Supply (D-036).** The capital (HQ) and built depots are supply sources;
  held, connected ground is fully supplied, and supply reaches a limited
  distance into enemy ground. Healing and refit need supply 0.75; out of
  supply, morale rests lower and men fall out.
- **Energy and armour.** Tank and mechanized march speed scales with the owner's
  Energy coverage (stock against a reserve), so low Energy slows armoured tempo.
- **Stability and wartime unrest.** War's unemployment pressure and unrest are
  scaled by `(1 − trust)` and reduced by the stability slider.
- **Tactical inflection points.** An engagement is *decisive* when its region is
  in a war goal, holds a level 2+ resource site, or carries a high industrial
  share. A decisive win moves the loser's `war_exhaustion` by
  `k_decisive × territory_secured`, and a manual battle that does less damage
  (#82's `damage01`) leaves less `war_damage` behind. In rebel fights (D-019) the
  battle's `damage01` adds collateral unrest that offsets the secure relief, so
  careful counter-insurgency beats brute force. Skilled ground play can end a war
  the spreadsheet says you are losing.

### 2.10 Mass and agility

Mass `m` in [0, 1] from the sourced dollar GDP (pack `gdp_usd`; the four
countries without it use the D-015 model default):

```
m = clamp(log10(gdp_usd / 1e9) / 4.5, 0, 1)     about 0 at $1B, 1 at $30T
```

| Rule | Formula | Effect |
|---|---|---|
| Build lag | τ_build × (0.5 + 1.5 · m) | small countries reform about 4× faster than superpowers |
| Multi-region friction | program cost × (1 + k_f · log2(owned regions)) | a 50-region federation pays more upkeep per unit of effort |
| Law cooldown | × (0.6 + 0.8 · m) | small parliaments move faster |
| Capacity | base_capacity(m) in 2.5 | big countries can run more engines at once, but each turns slowly |
| Gravity | G scales with m (2.7) | big countries pull AI behaviour more, small ones need ratchets to matter |
| Density | doctrine as a mean of companies; trust per capita | a small, tight state can lead on quality |
| Positional bottleneck | Indispensable supplier ratchet uses share of world output, not size | a small country with a critical deposit gains leverage |

### 2.11 Saves and determinism

- One coordinator-owned contract PR adds every new saved field at once, as
  **save v51**, all with neutral defaults: `stocks`, `effort`, ratchet tiers and
  days, `gravity_slow`, `GovernmentState` (capital, adopted laws, cooldown),
  `RegionState::war_damage`, and on `ForcesState` the crises, grievances and war
  goals. Older saves load with stocks seeded from their current figures.
- Later slices add dynamics only. Any further field goes through another
  coordinator contract PR (v52), never a worker PR.
- Explain records (stance reasons, stock contributions, milestones) are
  ephemeral and rebuilt deterministically, like `MacroExplain`.
- The save and load round trip, `test_determinism.cpp`, and the
  continue-after-load check all cover the new fields.

---

## 3. UI and feedback surface map

Built on the existing five pages (`PlayTab`, `src/ui/include/gsg/ui/play_hud.hpp:35-41`),
the 15 policy rows (`play_hud.hpp:142-143`), the `SampleHistory` graphs
(`blank_main.cpp:1100-1127`), the cause lists (`ui/cause_list.hpp`,
`blank_main.cpp:1229-1260`, `:1337-1370`) and the region view and war map. No new
modal windows. D-016's rules hold: sourced tags where a figure comes from the
pack, per-year scaling, and no fake day-one sample (velocity shows "—" until it
has 30 days of history).

The sim exposes everything through one read-only `InertiaSnapshot` built by a
pure function next to `CountryReport` in `src/sim/include/gsg/sim/report.hpp`.
UI code binds only to that struct.

| Signal | Where it shows | How |
|---|---|---|
| Effort pipeline per slider | Policy page, each of the 15 rows | a thin second bar under the slider bar showing how full the pipeline is |
| Stock level and velocity | Policy page section headings (economy, revenue and security, society) | "Industrial depth 0.42 ▲ +0.06/yr" in the section card title |
| Laws | Policy page, a new fourth section card | adopted laws, slider bands drawn as stops on the affected bars, cooldown left, political capital |
| Law friction | existing unrest cause list (Military page, `blank_main.cpp:2338`) | new `LawChange` line |
| Engine summary | Globe page overview card | three lines (economy, legitimacy, military) with level, velocity and ratchet tier; replace the misleading "Stability" line, which shows programme spending (D-016) |
| Ratchet crossings | top bar notification and the war room report card | one line per milestone ("United Kingdom became a trusted borrower"), plus a marker on the matching graph |
| Stock graphs | existing graph panels on Policy and Military | swap in the engine indices; same `SampleHistory` |
| Why a stock moved | new cause list on the Policy page, same widget as the cash list | stock contributions: sliders, laws, bandwidth efficiency, decay, events |
| Doctrine, veteran floor, rotation | Military page info card and the war room raise card | doctrine and its tier, "new companies start at 20% experience", companies needing rotation |
| War exhaustion and Materials strain | Military page info card | both, with velocity |
| AI stance and its reason | Diplomacy page target status | "Poland: aligning with you (security)" from the stance explain record |
| Crises and war goals | Diplomacy page and the war room report card (#90 already shows AI wars there) | crisis countdown, grievance trend, deter or negotiate buttons; war goal regions and peace willingness |
| Sanction resilience | Trade page | supply factor F, industrial depth and the ratchet |
| War damage and rebuild | region view (#88) and war map overlay | per-state shading and a rebuild bar |
| Rotation | war map company badges (`tacmap/overlay.hpp`) | a small marker on companies that need to rotate |

Consolidate or remove so panels stay clean:

- **Population graph on the Military page** (`blank_main.cpp:1120-1121`): it
  belongs to neither page and repeats the overview. Replace it with the
  military engine index.
- **Trade page placeholder resource pairs** (`blank_main.cpp:1845-1856`: food,
  energy and materials exported and imported, from the placeholder trade): the
  stage 5 external figures on the overview already cover trade. Replace with
  supply factor, industrial depth and resilience.
- **Military page "deterrence" row** (`blank_main.cpp:1841-1842`, army ×
  readiness): replace with credibility, which is what the AI now reads.
- **Overview "Stability" line**: becomes institutional trust (D-016 already
  flags it as confusing).

---

## 4. Decision reopen checklist

| Decision | Reopened? | Why | Invariants after |
|---|---|---|---|
| D-011, D-012 (corruption ramp, no self-secession; `docs/decisions/2026-12-17-corruption-ramp-and-secession.md`) | No | untouched | as today |
| D-013 (Venezuela exempt) and the five unrest stages (`docs/decisions/2026-12-17-five-stage-unrest.md`, which also calls itself D-013) | No for the exemption. The stage thresholds gain a trust offset under Durable institutions | the exemption stays; stages stay derived and unsaved. The duplicate D-013 number gets fixed when the coordinator folds the decision files in | `default_sliders_five_year_economy_stays_in_bounds` unchanged, VEN still exempt; stage thresholds unchanged at the starting trust |
| D-014 (one-sided debt brake) | Yes | trust lowers the premium; the Fiscal Rule law makes the brake an opt-in commitment for its holder | countries without the Fiscal Rule keep today's brake, gain 10, step 10%; a Fiscal Rule holder never runs the automatic brake; Dominica's case in `test_debt.cpp` still passes |
| D-015 (one national game GDP) | No | mass uses pack `gdp_usd` beside the game GDP, not instead of it | regions still sum to the national figure |
| D-016 (overview figures) | Yes, its own reopen clause ("when the overview layout is rewritten") | engine lines replace the Stability line; labels say per year | no fake day-one samples, sourced tags, per-year scaling: new graph tests in `src/ui/tests/test_graphs.cpp` |
| D-017 (programs start at 0.25) | Yes | starting program levels now also set starting stocks and must be their equilibrium | with default sliders every stock stays within ±0.5% of its start for five years (new passive test) |
| D-018 (harsh policy unrest) | Partly | trust scales recovery, and harsh-policy days drain trust | the Nigeria table cases still give the same stage outcomes at starting trust; the AI range still produces zero harsh terms (`test_unrest_policy.cpp` unchanged) |
| D-019 (rebels) | Partly | collateral unrest from `damage01` in rebel fights | an owner win with zero damage gives today's 0.20 × territory relief exactly |
| D-020 (#82) | Yes, its own clause | wounded recovery tied to healthcare, rear-only | at national healthcare 0.5, the return rate is today's 4% |
| D-021 (#90) | Yes, its own clause | crises before war, goals, exhaustion-based peace, mass-based AI cap | in default play AI wars stay rare (a band around #90's measured 6 in five years); no war without a recorded reason; determinism |
| D-022 (#91) | Partly | Materials also refit vehicles and feed strain | 2 Materials per lost vehicle stays |
| D-008 (unrest recovery, on `fix/real-data-balance`, cited in `world_state.hpp:223-225`) | Partly | the recovery rate scales with trust | at starting trust the rate is today's 1% |

Each worker writes its decision as a file in `docs/decisions/` (the existing
pattern). The coordinator folds them into `DECISIONS.md` as D-023 onward at each
phase gate, so no two branches edit `DECISIONS.md` at once.

---

## 5. Phased PR sequence and merge order

### Phase 0: land the open PRs (in this order)

1. **#82** onto the tip (merge commit; save v49, D-020).
2. **#90** after #82 (its diff then shrinks to its own work; v50, D-021).
3. **#91** after #90 (no save bump, D-022).
4. **#88** whenever Jadyn calls it done (platform only; independent of 1-3).
   Re-run the WARP snapshots on the merged tree, since #78 and #89 also changed
   the region view. It must land before P3f.

#82 and #91 land before any tuning of #90's war checks, as the directive asks:
the tuning (P2d) needs wounds, damage and Materials strain to measure
exhaustion. Each merge waits for green Linux and Windows CI.

### Phase 1: contracts (coordinator-owned, one at a time)

- **P1a Inertia contract.** Save v51 with every field in 2.11 at neutral
  defaults, `InertiaParams` with every constant, `inertia.hpp` with function
  signatures, and the read-only `InertiaSnapshot` in `report.hpp`. No dynamics:
  a five-year run is bit-identical to before (checked by comparing final state).
- **P1b Proof harness.** `gsg_headless --proof <name>` (section 6) with the
  three scenarios printing their metrics and the passive controls, assertions
  off. Lets every later PR show its numbers.

### Phase 2: simulation slices (disjoint files; parallel where marked)

| PR | Scope (files owned) | Depends on | Parallel with |
|---|---|---|---|
| P2a Stocks and pipelines | `inertia.cpp`, `world_inertia.cpp`, level terms in `world_gdp.cpp` | P1 | P2b, P2c, P2d |
| P2b Mass and agility | new `mass.hpp`/`mass.cpp`, seeding in `world_macro.cpp` | P1 | P2a, P2c, P2d |
| P2c Laws | `laws.hpp`, `laws.cpp`, new `world_laws.cpp`, `set_law` API, headless `--law` flag | P1 | P2a, P2b, P2d |
| P2d War exhaustion, crises, goals, rotation (tunes #90) | `forces.cpp`, `forces.hpp` | Phase 0, P1 | P2a, P2b, P2c |
| P2e Bandwidth coupling and ratchets | `world_economy.cpp`, ratchet code in `world_inertia.cpp` | P2a, P2b, P2c | none |
| P2f AI gravity and assessment | `world_ai.cpp`, `world_diplomacy.cpp` | P2a, P2d | none |

Each slice turns on the assertions for its part of the proof tests and must
keep the passive tests green.

### Phase 3: UI wiring (one page at a time, after its slice)

| PR | Page | After |
|---|---|---|
| P3a | Policy page: pipeline bars, stock headings, cause list, Laws card | P2a, P2c |
| P3b | Globe overview engine lines and milestone notifications | P2e |
| P3c | Military page and war room cards: doctrine, exhaustion, rotation | P2d, P2e |
| P3d | Diplomacy page: stance reasons, crises, war goals, settlements | P2d, P2f |
| P3e | Trade page: resilience | P2e |
| P3f | Region view and war map overlays: damage, rebuild, rotation | #88, P2d |

All UI PRs touch `blank_main.cpp` and `play_hud.cpp`, so they run strictly one
after another. No sim slice ships without its UI PR following it.

### Phase 4: tuning and gate

- **P4 Tuning**: set the PLACEHOLDER constants so every proof assertion passes on
  three seeds, then the coordinator folds the decision files into
  `DECISIONS.md`.

Gate for every phase: green Linux g++ and Windows MSVC CI, determinism and save
round trips, the passive five-year test, the proof tests enabled so far, and
`gsg_globe_snapshot` review whenever map or region overlays change.

---

## 6. Headless proof tests

Kept apart from the passive checks: `default_sliders_five_year_economy_stays_in_bounds`
stays as it is, and the proof scenarios run as `gsg_headless --proof <name>
--seed N`, registered in ctest under a `proof` label for seeds 1, 2 and 3. Each
scenario starts a new game exactly as the game does (`seed_new_game`, real
roster, `--forces`), runs four years (1,460 days), runs its own passive control
from the same seed, and exits non-zero naming any assertion that fails. The
numbers below are starting targets to tune in P4; the directions are the
invariants.

### S1. Tanker test: build lag, persistence and early friction (USA)

USA raises education, healthcare, research and infrastructure to 1 and enacts
Civil Service Reform on day 1, holds for two years, then returns the sliders to
their starting levels and repeals nothing.

- **Early friction**: after 90 days the stocks have gained less than 10% of
  what they gain in two years.
- **Compounding**: the stock gain in year 2 is larger than in year 1.
- **Persistence**: one year after the cut the GDP lead over the control keeps at
  least 80% of its two-year size (today 55%, F1), and GDP falls no more than
  0.5% in the first 90 days after the cut (today 2.4%).
- **No free lunch**: debt at day 730 is above the control (today it is below,
  F3).
- **Laws bind**: the healthcare slider cannot be cut below the Universal
  Healthcare floor while that law stands (a second variant enacts it), and a
  repeal adds a `LawChange` unrest line within 30 days.

### S2. Superpower divergence (UK, USA, China)

Same seed, three focus plans of equal extra spending as a share of GDP:

- **UK, legitimacy**: stability, education and healthcare up; Civil Service
  Reform and Fiscal Rule.
- **USA, military**: military 0.55, research up; Professional Army and Forward
  Basing.
- **China, economy**: energy, materials and agriculture up; Industrial Policy
  Act and Strategic Reserves Act.

After four years:

- **Specialisation**: each country leads the other two on its own engine's
  velocity over the period, and each ends at least one other engine below its
  own passive control (the blind spot).
- **Ratchets**: the UK crosses Trusted borrower, China crosses Sanction-resistant,
  the USA crosses Veteran doctrine tier 1 (its companies gain experience in
  scripted engagements against a rebel region through `resolve_engagement`) and
  Credible deterrent.
- **Ratchets do something**: at day 1,095 apply a mutual USA–China sanction in
  both the focus run and the control. China's GDP loss after 180 days is at
  least 40% smaller in the focus run. Apply the same debt shock to the UK in both
  runs: its interest rate rises at least 30% less in the focus run.
- **AI shifts**: compared with the control, at least three AI countries change
  stance toward each focused country, with the expected reason (`trade` toward
  China, `security` toward the USA, `trust` toward the UK); at least one AI
  neighbour of a rising power raises its military target (`rising power`).
- **Path dependence**: a fourth run gives the UK the legitimacy plan for two
  years and the military plan for two. It ends with higher trust than a
  military-only UK run and lower doctrine than it.

### S3. Small nation: agility and density (Estonia)

Estonia runs Civil Service Reform and Professional Army with stability,
education and military raised, and gains company experience through scripted
rebel engagements as in S2. The same plan is run for the USA as the comparison.

- **Agility**: Estonia's trust gain in year 1 is at least twice the USA's under
  the same plan, and Estonia crosses its first ratchet before day 730 while the
  USA does not before day 1,095.
- **Density**: after Veteran doctrine tier 1, a company Estonia raises starts at
  experience 0.20 or more, from four veteran companies (doctrine is a mean, not a
  sum).
- **Deterrence**: with Credible deterrent and one alliance, the war-readiness
  assessment of every AI neighbour against Estonia returns "deterred", while the
  same assessment in the passive control does not (checked through the pure
  assessment function, not the seeded roll, so the test is not a matter of luck).
- **Mass costs**: under the same plan, the USA pays more multi-region friction
  per unit of effort and its laws cool down longer.

### Passive guard (all scenarios)

Each control run must also stay inside the five-year bounds for its country,
with every stock within ±0.5% of its start, zero ratchet crossings, and the same
number of AI wars as default play. That proves the new physics is quiet until
someone pushes.

---

## 7. What this RFC asks Jadyn to approve

1. The five national stocks, the use of the existing regional education and healthcare stocks, and the new region stock in 2.3, the six ratchets in 2.4 and the
   bandwidth rule in 2.5.
2. Laws as slider bands with cooldowns and friction, and the nine-law starting
   catalogue in 2.6.
3. AI gravity measured against each country's own start, so the 2026 world stays
   the equilibrium (2.7).
4. Crises, war goals and exhaustion-based peace replacing #90's one-year timer
   (2.8).
5. The UI swaps in section 3, including removing the four low-value rows.
6. The merge order in section 5, starting with #82, #90, #91 as they stand.
7. The three proof scenarios and their targets in section 6.
