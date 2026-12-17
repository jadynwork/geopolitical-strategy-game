# Economy plan: from placeholder drifts to the design-map models

The design map (`docs/DESIGN.md` on `audit/claude-infra`) asks for Cobb-Douglas
output, supply chains, a Phillips curve, a Taylor rule, Okun's law, the debt law
`d' = d(1+r)/(1+g) − pb`, gravity trade with exchange rates, and a cause chain the
player can always see.

The current daily economy in `src/sim/src/world_state.cpp` has many step-limited
drifts with PLACEHOLDER constants. We build on that code and do not replace it in
one go. Each stage swaps one group of drifts for a real model relationship. It
keeps the daily loop and the saves, and it adds deterministic simulation tests.

## Rules for every stage

- **No invented statistics.** Real figures (population, regional GDP index,
  unemployment, inflation, debt, military share) come from the roster data owned
  by the data pipeline. The constants added here are model parameters: textbook
  calibrations of how figures respond to each other. They are labeled in
  `MacroParams` (`src/sim/include/gsg/sim/macro.hpp`).
- **Calibrate, then move.** Each country's model is calibrated from its real
  starting figures, so day one reproduces the data. After that, values only move
  for a named reason.
- **Every change is traceable.** Each target is a sum of named terms. The terms
  are exposed in `MacroExplain` and in `make_period_contributions`
  (`inflation_target`, `interest_target`) and `--report`.
- **Deterministic.** The functions are pure, the order is fixed, the state is
  saved, and a save/load round trip continues the same run.

## Stages

| # | Stage | Replaces | Status |
|---|---|---|---|
| 1 | **National macro core**: Cobb-Douglas potential, capital accumulation, output gap, Okun, Phillips with anchored expectations, Taylor rule, sovereign risk premium, debt-law decomposition. Settles every 30 days. | Ad-hoc inflation and interest targets, debt-stock drags on GDP, unrest and approval, and the 5% unemployment anchor | PR 15 |
| 2 | **Supply side and calibrated levels**: regional GDP grows with potential per person, and the output gap closes at 1.2 a year. Structural conditions shift the output *level* once instead of acting as permanent daily drags. Each region's real starting unemployment and chronic conditions count as its normal. Inflation erodes real debt, and starting rates come from the Taylor rule. | Daily GDP penalty drifts, level-based unemployment reliefs, chronic threshold unrest | PR (stage 2) |
| 3 | **Fiscal accounts in GDP units**: the starting budget is calibrated to the real `tax_revenue_share` and military share of GDP, spending is set so starting debt is stable, trade is settled privately, deficits hurt only under fiscal stress, and disinflation is gradual. | Per-region placeholder costs and income (`k_placeholder_*_per_region`, fixed treasury 100) | This PR (see below) |
| 3.1 | **Stability loop**: an empty treasury unsettles only through the risk premium, stable unrest recovers at least 1% of the gap to baseline a day (balance D-008), a country cannot secede from itself (a full-rebellion country changes government), and corruption unrest ramps in from 0.6 to 0.7, and regional GDP is apportioned by population. | Flat unrest recovery and the empty-treasury raise that ignored fiscal stress; a lone rebel region founding a new state every 90 days; equal regional GDP shares | PR 29 |
| 3.2 | **Fiscal debt brake**: a settlement with debt/GDP above its starting ratio cuts non-military spending (gain 10, at most 10% a settlement). Below the start only the sliders raise spending. | Spending fixed at calibration, so rate rises pushed debt above its start in South Africa, Dominica, Saint Vincent and Sudan | PR 29 (see below) |
| 4 | **Labor and wages**: participation, wage = marginal product `(1−α)Y/L`, real wages feed consumption and approval, and a wage-price spiral enters through expectations | Unemployment-only labor market | Planned |
| 5 | **Trade and exchange rates**: a real exchange rate driven by real rates, risk, the current account, reserves and PPP; trade volumes with price and income elasticities; import prices as a Phillips supply term; the current account and reserves tracked. Calibrated from the PR 16 statistics pack. | Nothing yet: the relation-gated resource trade and the sector goods trade stay as they are (see "Left open") | PR (stage 5, `econ/stage5-trade`) |
| 6 | **Sectors and supply chains**: five sector accounts from sourced value-added shares, a stylized input-output structure, imported inputs cut by blocked partners (sanctions, war, hostility) with domestic propagation and adaptation over time. Stage 6a. Stage 6b adds capacity and sector prices. | Anchor sector shares; the placeholder resource and goods trade | PR (stage 6a, `econ/stage6-supply-chains`, stacked on PR 32) |
| 7 | **R&D and infrastructure capital**: a knowledge stock with diffusion and public infrastructure capital separate from private capital, each with its own depreciation | `research_level` and region `infrastructure` scalars | Planned |
| 8 | **Calibration and validation**: once the data thread's sourced indicators land, a stylized-facts test suite checks growth, inflation, debt and unemployment distributions across the roster | Five-year bounds test as the only global check | Planned |

## Stage 1 in detail

Code: `src/sim/include/gsg/sim/macro.hpp`, `src/sim/src/macro.cpp`,
`WorldState::apply_macro_day` (runs first each day), tests in `tests/test_macro.cpp`.

```
L*  = Σ population · (1 − u*)            u* = starting unemployment (real data)
Y   = Σ population · gdp_index / 1000      (regional gdp is a per-person index)
K0  = 3 · Y0,   A0 so that A0·K0^α·L*^(1−α) = Y0      → starting gap is 0
K' = K + ((0.15 + 0.05·infra slider)·Y − 0.05·K)·Δt
A' = A · (1 + 0.02·research_level·Δt)
gap = Y / (A·K^α·L*^(1−α)) − 1
unemployment target = u* − 0.5·gap + 0.25·(unrest above baseline) + existing terms
inflation target    = π_e + 0.3·gap + domestic price shock + fiscal impulse
π_e' = π_e + 0.6Δt(π − π_e) + 0.3Δt(0.02 − π_e)
rate target         = max(0, 0.02 + π + 0.5(π − 0.02) + 0.5·gap) + premium
premium             = min(0.15, 0.03 · max(0, debt/GDP − 0.9))
GDP demand line     = −0.5 · (rate − π_e − 0.02) per year      ("debt" line)
approval debt term  = min(0.15, debt/GDP · rate)                (debt service)
debt unrest         = 0.01 · premium per day
```

Cause chains the tests follow:

- GDP above potential → positive gap → lower unemployment target (Okun) and a
  higher inflation target (Phillips) → higher Taylor rate → higher real rate →
  negative GDP demand line (`macro_output_above_potential_raises_inflation_and_rates_and_cuts_jobs`).
- High debt → risk premium → higher rate → slower GDP, more approval cost and,
  only near the premium cap, more unrest
  (`macro_high_debt_raises_the_rate_through_the_risk_premium`,
  `debt_acts_on_gdp_through_the_interest_rate_not_the_trend`).
- Infrastructure investment → more capital → higher potential. Research raises
  technology (A).

Saves move to version 42 and store the macro state. Older saves recalibrate on
their next day.

### What stage 1 changed in the five-year roster run

The real roster used to break apart in year one. Debt-stock penalties pushed
unrest up by up to 0.02 a day against a recovery of 0.0005, and approval took up
to −0.30, so 195 countries became about 1,600 through secession. With stage 1
and the living-standard fix from `fix/economy-bounds-test`, year one ends with
227 countries and runs about 10× faster, because far fewer breakaway countries
exist.

`default_sliders_five_year_economy_stays_in_bounds` still fails. Year-one
violations across the 195 roster countries: approval 59, unemployment 55,
growth 19, debt 18, treasury 14, inflation 11. The causes, and the stage that
fixes each:

- Unemployment drifts to 0 or past 25%, and GDP declines for good (AFG −2.4% a
  year). Level-based reliefs and penalties (education, corruption, healthcare,
  crime) act as permanent daily flows measured against placeholder defaults
  instead of each country's calibrated start. → **Stage 2**.
- Treasury runaway, very fast debt paydown, and collapse. Income and costs are
  per-region placeholder flows that are not a share of GDP, and the starting
  treasury is 100 everywhere. → **Stage 3**.
- The low approval that remains follows from the two items above.

## Stage 2 in detail

Applies once a country is calibrated (from its first simulated day). Countries
that tests build by hand and step with single `apply_*_day` calls keep the
placeholder formulas, so those unit tests still check them.

```
GDP_r += GDP_r · [ Δ structure_r                       (level effects, since yesterday)
                 + potential growth per person / 365    (capital deepening + TFP)
                 − 1.2 · gap / 365                      (gap closing)
                 + demand flows ]                       (spending, programs, sectors,
                                                          trend, real rate, trade, prices)
structure_r = 0.3·infrastructure − 0.4·corruption − 0.3·unrest
              − 0.5·max(0, unrest − 0.5) − 0.3·max(0, π − π*) − 0.2·max(0, tax − 0.5)
unemployment target_r = (stage 1 target) + offset_r     offset_r makes the real start an equilibrium
unrest −= min(chronic_r, today's threshold pushes)      chronic_r = pushes present at calibration
debt  −= debt · π / 365                                 GDP and flows are real, debt is nominal
interest_rate(start) = Taylor + premium                 (the roster has no rates)
```

Left out of the level channel on purpose, until their own systems get
calibrated dynamics (stage 7): education, healthcare and crime. They still
drift toward placeholder targets (education rises by about 0.05 a year at
default spending), so they would move output and jobs for no real reason.
Okun's law replaces the one-day GDP-drop term for calibrated countries, so
output's effect on jobs is not counted twice. That term was also ephemeral and
broke save/load continuity once GDP could fall.

Five-year roster run after stage 2: year one keeps all 195 countries (stage 1
ended with 227, and the old code produced about 1,600). The test bounds now judge
countries whose real data starts outside the placeholder-era bands against their
own start: Qatar's unemployment under 1%, Venezuela's inflation above 90%,
Japan's debt at about 2x GDP. The test still fails on Afghanistan's treasury
running away to more than 10x GDP. The remaining failures are fiscal, and stage 3
targets them.

## Stage 3 in detail

Calibrated once, on the first economy day with GDP (`fiscal_calibrated()`):

```
tax revenue/day     = tax_revenue_share · GDP / 365          (real roster figure)
military/day        = (military slider / 0.25) · 2% · GDP / 365   (real military share)
stabilising/day     = d0 · (rate − π − g) · GDP / 365        (debt-stable primary balance)
other spending/day  = tax revenue − military − stabilising    (at least 25% of revenue)
revenue_scale       = tax revenue/day ÷ neutral income
cost_scale          = other spending ÷ raw non-military costs
military_scale      = military/day ÷ (2 × raw military line) (line + supported army upkeep)
starting treasury   = 5% of GDP
```

Later rules:
- Resource trade settles privately (`pay`, `net_exports` skip the treasury); it
  still moves GDP.
- Broke-treasury unrest scales with the risk premium, not the empty treasury.
- Low approval from a deficit only costs approval under fiscal stress.
- Premium above `max(0.9, starting debt/GDP)`: lenders priced the starting debt.
- Revenue is measured against the calibrated natural unemployment and expected inflation.
- Approval's living standard is measured against each country's own start.
- The policy rate targets expected inflation when that is above 2%, so disinflation is gradual.
- Interest service in approval is `rate − expected inflation`.
- The starting interest rate is `Taylor + premium`.
- Save format v44: revenue, cost and military scales, start output and start debt.

### Five-year roster result after stage 3

Year 1 has 5 bound violations (211 on base), year 2 has 4, and year 5 has 5 (from a much larger base of 195 countries: 379 at year 5 with breakaways). The test still fails: **Sudan (SDN)**, which starts at 41% inflation and debt at 3.3× GDP, drifts into rebellion and collapse around day 700. Its unrest and approval channel needs its own stage (see "Next" below).

Left open:
- **Sudan and similar outliers**: under extreme starting inflation and debt, approval and unrest run away and the rebellion channel empties the country. This is a unrest/approval-channel problem, not a budget one.
- **Venezuela**: starting inflation is 100% (the clamp), and the rate hits its cap.
- **Education, healthcare and crime** are still outside the level channel (stage 7).

## Stage 3.1 in detail: stability loop, secession, and regional GDP

Five-year runs on the real roster showed that the stability rules, not the
budget, were collapsing countries. Measured on integration `4592994` without
these changes, the roster grew from 195 countries to 244, 533 and 965 by years
2, 3 and 4. With these changes on integration `b1b48f3`, every year keeps 195.

Rules changed (each has a test):

- **Empty treasury** (`apply_stability_day`): a fiscally calibrated country
  pays the empty-treasury unrest raise only in proportion to its risk premium,
  and it recovers toward baseline while broke. Uncalibrated countries keep the
  original rule. An empty treasury is ordinary borrowing until fiscal stress
  appears.
- **Stable recovery** (balance D-008, ported from `fix/real-data-balance`):
  unrest moves toward baseline by the larger of the flat step (0.0005 a day)
  and 1% of the gap. A chronic pressure settles at baseline + pressure / rate
  instead of climbing to rebellion.
- **A country cannot secede from itself** (`apply_rebellion_day`, balance
  D-012 from `fix/corruption-unrest-ramp`): a group of rebel regions that covers
  every region the country still owns does not secede. Before this, a lone
  region founded a new state, left its parent empty, and seceded again every 90
  days while still in revolt.
- **Change of government for full rebellion** (gameplay call from the
  coordinator): such a country keeps its regions. Its approval resets to the
  default and its rebellion flags clear, with unrest capped at the
  end-of-rebellion level. It uses no new saved state, so the save format is
  unchanged.
- **Corruption ramp** (balance D-011, from `fix/corruption-unrest-ramp`): the
  corruption unrest push grows linearly from the high threshold (0.6) to 0.7
  instead of switching on at 0.6.
- **Regional GDP by population** (`data/world/roster/regions.gsd`, builder
  `tools/build_roster.py`): each country's game GDP total is unchanged, and it
  is apportioned to regions by population share. Before, every region carried
  the same copy, so a 23 million region moved the same GDP and debt share as a
  300 thousand one when it seceded.

Five-year test (`default_sliders_five_year_economy_stays_in_bounds`) passes
with the stage 3.2 debt brake below. Venezuela is exempt (D-013). Before 3.2
the test failed on debt drift in South Africa, Dominica, Saint Vincent and
Sudan, because spending was set once at calibration and did not respond to
higher interest costs.

Regional GDP (`data/world/roster/regions.gsd`, migration
`tools/apportion_gdp.py`, builder `tools/build_roster.py`): each country has
one national game GDP, and its regions sum to that figure, each carrying a
population share. Before, every region carried a full copy, so national GDP
and debt grew with the number of regions (Hungary's stored debt was 61,070
with 43 regions; it is now 1,420 on the same ratio). Debt is stored as the
published debt/GDP ratio times the national figure. Four countries have no
sourced GDP and use the model default of 1,000 game units (ERI, PRK, SSD,
VAT); `observed/gaps.json` lists them under `gdp_model_default`. The data
thread replaces that default when the sourced size measure lands.

### Reconciliation with `fix/real-data-balance` (2a12016, c3226d7)

- Ported: D-008 (proportional recovery), D-011 (corruption ramp) and D-012
  (no self-secession: a group that covers every region is skipped, so the
  country stays whole and changes government).
- Superseded by the stage 3 risk premium, which is zero below the safe debt
  ratio (0.9, or the starting ratio when higher): D-005 (debt penalties above
  0.6), D-009 (debt unrest rate and cap) and D-010 (broke penalties need
  debt/GDP above 0.6). One rule for debt stress stays in the code.
- Already in stage 3: D-006 (approval living term against each region's own
  start).
- Not reviewed here: D-007 (trade payments in budget units). Stage 5 trade work
  should check it against the current trade model.
- Not merged from that branch: the `GSG_STRICT_HORIZON` gate on the five-year
  test (the strict test must run by default), the save version 42 bump (this
  head is at 44), and the older base, which predates PRs 16, 25 and 26.

## Stage 3.2 in detail: fiscal debt brake

Stage 3 sets spending once, so that starting debt is stable at starting rates.
When the Taylor rule or the risk premium lifts rates, nothing brings debt back,
so debt/GDP drifts above its start.

The brake runs in the settlement step of `apply_macro_day`. A fiscally
calibrated country whose debt/GDP is above its starting ratio cuts non-military
spending by `k_fiscal_response` times the relative drift, capped at
`k_fiscal_step` (10%) per settlement. The gain is 10. Below the start, the brake
does nothing: spending goes up only through the sliders. The cut lives in
`cost_scale`, so the save format is unchanged. Tests: `fiscal_reply_*` in
`tests/test_macro.cpp`.

Why one-sided. A symmetric version raised spending when debt fell below its
start. Debt falls for reasons other than policy (inflation and growth erode the
ratio, and the primary surplus repays it), so the raise added to the deficit.
For Dominica, spending rose 55% and the budget went to −13.6% of GDP. The
treasury ran dry, borrowing then pushed debt over its start, and the reply
raised spending again.

Why gain 10. At gain 2, Dominica still reached 1.05 of GDP in year two against
a band of 1.00. A proportional reply is weak when the drift is small, and a
country that starts 0.3 points under its band edge is always near the edge.

Known limits, not fixed here:

- **Cash drain.** Calibration sets primary spending near balance, but interest
  is paid from cash. Dominica's treasury falls by its interest bill (about 5%
  of GDP a year) until it is empty. Only then does borrowing add to debt, so
  the debt ratio moves late and in steps. A financing rule that borrows each
  settlement to cover a deficit would make the calibration's debt-stability
  assumption hold from the start. That changes cash flow for every country, so
  it is a separate change.
- **Output gap.** Chad's (TCD) output runs about 3% above potential in its
  second month, and its unemployment falls to zero. The five-year floor
  allows it (the lower of the start and 2%, less 2 points, clamped at zero). The
  cause is not traced yet.

## Stage 5 in detail: external sector

Code: `src/sim/include/gsg/sim/external.hpp`, `src/sim/src/external.cpp`,
`WorldState::seed_external_sector` and `WorldState::apply_external_day` (runs
daily, after approval and before inflation), tests in `tests/test_external.cpp`.

Data, from `data/world/statistics/indicators.csv` (World Bank WDI, CC-BY-4.0),
read at load time by the headless runner, the game and the five-year test:
`exports_pct_gdp`, `imports_pct_gdp`, `current_account_pct_gdp`,
`reserves_usd` / `gdp_usd`, `fx_lcu_per_usd`, and `gdp_usd` as the
world-demand weight. `sourced` and `estimated` rows are used; `missing` rows
are not filled. 170 of 195 countries have both exports and imports and get an
external sector. The other 25 (AND BDI BRB DMA ERI GRD GUY JAM JOR KNA LAO LBR
LCA LIE MCO MMR NGA PNG PRK SSD SUR TTO TUV VAT VCT) run without one until the
data pipeline finds a source. Reserves are missing for 25, the current account
for 5 (trade balance used, income balance 0).

```
q   real exchange rate, 1 at start (> 1 = depreciation)
rr  = rate − premium − inflation              (what a foreign saver earns)
d ln q/dt = −2.0·clamp(rr − rr0, ±0.05)        real-rate (UIP) channel
            + 2.0·(premium − premium0)          default risk
            − 1.0·(ca − ca0)                    current-account pressure
            + 0.10·reserve stress               reserves below adequacy
            − 0.15·ln q                         PPP reversion (half-life ≈ 4.6 years)
x   = x0 · q^0.8 · (1 + world gap)^1.5          world gap: other countries, GDP-USD weighted
m   = m0 · q^−0.6 · (1 + own gap)^min(1.5, 0.5/m0)
ca  = x − m + income0,     income0 = ca0 − (x0 − m0)
R'  = R + (ca − ca0)·dt                         the start's deficit was financed
stress = 1 − months/min(3, start months)        months = 12·R/m
GDP line (daily) = regional GDP · Δ[x − m(gap = 0)]
Phillips import term = 0.6 · min(m, 0.5) · d ln q/dt     (capped at ±10%/year)
nominal rate: d ln e/dt = d ln q/dt + π − 2%            (display; starts at the sourced rate)
```

Every coefficient is a labeled model parameter in `ExternalParams`. The start
is an equilibrium: at q = 1, zero gaps, and the starting rate and premium,
nothing moves.

Cause chains the tests follow:
- Debt above its start → premium → depreciation → more exports, fewer imports,
  higher net exports (a GDP line) and dearer imports (`import_prices` in the
  inflation target); the nominal rate weakens
  (`external_rising_default_risk_weakens_the_currency_and_lifts_prices`).
- Real rate above its start → appreciation → lower net exports
  (`external_higher_real_rate_strengthens_the_currency`).
- A foreign slump → negative world gap → fewer exports → lower GDP
  (`external_foreign_recession_cuts_exports_and_output`).
- A domestic boom → more imports → current account below its start → reserves
  drawn (`external_a_domestic_boom_widens_the_deficit_and_draws_reserves`).

Two design choices that came from the five-year roster run:
- Only the part of net exports that domestic income does not set (relative
  prices and foreign demand) is a GDP demand line. Imports that follow the
  country's own output are a leak already inside that output; feeding them back
  made the UAE's gap oscillate and grow.
- The marginal propensity to import (ηm·m0) is capped at 0.5, and so is the
  import share of the consumer basket. Luxembourg imports 159% of GDP, mostly
  re-exports and export inputs; with the uncapped elasticity a boom widened the
  deficit, the currency fell, exports rose and the gap ran away. The loop is
  stable only while ηm·m0 stays below 1.
- The real-rate term uses today's inflation, not expected inflation, and is
  capped at ±5 points. Expectations in high-inflation countries anchor toward
  2% faster than prices move, which showed Iran a real rate rise no saver is
  paid and appreciated its currency by 30% in two years.

Saves move to version 45 (the external state). Older saves load with the
external sector off.

Five-year roster run (`default_sliders_five_year_economy_stays_in_bounds`)
with the external sector on for 170 countries: passes.

Left open:
- **Gravity and bilateral flows.** Trade is each country against the rest of
  the world. A bilateral gravity matrix needs bilateral trade data (IMF DOTS or
  UN Comtrade), which the statistics pack does not have yet.
- **The two older trade systems.** The relation-gated resource trade (physical
  food, energy, materials stocks, priced in treasury units) and the sector
  goods trade (placeholder `k_net_export_rate`) still run. On the roster both
  are near zero at default sliders. Stage 6 (sectors and supply chains) should
  replace them; resource deals should then be priced with each side's real
  exchange rate. Balance D-007 (trade payments in budget units) is still to be
  checked then.
- **Exchange-rate regimes.** Euro members and pegs float in the model. A
  regime field needs a source (the IMF AREAER classification is not open).

## Stage 6a in detail: sector accounts and supply chains

Code: `src/sim/include/gsg/sim/industry.hpp`, `src/sim/src/industry.cpp`,
`WorldState::apply_industry_day` (runs daily, before the external day), the
seeding in `seed_external_sector`, tests in `tests/test_industry.cpp`.

Data, from the statistics pack: `agriculture_va_pct_gdp`, `industry_va_pct_gdp`,
`manufacturing_va_pct_gdp`, and `natural_resource_rents_pct_gdp` (stands in for
extraction, because the pack has no mining value added). The services share is
the residual. Missing manufacturing puts the rest of industry in "other".
Sector accounts are off when agriculture or industry is missing (9 and 8
countries respectively).

```
sectors  agriculture | extraction | manufacturing | other industry | services
blocked  = share of world trade (GDP-USD weighted) the country cannot trade
           with: sanctions either way, war, or hostile relation
shock    = max(0, blocked − blocked at the start)
missing  = (1 − 0.5) · max(0, shock − adapted)       half is re-routed at once
adapted' = adapted + 0.5 · (shock − adapted) · dt     firms find new suppliers
loss_j   = 0.45..0.70 · p · missing + propagation    p = m0 / (1 − x0 + m0)
           (4 rounds through a stylized input-output table)
F        = 1 − Σ share_j · loss_j                     supply factor
potential × F;  GDP line = Δ F (a level line);  export and import volumes × (1 − missing)
inflation target += 1.0 · (1 − F)                     input scarcity
```

Cause chains the tests follow:
- A block on a partner → missing imported inputs → manufacturing loses the most
  → potential and GDP fall by the supply factor → higher inflation
  (`industry_sanctions_cut_inputs_output_and_raise_prices`).
- The output gap does not count the supply loss as weak demand; only the lost
  export markets show in the gap (`industry_supply_loss_lowers_potential_by_the_supply_factor`).
- Firms adapt, so the loss shrinks over years (`industry_firms_recover_as_they_find_other_suppliers`).
- A block that was in place at the start is priced in (`industry_a_block_present_at_the_start_is_priced_in`).

Real-roster check (sanction in both directions, from day 30 of the default run;
not a test): USA–China mutual sanction makes China's GDP 5.2% lower than the
unsanctioned run after a month, 1.9% lower after a year and 1.1% after two.
The US is 2.2%, 0.9% and 0.5% lower. Inflation runs about one point higher in
both. Germany–Russia, with little trade between them, costs under 1%.

Saves move to version 46 (sector accounts and supply-chain state). Older saves
load with it off.

Left open for 6b:
- **Capacity and utilisation.** Industrial capacity stocks, the utilisation
  rate and its effect on investment are not modelled yet. The factor here is a
  flow shock with adaptation, not a stock that is run down.
- **Sector prices and stocks.** Food, energy, metals, consumer goods and arms
  prices still come from the placeholder resource stocks. 6b should price them
  from sector supply and demand.
- **Arms.** There is no arms sector. The statistics pack has military
  expenditure, but not arms output or trade.
- **Input-output table.** The coefficients are stylized (labeled in
  `IndustryParams`). A table from the OECD or the national statistics offices
  would replace them; the open-license sources are not in the pack yet.

