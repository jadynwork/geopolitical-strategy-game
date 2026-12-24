#pragma once

#include "gsg/data/statistics.hpp"
#include "gsg/data/types.hpp"
#include "gsg/sim/espionage.hpp"
#include "gsg/sim/external.hpp"
#include "gsg/sim/fiscal.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/industry.hpp"
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/laws.hpp"
#include "gsg/sim/politics.hpp"
#include "gsg/sim/macro.hpp"
#include "gsg/sim/market.hpp"
#include "gsg/sim/nuclear.hpp"
#include "gsg/sim/offers.hpp"
#include "gsg/sim/reputation.hpp"
#include "gsg/sim/rng.hpp"
#include "gsg/sim/world_bodies.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

/// PLACEHOLDER economy / stability / rebellion / player-decision constants — not real statistics.
///
/// Daily order in advance_day:
///   1) tiny RNG unrest churn
///   2) economy + tax + public spending + military (see below)
///   3) stability link from treasury → unrest
///   4) unemployment drift + unrest feedback
///   5) education gain from spending × infrastructure + low-education unrest
///   6) healthcare gain from spending × infrastructure + low-healthcare unrest
///   7) national corruption drift from spending + high-corruption unrest
///   8) national approval drift from unrest + spending + unemployment
///      + living standard + low-approval unrest
///   9) national inflation drift from debt + spending + domestic prices
///      + high-inflation unrest
///  10) national interest rate drift from inflation + debt accrual
///  11) regional crime drift from unemployment + high-crime unrest
///  12) regional GDP drift from infrastructure / education / unemployment / unrest
///      (energy/materials empty+shortage GDP penalties wait for resources step)
///  13) rebellion tracking from unrest
///  14) population growth from unrest (halved when healthcare is low)
///  15) bilateral relations drift from stances (unordered scores; directed stances)
///  16) regional resources: produce/consume, domestic share, international trade,
///      then food unrest + energy/materials GDP penalties on post-trade stocks
///
/// Gross regional output:
///   effective_production(R) = R.production * (0.5 + R.infrastructure)
///                             * (1 + k_research_production_factor
///                                  * owner.research_level)
///     so default infrastructure 0.5 and research_level 0 leave prior income
///     unchanged. Population is not a second multiplier on tax income: national
///     GDP already measures economic size. Population scales resource use and
///     the agriculture / energy / materials spending bonus instead.
///   base(C) = Σ_{owned R} effective_production(R) * (1.0 - R.unrest)
///   national_gdp(C) = Σ_{owned R, not rebelling} R.gdp  (derived; not stored)
///     rebelling regions contribute 0 GDP to the country that day
///   (resource stocks, education, healthcare, crime, corruption, and
///    interest_rate do not change income; gdp, low approval, and inflation
///    above the baseline scale tax income)
///
/// Tax (tax_rate T in [0, 1], default 0.5):
///   income(C) = base(C) * (T / k_default_tax_rate)
///   if owned > 0:
///     income *= national_gdp(C) / (k_default_region_gdp * owned)
///     so every owned region at default gdp leaves prior income unchanged.
///   if owned == 0: income unchanged (no gdp scale; base is already 0)
///   if approval < k_default_approval:
///     income -= income * k_approval_low_income_penalty
///               * (k_default_approval - approval)
///     (does not change spending; default approval leaves income unchanged)
///   if inflation > k_default_inflation:
///     income -= income * k_inflation_purchasing_power
///               * (inflation - k_default_inflation)
///     (real purchasing power of tax receipts; baseline inflation leaves
///      income unchanged; the loss is a treasury contribution)
///   Revenue split (ephemeral; not saved; save version stays v40), after the
///   approval haircut and before the inflation haircut. Statutory income
///   splits into income tax (0.50), consumption tax (0.25), and production
///   tax (the residual 0.25). At yield 1 the three parts sum to that income.
///     income yield = 1 - k_revenue_unemployment_yield
///                    * max(0, mean owned unemployment - k_default_unemployment)
///       clamped to >= 0. Unemployment at or below the default leaves yield 1.
///       The mean is the start of the economy day, before welfare.
///     consumption yield = 1 - k_revenue_price_yield
///                         * max(0, domestic price index - 1)
///       clamped to >= 0. The index is the mean of the three domestic prices
///       from the previous resource day (1 before any resource day). An index
///       at or below 1 leaves yield 1.
///     production yield stays 1, so the residual keeps the parts exact.
///     The uncollected gap is a treasury contribution ("tax_base").
///   budget_balance = cash revenue - costs - interest charged
///     Cash revenue is statutory income after the tax-base gap and the
///     inflation haircut. Debt repayment, borrowing, trade, and goods
///     exports are financing or a later step, not part of this balance.
///     The balance does not add a second inflation or unrest rule.
///   tax_pressure = k_tax_unrest_pressure * (T - k_default_tax_rate)
///                + k_harsh_policy_unrest * max(0, T - k_harsh_tax_rate)
///     applied to each owned region (higher tax → more unrest; lower → less).
///     The second term is zero across the AI's slider range (D-018).
///
/// Public spending (spending_level S in [0, 1], default 0.5):
///   budget_scale(C) = gdp_scale
///     gdp_scale = national_gdp / (k_default_region_gdp * owned)   (1 at reference GDP)
///     owned == 0 → scale 1 (costs are already 0).
///     One scale only. GDP already grows with population, so multiplying by
///     population again would make spending dwarf income once real figures load.
///     The reference GDP anchors the placeholder new-game so those saves keep
///     the same day-1 budget. Income uses the same gdp_scale.
///   upkeep(C)       = k_upkeep_per_region * owned * budget_scale
///   public_spend(C) = k_public_spend_per_region * S * owned * budget_scale
///   unrest_relief   = k_spend_unrest_relief * max(0, S - k_default_spending)
///   cut_pressure    = k_spend_unrest_relief * max(0, k_default_spending - S)
///                   + k_harsh_policy_unrest * max(0, k_harsh_spending_level - S)
///     Cuts unsettle people at the same rate spending above default calms
///     them; the harsh term is zero across the AI's slider range (D-018).
///
/// Military (military_spending M in [0, 1], default 0.25; no combat):
///   military_cost(C) = k_military_cost_per_region * M * owned * budget_scale
///   Roster `military_gdp_share` maps onto M: 0.02 of GDP is the default 0.25.
///   Roster `active_personnel` maps onto army_strength at 10,000 people per point.
///   Missing either field keeps the placeholder (M 0.25, army 10).
///   Once a new game is seeded (D-058), the army moves toward its starting size
///   times M over its starting M, at k_army_build_rate of that size a day, for
///   the player and AIs alike. The rules below are for placeholder worlds and
///   breakaway countries.
///   Player (and every country when no player is set):
///     army += k_army_growth_per_region * (M - 0.25) * owned
///     A positive change stops at min(40 * M * owned, 20% of population),
///     the strength whose upkeep matches the military line. The seed is
///     cut to that same ceiling.
///   AI (other countries, only once a player is set) moves toward the strength
///     whose upkeep matches military_cost: 40 * M * owned, same daily step.
///   Recruitment (a positive change) stops at 20% of population and at the
///     strength today's treasury can upkeep. Demobilization is not cash-limited.
///   army_strength = max(0, army_strength)
///   readiness in [0, 1] moves toward clamp(M * (1 + 0.5 * research_level), 0, 1)
///     by 0.01 per day. It starts at M (research is 0 on day 0).
///   deterrence = army_strength * readiness
///   power_projection = deterrence * (0.25 + research_level)
///   Unrest falls by the part of either score above the placeholder army at
///     readiness 0.25 (capped at 0.01). At that placeholder the cut is 0.
///   army_upkeep(C) = army_strength * k_army_upkeep_per_strength * budget_scale
///     (paid with other costs; unpaid becomes debt; default army does not deficit day 1)
///
/// Infrastructure investment (I in [0, 1], default 0):
///   invest_cost(C) = k_infra_invest_cost_per_region * I * owned * budget_scale
///   each owned region: infrastructure -= k_infra_decay  (wear; clamped to [0, 1])
///   each owned region: infrastructure += k_infra_invest_gain * I  (clamped to [0, 1])
///     so investment can offset decay (gain 0.002*I vs decay 0.0001)
///
/// Education investment (E in [0, 1], default 0):
///   educate_cost(C) = k_edu_invest_cost_per_region * E * owned * budget_scale
///   each owned region: education += k_edu_invest_gain * E  (clamped to [0, 1])
///
/// Healthcare investment (H in [0, 1], default 0):
///   healthcare_invest_cost(C) = k_health_invest_cost_per_region * H * owned * budget_scale
///   each owned region: healthcare += k_health_invest_gain * H  (clamped to [0, 1])
///
/// Anti-corruption spending (A in [0, 1], default 0):
///   anti_corruption_cost(C) = k_anti_corruption_cost_per_region * A * owned * budget_scale
///   corruption -= k_anti_corruption_reduction * A  (clamped to [0, 1])
///
/// Policing spending (P in [0, 1], default 0):
///   policing_cost(C) = k_policing_cost_per_region * P * owned * budget_scale
///   each owned region: crime -= k_policing_crime_reduction * P  (clamped to [0, 1])
///   each owned region: unrest -= k_policing_unrest_reduction * P  (clamped to [0, 1])
///
/// Welfare spending (W in [0, 1], default 0):
///   welfare_cost(C) = k_welfare_cost_per_region * W * owned * budget_scale
///   each owned region: unemployment -= k_welfare_unemployment_reduction * W  (clamped to [0, 1])
///
/// Research spending (R in [0, 1], default 0; distinct from education investment):
///   research_cost(C) = k_research_cost_per_region * R * owned * budget_scale
///   each owned region: education += k_research_education_gain * R  (clamped to [0, 1])
///   (k_research_education_gain < k_edu_invest_gain)
///   country stores research_level >= 0 (default 0; saved)
///   research_level += k_research_level_gain * R - k_research_level_decay
///     (clamped to >= 0; R=0 and level 0 → unchanged on day 1)
///   effective production uses production * (1 + k_research_production_factor *
///     research_level) for income and regional resource output
///
/// Stability spending (St in [0, 1], default 0; distinct from post-economy stability):
///   stability_cost(C) = k_stability_cost_per_region * St * owned * budget_scale
///   each owned region: unrest -= k_stability_unrest_reduction * St  (clamped to [0, 1])
///
/// Agriculture spending (Ag in [0, 1], default 0):
///   agriculture_cost(C) = k_agriculture_cost_per_region * Ag * owned * budget_scale
///   each owned region: food += k_agriculture_food_gain * Ag * stock_scale
///     stock_scale = (population / k_default_region_population)
///                   * (production / k_placeholder_region_production)
///                   * (0.5 + infrastructure)
///                   * (1 + k_research_production_factor * research_level)
///     so reference population, production, and infrastructure keep the old +Ag
///     gain. Larger population or stronger production yields more food.
///
/// Energy spending (En in [0, 1], default 0):
///   energy_cost(C) = k_energy_cost_per_region * En * owned * budget_scale
///   each owned region: energy += k_energy_stock_gain * En * stock_scale
///     (same stock_scale as agriculture; reference inputs keep the old +En gain)
///
/// Materials spending (Mt in [0, 1], default 0):
///   materials_cost(C) = k_materials_cost_per_region * Mt * owned * budget_scale
///   each owned region: materials += k_materials_stock_gain * Mt * stock_scale
///     (same stock_scale as agriculture; reference inputs keep the old +Mt gain)
///
/// National debt (PLACEHOLDER; debt >= 0, default 0; optional .gsd `debt`):
///   costs = upkeep + public_spend + military_cost + invest_cost + educate_cost
///           + healthcare_invest_cost + anti_corruption_cost + policing_cost
///           + welfare_cost + research_cost + stability_cost + agriculture_cost
///           + energy_cost + materials_cost + army_upkeep
///   available = treasury + income
///   if costs <= available: treasury = available - costs
///   else: unpaid = costs - available; treasury = 0; debt += unpaid
///   interest = debt * interest_rate / k_interest_rate_days_per_year
///     (single daily charge; last_debt_interest stores it for --report)
///   if treasury >= interest: treasury -= interest
///   else: unpaid_interest = interest - treasury; treasury = 0; debt += unpaid_interest
///   fiscally calibrated countries keep a reserve of k_starting_cash_share of
///     GDP (D-063), less as debt climbs over its start: below it, cash the
///     budget used today is borrowed back, and a surplus fills the reserve
///     before it pays debt
///   surplus = max(0, income - costs - interest paid in cash)
///     pays debt, limited by remaining treasury (the prior cash buffer stays;
///     included in the debt_repayment contribution)
///
/// Debt repayment (debt_repayment R in [0, 1], default 0; after interest):
///   payment = min(debt, treasury, k_debt_repayment_scale * R * budget_scale)
///   treasury -= payment; debt -= payment
///
/// The player's country (fiscal.hpp, D-073): every program above works at what
///   runs today, not at its slider; tax brings in what is collected, less
///   avoidance; income does not count roads and research a second time; and
///   lenders cut the budget past a debt limit in place of the D-014 brake.
///   Taxes above and services below what people are used to add unrest and
///   cost approval.
///
/// Stability (after economy):
///   (stability spending unrest reduction is applied earlier in economy; see above)
///   if treasury == 0: unrest += k_broke_unrest_raise
///   unrest drifts toward baseline_unrest by max(k_stable_unrest_recover,
///       k_unrest_recover_rate × gap) a day (balance D-008); a fiscally calibrated
///       country with an empty treasury recovers too (economy stage 3.1)
///   debt_ratio = debt / national_gdp (or debt / k_inflation_debt_scale if GDP is 0)
///   unrest += min(k_debt_unrest_cap, k_debt_unrest_rate * risk_premium(debt_ratio))
///     (economy stage 1: 0 below MacroParams::k_safe_debt_ratio; see macro.hpp)
///     (0 when debt is 0, so a solvent new game is unchanged)
///     rebelling regions do not drift unrest downward (recovery toward baseline)
///   unrest always clamped to [0, 1]
///
/// Unemployment (after stability; PLACEHOLDER — not a measured jobless rate):
///   one regional value; default when .gsd omits it: k_default_unemployment
///   (welfare spending reduction is applied earlier in economy; see above)
///   target starts at natural + okun + k_unemployment_unrest_weight * unrest_above
///     natural = macro.natural_unemployment (calibrated from the starting
///       figure), okun = −MacroParams::k_okun * macro.output_gap, and
///       unrest_above = max(0, unrest − baseline_unrest) (stage 1). Before the
///       country is calibrated: natural = k_default_unemployment, okun = 0,
///       unrest_above = unrest.
///   then, still inside [0, 1]:
///     + min(k_unemployment_gdp_drop_cap, k_unemployment_gdp_drop_weight * gdp_drop)
///       gdp_drop is the previous day's fractional GDP fall (0 when GDP rose or held;
///       ephemeral, not saved)
///     + k_unemployment_shortage_weight * (1 - input coverage)
///       coverage is the mean of food/energy/materials stock vs a one-day reserve
///     + k_unemployment_war_pressure when the owner is at war with anyone
///     + k_unemployment_rebellion_pressure when the owner has a rebelling region
///     - k_unemployment_education_relief * max(0, education - k_default_education)
///     - k_unemployment_investment_relief * infrastructure_investment
///     - k_unemployment_spending_relief * max(0, spending_level - k_default_spending_level)
///   unemployment moves toward that target by ≤ k_unemployment_adjust_step
///   if unemployment > natural:
///     unrest += k_unemployment_unrest_pressure * (unemployment - natural)
///   unrest still feeds the existing rebellion timer; this step does not start one
///   unemployment and unrest clamped to [0, 1]
///
/// Education (after unemployment; PLACEHOLDER — not real statistics):
///   each region stores education in [0, 1] (default k_default_education)
///   optional .gsd field education
///   education -= k_education_decay  (slow wear; before spending gain)
///   education += k_education_gain_rate * S * (0.5 + infrastructure)  (S = owner spending_level)
///   (education investment and research spending gains are applied earlier in economy; see above)
///   education clamped to [0, 1]
///   if education < k_education_low_threshold: unrest += k_education_low_unrest
///   does not change income, population growth, or resource stocks
///
/// Healthcare (after education; PLACEHOLDER — not real statistics):
///   each region stores healthcare in [0, 1] (default k_default_healthcare)
///   optional .gsd field healthcare
///   healthcare -= k_healthcare_decay  (slow wear; before spending gain)
///   healthcare += k_healthcare_gain_rate * S * (0.5 + infrastructure)
///   (healthcare investment gain is applied earlier in economy; see above)
///   healthcare clamped to [0, 1]
///   if healthcare < k_healthcare_low_threshold:
///     unrest += k_healthcare_low_unrest
///     that day's population growth is multiplied by k_healthcare_low_growth_factor
///   does not change income, education, or resource stocks
///
/// Corruption (after healthcare; PLACEHOLDER — not real statistics):
///   each country stores corruption in [0, 1] (default k_default_corruption)
///   optional .gsd field corruption
///   (anti-corruption spending reduction is applied earlier in economy; see above)
///   if S > k_default_spending_level:
///     corruption -= k_corruption_spend_rate * (S - k_default_spending_level)
///   if S < k_default_spending_level:
///     corruption += k_corruption_spend_rate * (k_default_spending_level - S)
///   corruption clamped to [0, 1]
///   if corruption > k_corruption_high_threshold:
///     each owned region: unrest += k_corruption_high_unrest *
///       min(1, (corruption - threshold) / k_corruption_unrest_ramp)   (D-011)
///   does not change income, education, healthcare, population, or resource stocks
///
/// Approval (after corruption; PLACEHOLDER — not real statistics):
///   each country stores approval in [0, 1] (default k_default_approval)
///   optional .gsd field approval
///   if country owns no regions: approval unchanged
///   else:
///     avg_unrest = mean unrest of owned regions
///     fiscal = (treasury == 0 ? k_approval_broke_penalty : 0)
///              + min(k_approval_debt_penalty_cap,
///                    k_approval_debt_weight * debt_ratio * interest_rate)
///       (debt service, not the stock: stage 1)
///     unemployment_penalty = min(k_approval_unemployment_cap,
///         k_approval_unemployment_weight * mean of max(0, unemployment - default))
///     inflation_penalty = min(k_approval_inflation_cap,
///         k_approval_inflation_weight * max(0, inflation - k_default_inflation))
///     living standard uses owned non-rebelling regions only:
///       region gdp is a per-person index (k_default_region_gdp = reference)
///       ratio = (sum(gdp * population) / sum(population)) / k_default_region_gdp
///       living = clamp(k_approval_living_weight * (ratio - 1),
///                      -k_approval_living_cap, k_approval_living_cap)
///       population 0 → living 0 (no division). Reference GDP per person
///       leaves the target unchanged. Derived; not saved.
///     target = clamp(k_default_approval
///                    - k_approval_unrest_weight * avg_unrest
///                    + k_approval_spend_weight * (S - k_default_spending_level)
///                    - fiscal - unemployment_penalty - inflation_penalty
///                    + living, 0, 1)
///     (fiscal is 0 when treasury > 0 and debt is 0)
///     approval moves toward target by ≤ k_approval_adjust_step
///   if approval < k_approval_low_threshold:
///     each owned region: unrest += k_approval_low_unrest
///   (rebellion later subtracts k_rebellion_approval_penalty_share times the
///    rebelling population share)
///   low approval reduces that day's tax income (see Tax); does not change
///   spending, corruption, education, healthcare, population, or resource stocks
///
/// Inflation (after approval; PLACEHOLDER — yearly rate, not real statistics):
///   each country stores inflation in [k_inflation_min, k_inflation_max]
///     (default k_default_inflation)
///   optional .gsd field inflation
///   debt_ratio = debt / national_gdp when national_gdp > 0, else debt / k_inflation_debt_scale
///   price_index = mean of the owner's domestic food, energy, and materials
///     prices (the index already computed after trade; 1 is neutral; not saved)
///   price_term = k_inflation_price_weight * max(0, price_index - 1)
///     (prices at or below 1 add nothing, so easing drops the target back
///      toward the low baseline plus any debt or spending pressure)
///   Economy stage 1 (Phillips curve, macro.hpp): debt no longer enters.
///   expected = macro.expected_inflation (k_default_inflation before calibration)
///   gap_term = MacroParams::k_phillips_slope * macro.output_gap
///   target = clamp(expected + gap_term
///                  + k_inflation_spend_weight * max(0, S - k_default_spending_level)
///                  + price_term,
///                  k_inflation_min, k_inflation_max)
///   inflation moves toward target by ≤ k_inflation_adjust_step
///   if inflation > k_inflation_high_threshold:
///     each owned region: unrest += k_inflation_high_unrest
///     (same unrest field and rebellion timer; no separate price unrest)
///   high inflation also lowers the approval target and cuts real tax income
///     (see Approval and Tax). It does not change debt, corruption, or population
///
/// Interest rate (after inflation; PLACEHOLDER — yearly rate, not real statistics):
///   each country stores interest_rate in [0, 1] (default k_default_interest_rate)
///   optional .gsd field interest_rate
///   debt_ratio as in Stability (0 when debt is 0)
///   Economy stage 1 (Taylor rule + risk premium, macro.hpp):
///   target = clamp(macro_policy_rate(C) + risk_premium(debt_ratio), 0, 1)
///     macro_policy_rate = max(0, r* + π + 0.5(π − π*) + 0.5·gap)
///     (debt 0 and inflation at its default leave the target at the stored
///      default rate; easing both drops the extra terms back toward the base)
///   interest_rate moves toward target by ≤ k_interest_rate_adjust_step
///   does not accrue debt interest here (charged once in economy; see National debt)
///   does not change inflation, income, treasury, debt, approval, corruption, or population
///
/// Crime (after interest rate; PLACEHOLDER — not real statistics):
///   each region stores crime in [0, 1] (default k_default_crime)
///   optional .gsd field crime
///   (policing spending reduction is applied earlier in economy; see above)
///   target = clamp(k_crime_base + k_crime_unemployment_weight * unemployment, 0, 1)
///   crime moves toward target by ≤ k_crime_adjust_step
///   if crime > k_crime_high_threshold: unrest += k_crime_high_unrest
///   does not change unemployment, income, treasury, debt, interest, inflation,
///   approval, corruption, or population
///
/// GDP (after crime; PLACEHOLDER — not real statistics):
///   each region stores gdp >= 0 (default k_default_region_gdp)
///   optional .gsd field gdp
///   gdp += gdp * (k_gdp_infra_rate * infrastructure
///                 + k_gdp_education_rate * education
///                 - k_gdp_unemployment_rate * unemployment
///                 - k_gdp_unrest_rate * unrest)
///   if owner inflation > k_default_inflation:
///     gdp -= gdp * k_gdp_inflation_penalty_rate * (inflation - k_default_inflation)
///   if owner corruption > k_default_corruption:
///     gdp -= gdp * k_gdp_corruption_penalty_rate * (corruption - k_default_corruption)
///   if healthcare < k_gdp_healthcare_threshold:
///     gdp -= gdp * k_gdp_healthcare_penalty_rate
///            * (k_gdp_healthcare_threshold - healthcare)
///   if education < k_gdp_education_threshold:
///     gdp -= gdp * k_gdp_education_penalty_rate
///            * (k_gdp_education_threshold - education)
///   if crime > k_default_crime:
///     gdp -= gdp * k_gdp_crime_penalty_rate * (crime - k_default_crime)
///   if unrest > k_gdp_unrest_threshold:
///     gdp -= gdp * k_gdp_unrest_penalty_rate
///            * (unrest - k_gdp_unrest_threshold)
///   energy/materials empty+shortage GDP penalties are applied later in the
///     resources step (after produce/consume/share/trade) so they use same-day
///     stocks; rates unchanged (see Regional resources)
///   fiscal feedback (0 at default tax 0.5, spending 0.5, debt 0, program levels 0):
///     if tax > k_default_tax_rate:
///       gdp -= gdp * k_gdp_tax_burden_rate * (tax - k_default_tax_rate)
///     gdp += gdp * k_gdp_budget_spend_rate * (S - k_default_spending_level)
///     debt acts through the rate (stage 1; the "debt" contribution line):
///       gdp -= gdp * k_rate_demand_effect / 365
///              * (interest_rate − expected inflation − r*)
///     program = mean(infrastructure, education, healthcare, research, agriculture investment)
///     gdp += gdp * k_gdp_program_rate * program
///   sector output (ephemeral; not saved; sums to regional gdp):
///     anchor shares agriculture 0.20, industry 0.30, services 0.50
///     agriculture weight rises with agriculture spending and falls when food
///       is below a one-day reserve (coverage 1 at or above that reserve)
///     industry weight rises with the mean of energy and materials spending
///       and with the mean coverage of those two stocks
///     services weight rises with the mean of education, healthcare, and
///       research investment (each default 0, so the anchor is unchanged)
///     the three weights are normalized to shares of gdp
///     real GDP also moves by k_gdp_sector_rate * (spend_index - 1) * gdp
///       spend_index uses the same spending multipliers without the stock
///       coverage, so it is 1 when those sliders are 0. A shortage still
///       changes the mix, and the existing energy/materials penalties still
///       change the level. Agriculture spending also remains inside `program`.
///   trend real GDP growth (ephemeral; not saved; save version stays v40):
///     investment = mean(research, education, infrastructure investment)
///       (each default 0)
///     fiscal = fiscal_gap / national_gdp (0 when national GDP is 0)
///       fiscal_gap is this day's budget balance minus the balance the same
///       base would post at default tax, public spending, military spending,
///       and zero program sliders. Interest is omitted from the gap, so a
///       default-slider day with no debt adds 0. The gap is 0 before an
///       economy day, which leaves apply_gdp_day on its own unchanged.
///     (stage 1: debt load left the trend; it acts through the interest rate.
///      k_gdp_trend_debt is unused and kept only for reference)
///     trend = clamp(k_gdp_trend_investment * investment
///                   + k_gdp_trend_fiscal * fiscal,
///                   -k_gdp_trend_cap, k_gdp_trend_cap)
///     gdp += gdp * trend
///   gdp = max(0, gdp)
///   does not change unrest, crime, education, healthcare, corruption,
///   inflation, treasury, debt, unemployment, energy, or materials
///   (tax income uses national_gdp derived from current gdp; see Tax above)
///
/// Rebellion (after gdp; placeholder; rebels fight in forces.hpp):
///   if unrest >= k_rebellion_unrest_threshold (0.75): high_unrest_days += 1
///   else: high_unrest_days = 0
///   if high_unrest_days >= k_rebellion_days_required (30): rebelling = true
///   if unrest < k_rebellion_end_unrest (0.40):
///     rebelling = false; rebelling_days = 0
///   while rebelling: region GDP is excluded from national_gdp; unrest does not
///     drift down in the stability step; rebelling_days += 1 each day
///   Rebellion effects scale with the rebelling population share of the
///   owner (population-weighted; equal shares by count if population is 0),
///   so splitting a region into smaller ones does not multiply them.
///   after flags update: siblings gain k_rebellion_spread_unrest_share * share
///     to every other region with the same country id (not across countries);
///     unrest clamped to [0, 1]
///   each country: approval -= k_rebellion_approval_penalty_share * share (was per
///     region count); clamp to [0, 1]; no rebelling regions → unchanged
///   secession (deterministic region order; no battles):
///     a country whose every region is ready to secede does not secede; it
///       changes government instead (approval resets to default, rebellion ends)
///     if rebelling_days >= k_secession_rebelling_days_required (60):
///       region becomes a new country (id "s_" + region.id; unique iso2)
///       ownership moves; parent no longer owns the region
///       treasury/debt/army_strength split by region.gdp / sum(parent owned
///         regional gdp) (conserved; if parent gdp sum is 0, share = 1/owned_count)
///       breakaway starts with default spending/tax; army is only the GDP share
///         (no default starting army on top); inherits region stocks, population,
///         unrest, gdp; seceded_from = parent id
///       relation(parent, breakaway) = k_relation_hostile_threshold
///       region clears rebelling / rebelling_days / high_unrest_days
///       completed secession is not reversed if unrest later falls
///   rebel force (fix log items 2 and 3): the day a region starts rebelling,
///     k_rebel_army_share * its population share of the owner's
///     army_strength defects to it (region.rebel_strength, saved). The owner
///     fights it with companies (forces.hpp); securing the region lowers its
///     unrest. When the rebellion ends the force disbands; when the owner's
///     government changes it rejoins the army; on secession the breakaway
///     keeps it on top of its GDP share of the owner's remaining army.
///   each owned rebelling region (before same-day secession) ties down
///     k_rebellion_army_tie_down_share * share army from the owner (clamp ≥ 0);
///     last_army_tied_down records that day's total (ephemeral; --report)
///   five stages (unrest_stage; after the flags update, before secession),
///   each scaled by that stage's population share of the owner:
///     grumbling (unrest >= 0.45): warning only, no effect
///     protests (unrest >= 0.60): approval -= k_protest_approval_penalty_share * share
///     strikes/riots (unrest >= 0.75, not yet rebelling): region gdp *=
///       (1 - k_riot_gdp_loss_rate); approval -= k_riot_approval_penalty_share
///       * share; siblings gain k_riot_spread_unrest_share * (share - own)
///     insurgency (rebelling): the rebellion effects above
///     civil war (rebelling_days >= 30): extra k_civil_war_army_tie_down_share
///       * share army tied down and k_civil_war_spread_unrest_share * (share -
///       own) sibling unrest; secession still needs 60 rebelling days
///
/// Population (after rebellion; PLACEHOLDER — not real statistics):
///   default starting population when .gsd omits it: k_default_region_population
///   growth = population * k_population_growth_rate * (1 - unrest)
///   if healthcare < k_healthcare_low_threshold: growth *= k_healthcare_low_growth_factor
///   population = max(0, population + growth)
///
/// Regional resources (after population; PLACEHOLDER — not real statistics):
///   each region stores food, energy, materials >= 0
///   optional .gsd fields food / energy / materials
///   when .gsd omits a stock (new game): starting_resource_stock(population)
///     = population * k_food_consumption_per_population * k_starting_resource_days
///     (~90 days of daily use; day-1 default game does not empty stocks)
///   k_default_resource_stock remains the fallback for older saves missing stock fields
///   spending flat gains (agriculture / energy / materials) applied in economy
///   each non-rebelling region also produces differentiated stocks:
///     daily_use_X = population * k_X_consumption_per_population
///     prod_factor = (production / k_placeholder_region_production)
///                  * (0.5 + infrastructure)
///                  * (1 + k_research_production_factor * owner.research_level)
///     base_X = daily_use_X * prod_factor
///       (defaults → base_X == daily_use_X, so stocks hold roughly steady)
///     food_out = base_food * (1 + k_resource_primary_boost * Ag
///                              + k_resource_secondary_boost * En
///                              + k_resource_secondary_boost * Mt)
///              * (1 - k_shortage_output_cut * (1 - input_coverage))
///     energy_out / materials_out: same form with En / Mt as the primary spend
///     input_coverage is 1 at or above a one-day reserve of each good, so a
///     stocked region keeps the old output; an empty basket cuts output by
///     k_shortage_output_cut
///     rebelling regions produce 0
///   a new game replaces the output, sharing and trade rules below with the
///     ones in goods.hpp (seed_goods_output); these stay for unseeded worlds
///   each day: food -= daily_use_food; food = max(0, food); same for energy/materials
///   domestic sharing (same country, non-rebelling only; deterministic order):
///     reserve_X = daily_use_X * k_resource_shortage_coverage_days
///     donors with stock > reserve cover receivers with stock < reserve
///     transfer conserves the resource (donor loses what receiver gains)
///     no cross-country sharing; rebelling regions neither give nor receive
/// Bilateral relations (after population; PLACEHOLDER):
///   unordered pair score in [-1, 1], default 0 (neutral); deterministic pair order
///     by country vector indices (i < j)
///   each country stores a directed stance toward every other country in [-1, 1],
///     default 0 (simulation decision via set_stance / --stance)
///   each day for pair (i, j):
///     target = 0.5 * (stance_i→j + stance_j→i)
///     if either stance != 0: relation moves toward target by k_relation_stance_step
///     else: relation drifts toward 0 by k_relation_decay_step
///     clamp relation to [-1, 1]
///   alliances (unordered; default none):
///     form when both directed stances >= k_relation_friendly_threshold and
///       relation > k_relation_hostile_threshold and neither side sanctions
///       and the pair is not at war
///     end when either stance < k_relation_friendly_threshold or
///       relation <= k_relation_hostile_threshold or either side sanctions
///       or the pair is at war
///     while allied and relation < k_alliance_relation_target: relation also
///       moves toward that target by k_alliance_relation_step (in addition to
///       stance/decay; still clamped; does not pull down when already above)
///     does not add a separate trade rule (hostile already blocks trade; allies
///       are never hostile by construction)
///     default new game has no alliances; breakaways start hostile → not allied
///   foreign aid (player decision via send_aid / --aid; PLACEHOLDER):
///     donor sends treasury to recipient; amount conserved (min(request, donor treasury))
///       in value: the recipient gets it in its own units (convert_treasury)
///     reject self-aid and negative amounts; never creates money or debt for aid
///     relation += sent * k_aid_relation_per_treasury_unit (clamp [-1, 1])
///     does not form alliances by itself; hostile pairs may still receive aid
///     last_aid_sent / last_aid_received accumulate until cleared at advance_day start
///     default new game sends no aid
///   sanctions (player decision via set_sanction / --sanction; PLACEHOLDER):
///     directed: A sanctioning B is independent of B sanctioning A; reject self-sanction
///     while either side sanctions the other: no international trade between them
///       (in addition to the hostile-relation trade block)
///     each day while either side sanctions: relation -= k_sanction_relation_step
///       (clamp [-1, 1]; does not instantly jump to hostile)
///     imposing sanctions ends any alliance between the pair immediately; lifting
///       does not restore the alliance unless formation rules apply again
///     default new game has no sanctions
///   war / peace (player decision via set_war / --war; PLACEHOLDER; political only):
///     mutual unordered: declaring war makes both at war; reject self-war
///     declare: relation = min(relation, k_relation_hostile_threshold); end alliance
///     sanctions between the pair are left unchanged (trade already blocked by war)
///     while at war: no international trade; after daily relation updates, clamp
///       relation to <= k_relation_hostile_threshold (stance drift cannot raise it)
///     peace: clears war only; does not restore alliance or make relation friendly
///     default new game has no wars
///   trade agreements (player decision via propose_trade_pact in diplomacy.hpp;
///     PLACEHOLDER; unordered; saved as optional keys inside v48):
///     form only when the pair can trade (no war, no sanctions, not hostile)
///     each day while active: the relation target (mean of stances) is lifted
///       by k_pact_relation_lift up to k_pact_relation_target
///       (pact_relation_target); AI partners also add
///       AssessmentParams::k_trade_pact to their stance; ends when the pair
///       can no longer trade (war, sanctions either way, hostile relation)
///     each partner's treasury += k_pact_income_rate * min(partner GDPs) / 365
///       (each further agreement counts k_pact_next_share of the one before)
///       a day, the smaller GDP compared in US dollars and paid in each
///       partner's own units (period.trade; last_pact_income). Unlike the
///       private resource trade below, this is a budget line (customs and
///       state business), so it reaches fiscal-calibrated treasuries too
///     resource-trade prices between partners count relation + k_pact_price_bonus
///   does not change treasury, debt, or resource stocks by itself (except via
///     send_aid and trade agreement income)
///
///   international trade (after domestic sharing):
///     a country whose non-rebelling regions are still short may buy from
///       another country's non-rebelling surplus above reserve
///     unit price = base_price * buyer_factor * seller_factor * relation_factor,
///       clamped to [base * k_trade_price_min_factor, base * k_trade_price_max_factor]
///     base_price is the anchor (food 0.10, energy 0.12, materials 0.15), not a
///       real-world quote
///     buyer_factor rises with how empty the buyer is versus its reserve, and
///       rises further when the buyer's production cannot cover that use
///     seller_factor falls as surplus / reserve grows, and falls further when
///       the seller's production is high (the stock is easy to replace)
///     relation_factor = 1 - k_trade_relation_discount * relation
///       (neutral 0 leaves the price unchanged; friendlier is cheaper; a cold
///       but still-legal relation is dearer)
///     payment = qty * unit price
///     buyer pays from treasury, else unpaid amount → debt; seller treasury += pay
///     the cash and any unpaid import are period contributions ("trade")
///     no trade when relation(buyer, seller) <= k_relation_hostile_threshold
///       or when either country sanctions the other
///       or when the pair is at war
///       (default relation 0 remains tradeable if no sanctions/war)
///     rebelling regions neither buy nor sell; no same-country trade here
///     deterministic country then region order
///     default new game (steady production + ~90-day stocks) does not trade
///     ephemeral last_trade_balance / per-resource import+export qty for --report
///     (daily flow only; not saved)
///   after trade:
///     if food == 0: unrest += k_food_empty_unrest
///     else if food < reserve_food:
///       unrest += k_food_shortage_unrest * (1 - food / reserve_food)
///     if energy == 0: gdp -= gdp * k_gdp_energy_empty_penalty_rate
///     else if energy < reserve_energy:
///       gdp -= gdp * k_gdp_energy_shortage_penalty_rate * severity
///     same empty/shortage form for materials; gdp = max(0, gdp)
///     (shortage rate < empty rate; empty stays at least as strong)
///     domestic prices (separate from trade_unit_price; not saved):
///       coverage = stock / one-day reserve
///       coverage < 1: price = 1 + k_domestic_shortage_price * (1 - coverage)
///       coverage > 1: price = 1 - k_domestic_surplus_ease * glut
///         glut = (coverage - 1) / coverage, so a deep surplus eases toward
///         1 - k_domestic_surplus_ease and exact reserve stays at 1
///       real GDP then moves by k_gdp_domestic_price_rate * (1 - price) * gdp
///         (a high price cuts real growth; a low price eases it)
///       measured on post-trade stocks, so an import that refills the reserve
///       removes that good's domestic price pressure the same day
///   country goods trade (ephemeral; not saved; save version stays v40),
///     after those prices, on the same post-trade stocks:
///       position is 0 on a one-day reserve, approaches +1 in a deep surplus,
///       and is -(1 - coverage) in a shortage
///       exports scale the producing sector: agriculture output times a food
///       surplus, and half of industry output for an energy or materials surplus
///       imports scale the anchor share of GDP (agriculture 0.20; industry
///       split in half across energy and materials) times the shortage, so a
///       collapsed sector still buys what it is short
///       services are not traded
///       default sector sliders and stocks on the reserve export and import
///       nothing, so GDP and the treasury stay put; a surplus or shortage in
///       the data is what moves them
///       net = exports − imports
///       gdp += k_net_export_rate * net (then floored at 0)
///       treasury += k_net_export_rate * net the same day; an unpaid import
///       bill becomes debt. Both are the "net_exports" contribution
///   unrest clamped to [0, 1]
struct EconomyParams {
  static inline double k_placeholder_initial_treasury = 100.0;
  static inline double k_placeholder_region_production = 10.0;
  static inline double k_placeholder_upkeep_per_region = 2.0;
  static inline double k_placeholder_broke_unrest_raise = 0.01;
  static inline double k_placeholder_stable_unrest_recover = 0.0005;
  /// Share of the gap to baseline unrest recovered per day, when that is larger
  /// than the flat step (balance D-008).
  static inline double k_unrest_recover_rate = 0.01;
  /// Unrest per unit of debt/GDP, capped so one day cannot skip the rebellion timer.
  static inline double k_debt_unrest_rate = 0.01;
  static inline double k_debt_unrest_cap = 0.02;
  static inline double k_default_spending_level = 0.5;
  static inline double k_placeholder_public_spend_per_region = 3.0;
  static inline double k_placeholder_spend_unrest_relief = 0.004;
  static inline double k_default_tax_rate = 0.5;
  static inline double k_placeholder_tax_unrest_pressure = 0.004;
  /// Harsh policy (D-018): daily unrest per unit of tax above
  /// k_harsh_tax_rate or spending below k_harsh_spending_level, on top of the
  /// linear terms. With recovery pulling at k_unrest_recover_rate a day, one
  /// harsh lever settles in protests and both together end in revolt. Both
  /// limits sit outside the AI's slider range (k_ai_tax_max 0.80 is reachable
  /// only in theory: the AI targets at most 0.62 tax and 0.35 spending).
  static inline double k_harsh_policy_unrest = 0.015;
  static inline double k_harsh_tax_rate = 0.70;
  static inline double k_harsh_spending_level = 0.30;
  /// Share of statutory tax that is income tax. Exact in binary.
  static inline double k_revenue_income_share = 0.5;
  /// Share of statutory tax that is consumption tax. Production tax is the rest.
  static inline double k_revenue_consumption_share = 0.25;
  /// Income-tax yield lost per unit of unemployment above the default rate.
  static inline double k_revenue_unemployment_yield = 0.5;
  /// Consumption-tax yield lost per unit the domestic price index sits above 1.
  static inline double k_revenue_price_yield = 0.5;
  static inline double k_default_military_spending = 0.25;
  static inline double k_placeholder_military_cost_per_region = 4.0;
  static inline double k_placeholder_army_growth_per_region = 0.5;
  static inline double k_placeholder_initial_army_strength = 10.0;
  static inline double k_army_upkeep_per_strength = 0.1;
  /// Active personnel represented by one army point. Exact in binary.
  static inline double k_personnel_per_strength = 10000.0;
  /// Military spending / GDP that seeds the default slider. 2% of GDP → 0.25.
  static inline double k_military_gdp_share_at_default = 0.02;
  /// Strength whose daily upkeep equals military_cost at spending 1, per region.
  /// 0.25 * this is the placeholder army of 10 for one region.
  static inline double k_army_supported_per_region = 40.0;
  /// Share of population that can be under arms. Above this, recruitment stops.
  static inline double k_max_mobilization = 0.20;
  /// Neutral readiness. Matches the default military slider. Saved.
  static inline double k_default_readiness = 0.25;
  /// Daily step of readiness toward its spending-and-research target.
  static inline double k_readiness_step = 0.01;
  /// Readiness target is military_spending * (1 + this * research_level).
  static inline double k_research_readiness_factor = 0.5;
  /// Power projection = deterrence * (this + research_level).
  static inline double k_projection_research_base = 0.25;
  /// Unrest removed per point of deterrence above the placeholder score.
  static inline double k_deterrence_unrest = 0.0004;
  /// Unrest removed per point of power projection above the placeholder score.
  static inline double k_projection_unrest = 0.0004;
  /// Cap on military unrest relief so one day cannot clear a rebellion.
  static inline double k_military_unrest_cap = 0.01;
  static inline double k_rebellion_unrest_threshold = 0.75;
  static inline double k_rebellion_end_unrest = 0.40;
  static constexpr std::uint32_t k_rebellion_days_required = 30;
  /// Further consecutive days spent rebelling before secession (after the
  /// 30-day start threshold has already made the region rebelling).
  static constexpr std::uint32_t k_secession_rebelling_days_required = 60;
  /// Daily unrest added to every sibling region when the whole population
  /// rebels; scaled by the rebelling population share (not region count).
  static inline double k_rebellion_spread_unrest_share = 0.01;
  /// Daily approval lost when the whole population rebels (population share).
  static inline double k_rebellion_approval_penalty_share = 0.005;
  /// PLACEHOLDER army tied down per owned rebelling region each day.
  /// Daily army strength tied down when the whole population rebels.
  static inline double k_rebellion_army_tie_down_share = 0.25;
  /// Share of a rebelling region's population share of the owner's army
  /// that defects to the rebels the day the rebellion starts. PLACEHOLDER.
  static inline double k_rebel_army_share = 1.0;
  /// Five unrest stages (DESIGN.md "Stability and rebellion"): grumbling ->
  /// protests -> strikes/riots -> insurgency -> civil war, then secession.
  /// Grumbling and protests are read from today's unrest; strikes/riots is
  /// unrest at or above k_rebellion_unrest_threshold before the 30-day timer
  /// makes the region rebel; insurgency is rebelling; civil war is rebelling
  /// for k_civil_war_rebelling_days or more. PLACEHOLDER thresholds.
  static inline double k_grumbling_unrest_threshold = 0.45;
  static inline double k_protest_unrest_threshold = 0.60;
  static constexpr std::uint32_t k_civil_war_rebelling_days = 30;
  /// Daily approval lost when the whole population protests (population share).
  static inline double k_protest_approval_penalty_share = 0.002;
  /// Daily approval lost when the whole population strikes or riots.
  static inline double k_riot_approval_penalty_share = 0.003;
  /// Daily fraction of a striking/rioting region's GDP lost to stoppages.
  static inline double k_riot_gdp_loss_rate = 0.001;
  /// Daily unrest added to sibling regions when the whole population riots.
  static inline double k_riot_spread_unrest_share = 0.005;
  /// Extra daily army tied down, on top of insurgency, when the whole
  /// population is in civil war (so civil war ties down twice as much).
  static inline double k_civil_war_army_tie_down_share = 0.25;
  /// Extra daily sibling unrest, on top of insurgency, in civil war.
  static inline double k_civil_war_spread_unrest_share = 0.01;
  static inline double k_default_region_population = 1000000.0;
  static inline double k_population_growth_rate = 0.00005;
  static inline double k_default_infrastructure = 0.5;
  static inline double k_default_infrastructure_investment = 0.0;
  static inline double k_placeholder_infra_invest_cost_per_region = 3.0;
  static inline double k_placeholder_infra_invest_gain = 0.002;
  /// Slow enough that default production (no investment) still covers use for
  /// several years, so the starting stockpile is not exhausted.
  static inline double k_placeholder_infra_decay = 0.00001;
  /// Starting level for the program sliders in a new game, set by
  /// WorldState::seed_starting_programs (DECISIONS.md D-017). Where the PR 16
  /// pack has no spending share for a program, this neutral placeholder stands.
  /// The model default below stays 0, so model tests keep their baseline.
  static inline double k_neutral_program_spending = 0.25;
  /// Research sourced as R&D spending / GDP maps to the slider with this share
  /// at slider 1 (D-017). Approximate: the calibrated cost scale moves the
  /// realised share by country.
  static inline double k_research_share_at_full = 0.10;
  static inline double k_default_education_investment = 0.0;
  static inline double k_placeholder_edu_invest_cost_per_region = 3.0;
  static inline double k_placeholder_edu_invest_gain = 0.002;
  static inline double k_default_healthcare_investment = 0.0;
  static inline double k_placeholder_health_invest_cost_per_region = 3.0;
  static inline double k_placeholder_health_invest_gain = 0.002;
  static inline double k_default_anti_corruption_spending = 0.0;
  static inline double k_placeholder_anti_corruption_cost_per_region = 3.0;
  static inline double k_placeholder_anti_corruption_reduction = 0.002;
  static inline double k_default_policing_spending = 0.0;
  static inline double k_placeholder_policing_cost_per_region = 3.0;
  static inline double k_placeholder_policing_crime_reduction = 0.002;
  static inline double k_placeholder_policing_unrest_reduction = 0.002;
  static inline double k_default_welfare_spending = 0.0;
  static inline double k_placeholder_welfare_cost_per_region = 3.0;
  static inline double k_placeholder_welfare_unemployment_reduction = 0.002;
  static inline double k_default_research_spending = 0.0;
  static inline double k_placeholder_research_cost_per_region = 3.0;
  static inline double k_placeholder_research_education_gain = 0.001;
  static inline double k_default_research_level = 0.0;
  static inline double k_research_level_gain = 0.002;
  static inline double k_research_level_decay = 0.0001;
  static inline double k_research_production_factor = 0.5;
  /// Matching national spend boosts that resource's regional output.
  static inline double k_resource_primary_boost = 1.0;
  /// Cross-resource spend boost (weaker than primary).
  static inline double k_resource_secondary_boost = 0.1;
  static inline double k_default_stability_spending = 0.0;
  static inline double k_placeholder_stability_cost_per_region = 3.0;
  static inline double k_placeholder_stability_unrest_reduction = 0.002;
  static inline double k_default_agriculture_spending = 0.0;
  static inline double k_placeholder_agriculture_cost_per_region = 3.0;
  static inline double k_placeholder_agriculture_food_gain = 1.0;
  static inline double k_default_energy_spending = 0.0;
  static inline double k_placeholder_energy_cost_per_region = 3.0;
  static inline double k_placeholder_energy_stock_gain = 1.0;
  static inline double k_default_materials_spending = 0.0;
  static inline double k_placeholder_materials_cost_per_region = 3.0;
  static inline double k_placeholder_materials_stock_gain = 1.0;
  static inline double k_default_unemployment = 0.05;
  static inline double k_unemployment_unrest_weight = 0.25;
  static inline double k_unemployment_adjust_step = 0.002;
  static inline double k_unemployment_unrest_pressure = 0.002;
  /// Extra unemployment target per unit of the previous day's fractional GDP fall.
  static inline double k_unemployment_gdp_drop_weight = 1.0;
  /// Cap on that GDP-fall term so one crash cannot jump the target to 1.
  static inline double k_unemployment_gdp_drop_cap = 0.25;
  /// Extra target when food, energy, and materials are all below a one-day reserve.
  static inline double k_unemployment_shortage_weight = 0.15;
  /// Extra target while the owner is at war with any country.
  static inline double k_unemployment_war_pressure = 0.05;
  /// Extra target while the owner has at least one rebelling region.
  static inline double k_unemployment_rebellion_pressure = 0.05;
  /// Target relief per unit of education above the default level.
  static inline double k_unemployment_education_relief = 0.10;
  /// Target relief at full infrastructure investment.
  static inline double k_unemployment_investment_relief = 0.05;
  /// Target relief per unit of public spending above the neutral level.
  static inline double k_unemployment_spending_relief = 0.10;
  /// Share of regional output lost when every input stock is empty.
  static inline double k_shortage_output_cut = 0.5;
  /// Approval target drop per unit of unemployment above the default rate.
  static inline double k_approval_unemployment_weight = 0.25;
  static inline double k_approval_unemployment_cap = 0.20;
  static inline double k_default_debt = 0.0;
  static inline double k_default_debt_repayment = 0.0;
  static inline double k_debt_repayment_scale = 10.0;
  static inline double k_default_resource_stock = 100.0;
  static constexpr double k_food_consumption_per_population = 0.0001;
  static inline double k_food_empty_unrest = 0.001;
  static inline double k_food_shortage_unrest = 0.0005;
  static inline double k_energy_consumption_per_population = 0.0001;
  static inline double k_materials_consumption_per_population = 0.0001;
  /// Shortage band: stock below this many days of local daily use.
  static inline double k_resource_shortage_coverage_days = 1.0;
  /// Days of self-consumption covered by default starting stocks in new games.
  static constexpr double k_starting_resource_days = 90.0;

  /// New-game default stock when .gsd omits food/energy/materials.
  [[nodiscard]] static constexpr double starting_resource_stock(double population) noexcept {
    return population * k_food_consumption_per_population * k_starting_resource_days;
  }
  static inline double k_default_education = 0.4;
  static inline double k_education_gain_rate = 0.0004;
  static inline double k_education_decay = 0.00005;
  static inline double k_education_low_threshold = 0.3;
  static inline double k_education_low_unrest = 0.001;
  static inline double k_default_healthcare = 0.4;
  static inline double k_healthcare_gain_rate = 0.0004;
  static inline double k_healthcare_decay = 0.00005;
  static inline double k_healthcare_low_threshold = 0.3;
  static inline double k_healthcare_low_unrest = 0.001;
  static inline double k_healthcare_low_growth_factor = 0.5;
  static inline double k_default_corruption = 0.3;
  static inline double k_corruption_spend_rate = 0.0003;
  static inline double k_corruption_high_threshold = 0.6;
  static inline double k_corruption_high_unrest = 0.001;
  /// Corruption above the threshold by this much gives the full daily unrest;
  /// less gives a proportional share (D-011). Real countries start at
  /// 0.59-0.60 and drift a little; a hard step at 0.6 tipped Hungary and
  /// Tanzania into secession by year 2.
  static inline double k_corruption_unrest_ramp = 0.1;
  static inline double k_default_approval = 0.5;
  static inline double k_approval_unrest_weight = 0.4;
  static inline double k_approval_spend_weight = 0.1;
  static inline double k_approval_adjust_step = 0.002;
  static inline double k_approval_low_threshold = 0.3;
  static inline double k_approval_low_unrest = 0.001;
  static inline double k_approval_low_income_penalty = 0.10;
  /// Approval-target drop when the treasury is empty (0 when treasury > 0).
  static inline double k_approval_broke_penalty = 0.25;
  /// Approval-target drop per unit of debt/GDP, capped.
  /// Approval lost per point of debt service (debt/GDP × interest rate).
  static inline double k_approval_debt_weight = 1.0;
  static inline double k_approval_debt_penalty_cap = 0.15;
  /// Approval-target shift per unit GDP per person sits away from the reference
  /// (default regional GDP / default population). Positive when people are
  /// richer than that reference. Capped; not a saved field.
  static inline double k_approval_living_weight = 0.20;
  static inline double k_approval_living_cap = 0.15;
  static inline double k_default_inflation = 0.02;
  static inline double k_inflation_min = -0.05;
  static inline double k_inflation_max = 1.0;
  static inline double k_inflation_debt_weight = 0.04;
  static inline double k_inflation_debt_scale = 1000.0;
  static inline double k_inflation_spend_weight = 0.02;
  static inline double k_inflation_adjust_step = 0.0002;
  /// Extra inflation target per unit the domestic price index sits above 1.
  static inline double k_inflation_price_weight = 0.04;
  /// Share of tax income lost per unit of inflation above the baseline.
  static inline double k_inflation_purchasing_power = 0.5;
  /// Approval target drop per unit of inflation above the baseline.
  static inline double k_approval_inflation_weight = 0.5;
  static inline double k_approval_inflation_cap = 0.20;
  static inline double k_inflation_high_threshold = 0.10;
  static inline double k_inflation_high_unrest = 0.001;
  static inline double k_default_interest_rate = 0.04;
  static inline double k_interest_rate_base = 0.02;
  static inline double k_interest_rate_adjust_step = 0.0002;
  /// Extra yearly rate per unit of debt / national GDP.
  static inline double k_interest_debt_weight = 0.02;
  static inline double k_interest_rate_days_per_year = 365.0;
  static inline double k_default_crime = 0.3;
  static inline double k_crime_base = 0.2;
  static inline double k_crime_unemployment_weight = 0.5;
  static inline double k_crime_adjust_step = 0.0003;
  static inline double k_crime_high_threshold = 0.6;
  static inline double k_crime_high_unrest = 0.001;
  static inline double k_default_region_gdp = 1000.0;
  static inline double k_gdp_infra_rate = 0.0001;
  static inline double k_gdp_education_rate = 0.00005;
  static inline double k_gdp_unemployment_rate = 0.0002;
  static inline double k_gdp_unrest_rate = 0.0001;
  static inline double k_gdp_inflation_penalty_rate = 0.0005;
  static inline double k_gdp_corruption_penalty_rate = 0.0002;
  static inline double k_gdp_healthcare_threshold = 0.5;
  static inline double k_gdp_healthcare_penalty_rate = 0.0002;
  static inline double k_gdp_education_threshold = 0.5;
  static inline double k_gdp_education_penalty_rate = 0.0002;
  static inline double k_gdp_crime_penalty_rate = 0.0002;
  static inline double k_gdp_unrest_threshold = 0.5;
  static inline double k_gdp_unrest_penalty_rate = 0.0003;
  static inline double k_gdp_energy_empty_penalty_rate = 0.0002;
  /// Domestic price above 1 when a stock is empty (1 + this). Not a market quote.
  static inline double k_domestic_shortage_price = 1.0;
  /// How far a deep surplus can pull the domestic price below 1.
  static inline double k_domestic_surplus_ease = 0.5;
  /// Real GDP change per unit the domestic price sits away from 1.
  /// Sized so a deep surplus, together with goods trade, stays inside a few
  /// percent of real growth a year at the default sliders.
  static inline double k_gdp_domestic_price_rate = 0.000025;
  static inline double k_gdp_materials_empty_penalty_rate = 0.0002;
  static inline double k_gdp_energy_shortage_penalty_rate = 0.0001;
  static inline double k_gdp_materials_shortage_penalty_rate = 0.0001;
  /// Extra GDP drag per unit of tax above the neutral rate. Neutral tax is unchanged.
  static inline double k_gdp_tax_burden_rate = 0.0004;
  /// GDP change per unit of public spending_level away from the neutral level.
  static inline double k_gdp_budget_spend_rate = 0.0002;
  /// GDP drag from debt / national GDP (0 when debt or GDP is 0).
  static inline double k_gdp_debt_ratio_rate = 0.0003;
  /// GDP support from the mean of the productive program levels (default 0).
  static inline double k_gdp_program_rate = 0.0002;
  /// Anchor shares of regional GDP. They sum to 1. Not saved.
  static inline double k_sector_agriculture_share = 0.20;
  static inline double k_sector_industry_share = 0.30;
  static inline double k_sector_services_share = 0.50;
  /// Extra weight on a sector per unit of its spending above the default 0.
  static inline double k_sector_spend_weight = 1.0;
  /// Real GDP change per unit the spend-weighted sector index sits away from 1.
  static inline double k_gdp_sector_rate = 0.0002;
  /// Trend growth per unit of mean(research, education, infrastructure investment).
  static inline double k_gdp_trend_investment = 0.00012;
  /// Trend growth per unit of fiscal_gap / national GDP. A surplus above the
  /// default-slider balance raises the trend; a deficit lowers it.
  static inline double k_gdp_trend_fiscal = 0.02;
  /// Trend drag per unit of debt / national GDP.
  static inline double k_gdp_trend_debt = 0.00005;
  /// Daily cap on the trend rate (about ±7% a year). Investment, fiscal stance,
  /// and debt load cannot push a single day past this.
  static inline double k_gdp_trend_cap = 0.0002;

  /// Largest move an AI government may make on one slider in a month.
  static inline double k_ai_slider_step = 0.02;
  static inline double k_ai_tax_min = 0.15;
  static inline double k_ai_tax_max = 0.80;
  static inline double k_ai_spend_min = 0.15;
  static inline double k_ai_spend_max = 0.85;
  static inline double k_ai_military_min = 0.05;
  static inline double k_ai_military_max = 0.85;
  static inline double k_ai_program_max = 0.70;
  static inline double k_ai_repay_max = 0.80;
  /// Signals weaker than this do not move sliders.
  static inline double k_ai_pressure_deadband = 0.08;
  /// |budget_balance| / (gdp * this) saturates deficit pressure at 1.
  static inline double k_ai_deficit_gdp_fraction = 0.002;
  static inline double k_ai_deficit_min_scale = 1.0;
  /// Debt/GDP at or below this does not count as a debt load.
  static inline double k_ai_debt_ignore_ratio = 0.15;
  /// Inflation this far above the baseline saturates inflation pressure.
  static inline double k_ai_inflation_full_gap = 0.08;
  /// Unemployment this far above the baseline saturates unemployment pressure.
  static inline double k_ai_unemployment_full_gap = 0.15;
  /// Approval this far below the baseline saturates disapproval.
  static inline double k_ai_approval_full_gap = 0.25;
  /// |growth| inside this band is treated as flat. A drop of k_ai_growth_full
  /// (1% of GDP) saturates weak-growth pressure.
  static inline double k_ai_growth_deadzone = 0.0005;
  static inline double k_ai_growth_full = 0.01;
  /// GDP and treasury change per unit of net goods exports (exports − imports).
  /// The same small rate on both, so a reserve-neutral country does not move.
  /// A deep surplus would otherwise add several percent of real GDP a year.
  static inline double k_net_export_rate = 0.00005;
  /// Anchor unit prices for international resource trade (treasury per unit).
  /// Not real-world quotes. trade_unit_price scales them per deal.
  static inline double k_trade_food_price = 0.10;
  static inline double k_trade_energy_price = 0.12;
  static inline double k_trade_materials_price = 0.15;
  /// Extra price when the buyer is fully short of a one-day reserve.
  static inline double k_trade_shortage_premium = 1.0;
  /// Further premium when the buyer also cannot produce the good.
  static inline double k_trade_import_dependence = 1.0;
  /// How far a large surplus pulls the seller's unit revenue down.
  static inline double k_trade_surplus_discount = 1.0;
  /// Extra discount when the seller's production can replace the stock.
  static inline double k_trade_export_ease = 1.0;
  /// Price change per unit of bilateral relation. Positive relation is cheaper.
  static inline double k_trade_relation_discount = 0.25;
  /// Clamp on the combined price factor so a deal stays on the anchor's order.
  static inline double k_trade_price_min_factor = 0.25;
  static inline double k_trade_price_max_factor = 4.0;
  static inline double k_default_relation = 0.0;
  static inline double k_default_stance = 0.0;
  static inline double k_relation_stance_step = 0.002;
  static inline double k_relation_decay_step = 0.0005;
  /// Relation at or below this blocks international trade between the pair.
  static inline double k_relation_hostile_threshold = -0.5;
  /// Report lists partners at or above this as friendly; also the mutual stance
  /// floor required to form/keep an alliance.
  static inline double k_relation_friendly_threshold = 0.5;
  /// Allied pairs drift relation toward this level (in addition to stance/decay).
  static inline double k_alliance_relation_target =
      k_relation_friendly_threshold;
  /// PLACEHOLDER daily step toward k_alliance_relation_target while allied.
  static inline double k_alliance_relation_step = 0.001;
  /// PLACEHOLDER relation gain per treasury unit of foreign aid sent.
  static inline double k_aid_relation_per_treasury_unit = 0.001;
  /// PLACEHOLDER daily relation worsening while either side sanctions the other.
  static inline double k_sanction_relation_step = 0.001;

  // --- Trade agreements (player diplomacy; PLACEHOLDER values) -----------
  /// While a trade agreement holds, the pair's relation target (the mean of
  /// both stances) is lifted by k_pact_relation_lift, up to
  /// k_pact_relation_target; a warmer target is left alone. The relation
  /// moves there at the usual k_relation_stance_step.
  static inline double k_pact_relation_lift = 0.3;
  static inline double k_pact_relation_target = 0.6;
  /// Yearly treasury income for each partner, as a share of the smaller
  /// partner's GDP (customs and business with a bigger market).
  static inline double k_pact_income_rate = 0.005;
  /// Agreements overlap: ranked by income, each earns this share of what the
  /// one before it would, so signing with the whole world pays about as much
  /// as a few good partners.
  static inline double k_pact_next_share = 0.75;
  /// Extra relation counted in resource-trade prices between partners
  /// (partners buy cheaper from each other).
  static inline double k_pact_price_bonus = 0.2;
  /// The other side accepts a trade agreement only above this relation.
  static inline double k_pact_accept_relation = -0.2;
  /// Relation lost when one side cancels an agreement.
  static inline double k_pact_cancel_penalty = 0.05;
};

/// Signed flows for the current simulation period. Ephemeral (not saved, not
/// part of equality). Treasury and debt lines are cash; GDP lines are the
/// change in the sum of owned regional GDP from each driver.
struct EconomyPeriod {
  double tax_income{0.0};
  /// Collected income tax (labor). Ephemeral. Yield is 1 at default unemployment.
  double income_tax{0.0};
  /// Collected production tax. Ephemeral. The residual share, yield 1.
  double production_tax{0.0};
  /// Collected consumption tax. Ephemeral. Yield is 1 when domestic prices are <= 1.
  double consumption_tax{0.0};
  /// Statutory tax not collected because an income or consumption yield was below 1.
  double tax_base_loss{0.0};
  /// Cash revenue minus costs minus interest charged. Ephemeral. Not a second cash flow.
  double budget_balance{0.0};
  /// Budget balance minus the default-slider balance on the same base.
  /// Ephemeral. Interest is not part of the gap. 0 before an economy day.
  double fiscal_gap{0.0};
  /// Tax income removed because inflation is above the baseline. Ephemeral.
  double purchasing_power{0.0};
  double upkeep{0.0};
  double public_spending{0.0};
  double military_spending{0.0};
  double infrastructure{0.0};
  double education{0.0};
  double healthcare{0.0};
  double anti_corruption{0.0};
  double policing{0.0};
  double welfare{0.0};
  double research{0.0};
  double stability{0.0};
  double agriculture{0.0};
  double energy{0.0};
  double materials{0.0};
  double army_upkeep{0.0};
  double interest_paid{0.0};
  double interest_unpaid{0.0};
  double debt_repayment{0.0};
  double borrowing{0.0};
  double trade{0.0};
  /// Of `trade`, single payments: a goods deal, an arms order, a hiring fee.
  /// Not a flow to count by the year.
  double deals{0.0};
  double trade_borrowing{0.0};
  /// Stage 2: real value of debt lost to inflation this day (debt is nominal).
  double debt_inflation_erosion{0.0};

  double gdp_infrastructure{0.0};
  double gdp_education{0.0};
  double gdp_unemployment{0.0};
  double gdp_unrest{0.0};
  double gdp_inflation{0.0};
  double gdp_corruption{0.0};
  double gdp_healthcare{0.0};
  double gdp_crime{0.0};
  double gdp_tax{0.0};
  double gdp_public_spending{0.0};
  double gdp_debt{0.0};
  double gdp_programs{0.0};
  double gdp_sectors{0.0};
  /// Real GDP change from the bounded trend rate. Ephemeral.
  double gdp_trend{0.0};
  /// Real GDP change from net goods exports. Ephemeral.
  double gdp_net_exports{0.0};
  /// Treasury cash from net goods exports (negative when imports are paid).
  double net_exports{0.0};
  /// Import bill that could not be paid and was added to debt.
  double net_exports_borrowing{0.0};
  double gdp_energy{0.0};
  double gdp_materials{0.0};
  double gdp_food_price{0.0};
  double gdp_energy_price{0.0};
  double gdp_materials_price{0.0};
  double gdp_floor{0.0};
  /// Stage 2: potential growth per person and the closing of the output gap.
  double gdp_potential{0.0};
  double gdp_gap_closing{0.0};
  double gdp_employment{0.0};
  /// Stage 5: GDP moved by the change in net exports (external.hpp).
  double gdp_external{0.0};
  /// Stage 6a: GDP moved by the change in the supply-chain factor (industry.hpp).
  double gdp_supply_chain{0.0};
  /// Output level from the national stocks (inertia.hpp).
  double gdp_inertia{0.0};
};

/// Live country entity.
struct CountryState {
  std::string id;
  std::string name;
  std::string iso2;
  std::string capital_region;
  double treasury{EconomyParams::k_placeholder_initial_treasury};
  double debt{EconomyParams::k_default_debt};
  double debt_repayment{EconomyParams::k_default_debt_repayment};
  /// Interest charged in the most recent economy day
  /// (`debt * interest_rate / k_interest_rate_days_per_year`).
  /// Ephemeral for `--report` (not saved; omitted from equality).
  double last_debt_interest{0.0};
  /// Net cash from the most recent international trade day
  /// (exports − imports; seller +, buyer −). Ephemeral; not saved.
  double last_trade_balance{0.0};
  double last_food_exported{0.0};
  double last_food_imported{0.0};
  double last_energy_exported{0.0};
  double last_energy_imported{0.0};
  double last_materials_exported{0.0};
  double last_materials_imported{0.0};
  /// Goods exports and imports from sector output and stock gaps, in output
  /// units (not the bilateral resource deals above). Ephemeral; not saved.
  double goods_exports{0.0};
  double goods_imports{0.0};
  /// Population-weighted domestic prices after the latest resource day.
  /// 1 is neutral (stock at a one-day reserve). Saved while any is above 1,
  /// because the next day's inflation, tax and politics read it; omitted from
  /// equality.
  double domestic_food_price{1.0};
  double domestic_energy_price{1.0};
  double domestic_materials_price{1.0};
  /// Army strength reduced by rebelling regions on the most recent rebellion day.
  /// Ephemeral for `--report` (not saved; omitted from equality).
  double last_army_tied_down{0.0};
  /// Treasury income from trade agreements on the latest trade day, and the
  /// number of agreements in force. Ephemeral; not saved.
  double last_pact_income{0.0};
  int trade_pact_count{0};
  /// Treasury aid sent/received since the last advance_day clear (ephemeral).
  double last_aid_sent{0.0};
  double last_aid_received{0.0};
  double spending_level{EconomyParams::k_default_spending_level};
  double tax_rate{EconomyParams::k_default_tax_rate};
  double military_spending{EconomyParams::k_default_military_spending};
  double army_strength{EconomyParams::k_placeholder_initial_army_strength};
  /// Training and equipment quality in [0, 1]. Rises with spending and research.
  double readiness{EconomyParams::k_default_readiness};
  double infrastructure_investment{EconomyParams::k_default_infrastructure_investment};
  double education_investment{EconomyParams::k_default_education_investment};
  double healthcare_investment{EconomyParams::k_default_healthcare_investment};
  double anti_corruption_spending{EconomyParams::k_default_anti_corruption_spending};
  double policing_spending{EconomyParams::k_default_policing_spending};
  double welfare_spending{EconomyParams::k_default_welfare_spending};
  double research_spending{EconomyParams::k_default_research_spending};
  double research_level{EconomyParams::k_default_research_level};
  double stability_spending{EconomyParams::k_default_stability_spending};
  double agriculture_spending{EconomyParams::k_default_agriculture_spending};
  double energy_spending{EconomyParams::k_default_energy_spending};
  double materials_spending{EconomyParams::k_default_materials_spending};
  double corruption{EconomyParams::k_default_corruption};
  double approval{EconomyParams::k_default_approval};
  double inflation{EconomyParams::k_default_inflation};
  double interest_rate{EconomyParams::k_default_interest_rate};
  /// Real tax revenue / GDP from the roster (saved from v44; stage 3).
  double tax_revenue_share{MacroParams::k_default_tax_revenue_share};
  /// Parent country id if this country was created by secession; else empty.
  std::string seceded_from;
  /// US dollars per unit of this country's GDP and treasury, fixed when the
  /// statistics pack seeds the country (sourced dollar GDP over game GDP, or
  /// the world average without a sourced figure) and inherited by a
  /// breakaway. 0 = no rate (placeholder worlds). Saved as an optional key.
  double usd_per_unit{0.0};
  /// Why treasury, debt, and GDP moved in the current period. Not saved.
  EconomyPeriod period{};
  /// National macro core state (saved from v42; see macro.hpp).
  MacroState macro{};
  /// Cause chain of the last macro settle (ephemeral; not saved).
  MacroExplain macro_explain{};
  /// External sector state (stage 5; saved from v45; see external.hpp).
  ExternalState external{};
  /// Cause chain of the last external day (ephemeral; not saved).
  ExternalExplain external_explain{};
  /// Sector accounts and supply chains (stage 6a; saved from v46; see industry.hpp).
  IndustryState industry{};
  /// Cause chain of the last supply-chain day (ephemeral; not saved).
  IndustryExplain industry_explain{};
  /// Effort pipelines, national stocks, ratchets and mass (saved from v51;
  /// see inertia.hpp). Not yet read by the daily simulation.
  InertiaState inertia{};
  /// Why the stocks moved on the latest day (ephemeral; not saved).
  InertiaExplain inertia_explain{};
  /// Political capital, laws in force and the legislative cooldown (saved
  /// from v51; see laws.hpp).
  GovernmentState government{};
  /// Regime, faction support (fix log item 20; politics.hpp).
  PoliticsState politics{};
  /// What people and lenders remember of the budget; player only (fiscal.hpp).
  FiscalMemory fiscal{};

  [[nodiscard]] friend bool operator==(const CountryState& a, const CountryState& b) noexcept {
    return a.id == b.id && a.name == b.name && a.iso2 == b.iso2 &&
           a.capital_region == b.capital_region && a.treasury == b.treasury && a.debt == b.debt &&
           a.debt_repayment == b.debt_repayment && a.spending_level == b.spending_level &&
           a.tax_rate == b.tax_rate && a.military_spending == b.military_spending &&
           a.army_strength == b.army_strength && a.readiness == b.readiness &&
           a.infrastructure_investment == b.infrastructure_investment &&
           a.education_investment == b.education_investment &&
           a.healthcare_investment == b.healthcare_investment &&
           a.anti_corruption_spending == b.anti_corruption_spending &&
           a.policing_spending == b.policing_spending &&
           a.welfare_spending == b.welfare_spending &&
           a.research_spending == b.research_spending &&
           a.research_level == b.research_level &&
           a.stability_spending == b.stability_spending &&
           a.agriculture_spending == b.agriculture_spending &&
           a.energy_spending == b.energy_spending &&
           a.materials_spending == b.materials_spending &&
           a.corruption == b.corruption && a.approval == b.approval &&
           a.inflation == b.inflation && a.interest_rate == b.interest_rate &&
           a.tax_revenue_share == b.tax_revenue_share &&
           a.seceded_from == b.seceded_from && a.usd_per_unit == b.usd_per_unit &&
           a.macro == b.macro &&
           a.external == b.external && a.industry == b.industry &&
           a.inertia == b.inertia && a.government == b.government && a.politics == b.politics &&
           a.fiscal == b.fiscal;
  }
};

/// Effort each engine's sliders ask for today (docs/INERTIA_ARCHITECTURE.md
/// 2.3): economy is the mean of energy, materials, agriculture,
/// infrastructure investment and research; legitimacy the mean of stability,
/// education, healthcare, anti-corruption and welfare; military the military
/// slider.
[[nodiscard]] EngineArray inertia_engine_inputs(const CountryState& country) noexcept;
/// Today's program sliders in StartSlider order (inertia.hpp).
[[nodiscard]] std::array<double, 7> inertia_start_sliders(const CountryState& country) noexcept;
/// A country's tier on a ratchet (0 when unseeded).
[[nodiscard]] std::uint8_t ratchet_tier(const CountryState& country, Ratchet ratchet) noexcept;
/// Experience a newly raised company starts with under veteran doctrine.
[[nodiscard]] double veteran_experience_floor(const CountryState& country) noexcept;
class WorldState;
/// Whether a country's forces reach beyond its neighbours: Forward Basing or
/// a credible deterrent.
[[nodiscard]] bool projects_power(const CountryState& country) noexcept;
/// Who keeps a country's trade routes open: itself, or the first ally that
/// projects power; nullptr when nobody does (D-057).
[[nodiscard]] const CountryState* route_guardian(const WorldState& world,
                                                 const CountryState& country) noexcept;
/// Share of newly blocked trade a country re-routes at once (stage 6a, raised
/// by Sanction-resistant, the Strategic Reserves Act and guarded routes).
[[nodiscard]] double immediate_diversion(const WorldState& world,
                                         const CountryState& country) noexcept;
/// News line for a ratchet crossing: "United Kingdom became a trusted
/// borrower", "Estonia lost its credible deterrent" (P3b).
[[nodiscard]] std::string milestone_text(const WorldState& world, const MilestoneEvent& event);

/// Relation target of a pair with a trade agreement, from the mean of the
/// two stances (see k_pact_relation_lift).
[[nodiscard]] double pact_relation_target(double stance_target) noexcept;

/// Taylor-rule policy rate for the country today (see macro.hpp).
[[nodiscard]] double macro_policy_rate(const CountryState& country) noexcept;

/// Homeland score: strength times readiness. Diplomacy can read this later.
[[nodiscard]] double military_deterrence(const CountryState& country) noexcept;

/// Abroad score: deterrence times (0.25 + research_level).
[[nodiscard]] double military_power_projection(const CountryState& country) noexcept;

/// Escalation stage of one region's unrest (DESIGN.md five stages; Calm is
/// below the first). Derived from saved region state, so it is not saved.
enum class UnrestStage : std::uint8_t {
  Calm = 0,
  Grumbling = 1,
  Protests = 2,
  StrikesRiots = 3,
  Insurgency = 4,
  CivilWar = 5,
};

/// Short lower-case name for display: "calm", "grumbling", "protests",
/// "strikes and riots", "insurgency", "civil war".
[[nodiscard]] std::string_view unrest_stage_name(UnrestStage stage) noexcept;

/// Why a region's unrest moved on the latest day ("why did this change").
/// Every daily change to RegionState::unrest is recorded under one cause.
enum class UnrestCause : std::uint8_t {
  Noise = 0,          // tiny daily random churn
  Tax,                // tax above or below the default rate
  PublicSpending,     // spending above the default level (relief)
  StabilitySpending,  // stability programme
  Policing,           // policing spending
  Military,           // deterrence and power projection above the baseline
  FiscalStress,       // empty treasury / risk premium and debt pressure
  Recovery,           // drift back toward the region's normal level
  LongStanding,       // offset for conditions the region already had at start
  Unemployment,       // joblessness above the natural rate
  Education,          // low education
  Healthcare,         // low healthcare
  Corruption,         // high corruption
  Approval,           // low government approval
  Inflation,          // high inflation
  Crime,              // high crime
  FoodShortage,       // food running short or out
  Spread,             // riots, rebels or civil war in sibling regions
  GovernmentChange,   // a change of government capped unrest
  LawChange,          // a law enacted or repealed in the last 30 days (laws.hpp)
  Count
};

inline constexpr std::size_t k_unrest_cause_count =
    static_cast<std::size_t>(UnrestCause::Count);

/// Per-cause unrest change, indexed by UnrestCause.
using UnrestCauses = std::array<double, k_unrest_cause_count>;

/// Display label for a cause, e.g. "Tax", "Low approval".
[[nodiscard]] std::string_view unrest_cause_name(UnrestCause cause) noexcept;

struct RegionState;

/// Stage of a region from its unrest and rebellion timers (see EconomyParams).
[[nodiscard]] UnrestStage unrest_stage(const RegionState& region) noexcept;

struct RegionState {
  std::string id;
  std::string country;
  std::string name;
  double unrest{0.0};
  double baseline_unrest{0.0};
  double production{EconomyParams::k_placeholder_region_production};
  std::uint32_t high_unrest_days{0};
  bool rebelling{false};
  /// Consecutive days spent rebelling (resets when rebellion ends).
  std::uint32_t rebelling_days{0};
  /// Army strength held by this region's rebels (saved from v48). Taken from
  /// the owner when the rebellion starts; fought down in engagements.
  double rebel_strength{0.0};
  double population{EconomyParams::k_default_region_population};
  double infrastructure{EconomyParams::k_default_infrastructure};
  double unemployment{EconomyParams::k_default_unemployment};
  double food{EconomyParams::k_default_resource_stock};
  double energy{EconomyParams::k_default_resource_stock};
  double materials{EconomyParams::k_default_resource_stock};
  double education{EconomyParams::k_default_education};
  double healthcare{EconomyParams::k_default_healthcare};
  double crime{EconomyParams::k_default_crime};
  double gdp{EconomyParams::k_default_region_gdp};
  /// GDP at the start of the latest GDP day. Ephemeral; not saved.
  double gdp_at_day_start{0.0};
  /// Fractional GDP fall over the latest GDP-and-shortage pass. 0 if GDP rose
  /// or held. Ephemeral; not saved. Unemployment reads it the next morning.
  double gdp_drop{0.0};
  /// Sector split of `gdp` after the latest GDP or resource-penalty pass.
  /// Sum to `gdp`. Ephemeral; not saved; omitted from equality.
  double agriculture_output{0.0};
  double industry_output{0.0};
  double services_output{0.0};
  /// Stage 2 (saved from v43): yesterday's structural output terms, set once
  /// the owner is calibrated; GDP moves by their change (see macro.hpp).
  StructureTerms structure{};
  bool structure_set{false};
  /// Stage 2 (saved from v43): unemployment target offset that makes the
  /// calibrated start an equilibrium, so level terms act only as changes.
  double unemployment_offset{0.0};
  bool unemployment_offset_set{false};
  /// Stage 2 (saved from v43): daily unrest from chronic conditions the
  /// region already had at calibration (high corruption, crime or
  /// inflation; low education, healthcare or approval). Those conditions
  /// are its normal; only new or extra ones add unrest.
  double chronic_unrest{0.0};
  /// Battle damage still standing in the region, in [0, 1] (saved from v51;
  /// docs/INERTIA_ARCHITECTURE.md 2.8). Not yet read by the simulation.
  double war_damage{0.0};
  /// Output of food, energy and materials as a multiple of the region's own
  /// use, before infrastructure, research, programs and sites (goods.hpp). Set for a
  /// new game by seed_goods_output; false keeps the old even output. Saved as
  /// an optional key.
  std::array<double, 3> goods_yield{1.0, 1.0, 1.0};
  bool goods_yield_set{false};
  /// Unrest change on the latest day, by cause. Sums to the day's change.
  /// Ephemeral; not saved; omitted from equality. Reset each advance_day.
  UnrestCauses unrest_causes{};
  /// Unrest each cause has added since the region began to grumble: why it
  /// may revolt (civil_war.hpp). Saved when any is set; cleared once calm.
  UnrestCauses grievances{};

  [[nodiscard]] friend bool operator==(const RegionState& a, const RegionState& b) noexcept {
    return a.id == b.id && a.country == b.country && a.name == b.name && a.unrest == b.unrest &&
           a.baseline_unrest == b.baseline_unrest && a.production == b.production &&
           a.high_unrest_days == b.high_unrest_days && a.rebelling == b.rebelling &&
           a.rebelling_days == b.rebelling_days &&
           a.rebel_strength == b.rebel_strength &&
           a.population == b.population && a.infrastructure == b.infrastructure &&
           a.unemployment == b.unemployment && a.food == b.food && a.energy == b.energy &&
           a.materials == b.materials && a.education == b.education &&
           a.healthcare == b.healthcare && a.crime == b.crime && a.gdp == b.gdp &&
           a.structure == b.structure && a.structure_set == b.structure_set &&
           a.unemployment_offset == b.unemployment_offset &&
           a.unemployment_offset_set == b.unemployment_offset_set &&
           a.chronic_unrest == b.chronic_unrest && a.war_damage == b.war_damage &&
           a.grievances == b.grievances && a.goods_yield == b.goods_yield &&
           a.goods_yield_set == b.goods_yield_set;
  }
};

/// Domestic price level for one good. 1 when `stock` equals `reserve`.
/// Above 1 in a shortage, below 1 in a surplus. Not the international trade price.
[[nodiscard]] double domestic_price_factor(double stock, double reserve) noexcept;

/// One region's goods trade in output units. Exports and imports are both >= 0.
/// `net` is exports − imports. Zero when food, energy, and materials sit on a
/// one-day reserve. Rebelling regions trade nothing. Services are not traded.
struct GoodsTrade {
  double exports{0.0};
  double imports{0.0};

  [[nodiscard]] double net() const noexcept { return exports - imports; }
};

[[nodiscard]] GoodsTrade region_goods_trade(const RegionState& region,
                                           const CountryState* owner) noexcept;

/// Unit price for one international trade deal. `buyer_stock` and `seller_stock`
/// are the resource being traded. Neutral relation and reference production
/// still move the price when stocks are short or in surplus.
[[nodiscard]] double trade_unit_price(double base_price, double consumption_per_population,
                                      const RegionState& buyer, double buyer_stock,
                                      double buyer_research, const RegionState& seller,
                                      double seller_stock, double seller_research,
                                      double relation) noexcept;

/// How a non-player government leans when it sets tax and spending.
/// Chosen by a stable hash of the ISO code. Not stored in the save.
enum class GovernmentPersonality : std::uint8_t {
  growth,
  austerity,
  populist,
  militarist,
};

/// Personality for an ISO code or country id. ASCII case is ignored.
/// The same text always returns the same personality.
[[nodiscard]] GovernmentPersonality government_personality(std::string_view iso_or_id) noexcept;
/// The country's personality: the one a new government brought in (an
/// election or a coup, politics.hpp), else government_personality of its ISO.
[[nodiscard]] GovernmentPersonality country_personality(const CountryState& country) noexcept;

/// Finds a country's place in the country list from its id without walking the
/// list: the daily steps ask hundreds of thousands of times. It is only a
/// hint. A find is checked against the list, and a miss falls back to walking
/// it, so countries may be added, removed or renamed without telling it. It
/// refreshes itself on first use after such a change, so two threads must not
/// read one WorldState at the same time.
class CountryLookup {
public:
  [[nodiscard]] std::size_t find(const std::vector<CountryState>& countries,
                                 std::string_view id) noexcept;

private:
  void rebuild(const std::vector<CountryState>& countries);

  std::vector<std::uint32_t> slots_;  // open addressing; index + 1, 0 = free
  std::size_t count_{0};              // countries listed when last built
};

/// What WorldState::fill_in_older_save had to fill in.
struct OldSaveFill {
  bool trade{false};      // trade, exchange rates and sectors
  bool ratings{false};    // Industry, Trust, Doctrine and political capital
  bool politics{false};   // regime and factions
  bool goods{false};      // what each region really makes
  bool companies{false};  // starting companies
  [[nodiscard]] bool any() const noexcept {
    return trade || ratings || politics || goods || companies;
  }
};

class WorldState {
public:
  WorldState() = default;

  static WorldState from_world_data(const data::WorldData& data);

  /// Seeds each country's external sector (stage 5) from the sourced
  /// statistics pack (data/world/statistics/indicators.csv): exports, imports
  /// and current account / GDP, reserves / GDP, the official exchange rate,
  /// and GDP in US dollars as the world-demand weight. Rows with status
  /// `missing` are skipped; `sourced` and `estimated` values are used. A
  /// country without both exports and imports keeps its external sector off.
  /// Also seeds the sector accounts (stage 6a) from agriculture, industry and
  /// manufacturing value added and natural-resource rents.
  /// Returns the number of countries whose external sector is now active.
  /// Call after from_world_data and before the first day.
  std::size_t seed_external_sector(const std::vector<data::StatRow>& rows);
  /// Starting program levels from the PR 16 pack (D-017): research from R&D
  /// spending / GDP. Returns the number of countries seeded.
  std::size_t seed_starting_programs(const std::vector<data::StatRow>& rows);
  /// What each region makes of food, energy and materials, from its farmland
  /// and deposits (goods.hpp, D-059). Call once for a new game, after
  /// from_world_data. Regions missing from the map make only the base share.
  /// Returns the number of regions found on the map.
  std::size_t seed_goods_output(const RegionMap& map);
  /// Call after loading a save: gives a save from an earlier build what the
  /// game has gained since, from the same data as a new game. Leaves a
  /// current save untouched, so loading does not change how a game goes on.
  OldSaveFill fill_in_older_save(const data::WorldData& roster,
                                 const std::vector<data::StatRow>& rows, const RegionMap* map);

  [[nodiscard]] const std::vector<CountryState>& countries() const noexcept { return countries_; }
  [[nodiscard]] const std::vector<RegionState>& regions() const noexcept { return regions_; }
  [[nodiscard]] std::vector<CountryState>& countries() noexcept { return countries_; }
  [[nodiscard]] std::vector<RegionState>& regions() noexcept { return regions_; }

  [[nodiscard]] std::size_t country_count() const noexcept { return countries_.size(); }
  [[nodiscard]] std::size_t region_count() const noexcept { return regions_.size(); }

  [[nodiscard]] const CountryState* find_country(std::string_view id) const noexcept;
  [[nodiscard]] CountryState* find_country(std::string_view id) noexcept;

  /// Daily army upkeep at the current strength and GDP scale.
  [[nodiscard]] double army_upkeep_of(const CountryState& country) const noexcept;

  /// Country the player controls (`id`); empty means none. Accepts `id` or `iso2`.
  /// Pass empty to clear. Returns false if a non-empty id/iso2 is unknown.
  bool set_player_country(std::string_view id_or_iso2) noexcept;
  [[nodiscard]] const std::string& player_country() const noexcept {
    return player_country_id_;
  }

  bool set_spending_level(std::string_view country_id, double level) noexcept;
  bool set_tax_rate(std::string_view country_id, double rate) noexcept;
  bool set_military_spending(std::string_view country_id, double level) noexcept;
  bool set_infrastructure_investment(std::string_view country_id, double level) noexcept;
  bool set_education_investment(std::string_view country_id, double level) noexcept;
  bool set_healthcare_investment(std::string_view country_id, double level) noexcept;
  bool set_anti_corruption_spending(std::string_view country_id, double level) noexcept;
  bool set_policing_spending(std::string_view country_id, double level) noexcept;
  bool set_welfare_spending(std::string_view country_id, double level) noexcept;
  bool set_research_spending(std::string_view country_id, double level) noexcept;
  bool set_stability_spending(std::string_view country_id, double level) noexcept;
  bool set_agriculture_spending(std::string_view country_id, double level) noexcept;
  bool set_energy_spending(std::string_view country_id, double level) noexcept;
  bool set_materials_spending(std::string_view country_id, double level) noexcept;
  bool set_debt_repayment(std::string_view country_id, double level) noexcept;
  /// Enacts or repeals a law for a country (laws.hpp): spends political
  /// capital, starts the legislative cooldown and 30 days of unrest. Returns
  /// why it was refused, or LawError::None.
  LawError enact_law(std::string_view country_id, std::string_view law_id);
  LawError repeal_law(std::string_view country_id, std::string_view law_id);
  /// Directed stance from one country toward another in [-1, 1].
  bool set_stance(std::string_view from_id, std::string_view toward_id,
                  double stance) noexcept;
  /// Unordered bilateral relation score in [-1, 1] (tests / load helpers).
  bool set_relation(std::string_view a_id, std::string_view b_id, double score) noexcept;
  /// Unordered mutual alliance flag (tests / load helpers).
  bool set_alliance(std::string_view a_id, std::string_view b_id, bool allied) noexcept;
  /// Send treasury aid from donor to recipient. Conserved in value (converted
  /// to the recipient's units); capped by donor treasury.
  /// Rejects self-aid and negative amounts. Improves bilateral relation when sent > 0.
  bool send_aid(std::string_view from_id, std::string_view to_id, double amount) noexcept;
  /// Directed sanctions: impose (`active=true`) or lift (`active=false`).
  /// Rejects self-sanction. Imposing ends any alliance between the pair.
  bool set_sanction(std::string_view from_id, std::string_view toward_id,
                    bool active) noexcept;
  /// Mutual war: declare (`at_war=true`) or make peace (`at_war=false`).
  /// Rejects self-war. Declaring sets relation <= hostile and ends any alliance.
  bool set_war(std::string_view a_id, std::string_view b_id, bool at_war) noexcept;

  [[nodiscard]] double relation_between(std::string_view a_id,
                                        std::string_view b_id) const noexcept;
  [[nodiscard]] double stance_toward(std::string_view from_id,
                                     std::string_view toward_id) const noexcept;
  [[nodiscard]] bool allied(std::string_view a_id, std::string_view b_id) const noexcept;
  [[nodiscard]] bool sanctioning(std::string_view from_id,
                                 std::string_view toward_id) const noexcept;
  [[nodiscard]] bool at_war(std::string_view a_id, std::string_view b_id) const noexcept;
  /// Whether the country is in any war.
  [[nodiscard]] bool at_war_with_anyone(std::string_view country_id) const noexcept;
  /// Unordered trade agreement flag. Turning one on fails while the pair
  /// cannot trade (war, sanctions either way, or a hostile relation).
  /// Declaring war or imposing sanctions ends it.
  bool set_trade_pact(std::string_view a_id, std::string_view b_id, bool active) noexcept;
  [[nodiscard]] bool trade_pact(std::string_view a_id, std::string_view b_id) const noexcept;
  /// True when the pair can trade at all (no war, no sanctions either way,
  /// relation above the hostile threshold).
  [[nodiscard]] bool can_trade(std::string_view a_id, std::string_view b_id) const noexcept;
  /// Sum of the country's owned, non-rebelling regional GDP.
  [[nodiscard]] double national_gdp(std::string_view country_id) const noexcept;
  /// Yearly treasury income one trade agreement pays `a_id`, in its own
  /// treasury units: k_pact_income_rate of the smaller partner's GDP,
  /// compared in US dollars when both have sourced GDP. Counted on top of its
  /// other agreements (k_pact_next_share), so it is what signing with `b_id`
  /// adds, or ending that agreement loses.
  [[nodiscard]] double trade_pact_yearly_income(std::string_view a_id,
                                                std::string_view b_id) const noexcept;
  /// US dollars per unit of the country's GDP and treasury
  /// (CountryState::usd_per_unit). 0 when it has none. Game GDP units differ
  /// between countries, so money that crosses a border goes through this rate.
  [[nodiscard]] double usd_per_gdp_unit(std::string_view country_id) const noexcept;
  /// `amount` of `from_id`'s treasury units in `to_id`'s units. Unchanged
  /// when either side has no dollar rate (placeholder worlds).
  [[nodiscard]] double convert_treasury(std::string_view from_id, std::string_view to_id,
                                        double amount) const noexcept;

  /// Flat unordered pair scores, index order i<j over country vector indices.
  [[nodiscard]] const std::vector<double>& relations() const noexcept { return relations_; }
  [[nodiscard]] std::vector<double>& relations() noexcept { return relations_; }
  /// Directed stances, index from * n + toward (diagonal unused).
  [[nodiscard]] const std::vector<double>& stances() const noexcept { return stances_; }
  [[nodiscard]] std::vector<double>& stances() noexcept { return stances_; }
  /// Unordered alliance flags, same pair index order as relations_.
  [[nodiscard]] const std::vector<char>& alliances() const noexcept { return alliances_; }
  [[nodiscard]] std::vector<char>& alliances() noexcept { return alliances_; }
  /// Directed sanctions, index from * n + toward (diagonal unused; 0/1).
  [[nodiscard]] const std::vector<char>& sanctions() const noexcept { return sanctions_; }
  [[nodiscard]] std::vector<char>& sanctions() noexcept { return sanctions_; }
  /// Unordered trade agreement flags, same pair index order as relations_.
  [[nodiscard]] const std::vector<char>& trade_pacts() const noexcept { return trade_pacts_; }
  /// Mutual war flags, same pair index order as relations_.
  [[nodiscard]] const std::vector<char>& wars() const noexcept { return wars_; }
  [[nodiscard]] std::vector<char>& wars() noexcept { return wars_; }

  /// Companies, engagements and resource sites (forces.hpp).
  /// Ratchet crossings, newest last (not saved; kept to k_milestone_keep).
  [[nodiscard]] const std::vector<MilestoneEvent>& milestones() const noexcept {
    return milestones_;
  }
  static constexpr std::size_t k_milestone_keep = 32;
  /// Elections, coups and crackdowns, newest last (not saved; politics.hpp).
  [[nodiscard]] const std::vector<PoliticsEvent>& politics_events() const noexcept {
    return politics_events_;
  }
  void push_politics_event(PoliticsEvent event);
  [[nodiscard]] const ForcesState& forces() const noexcept { return forces_; }
  [[nodiscard]] ForcesState& forces() noexcept { return forces_; }
  /// What AI countries have offered the player (offers.hpp).
  [[nodiscard]] const OffersState& offers() const noexcept { return offers_; }
  [[nodiscard]] OffersState& offers() noexcept { return offers_; }
  /// Contracts signed on the market (market.hpp).
  [[nodiscard]] const MarketState& market() const noexcept { return market_; }
  [[nodiscard]] MarketState& market() noexcept { return market_; }
  /// Spy networks and services (espionage.hpp).
  [[nodiscard]] const EspionageState& espionage() const noexcept { return espionage_; }
  [[nodiscard]] EspionageState& espionage() noexcept { return espionage_; }
  /// Nuclear arsenals, programs and warnings (nuclear.hpp).
  [[nodiscard]] const NuclearState& nuclear() const noexcept { return nuclear_; }
  [[nodiscard]] NuclearState& nuclear() noexcept { return nuclear_; }
  /// The UN Security Council and IMF loans (world_bodies.hpp).
  [[nodiscard]] const WorldBodiesState& bodies() const noexcept { return bodies_; }
  [[nodiscard]] WorldBodiesState& bodies() noexcept { return bodies_; }
  /// What the world holds against each country (reputation.hpp).
  [[nodiscard]] const ReputationState& reputation() const noexcept { return reputation_; }
  [[nodiscard]] ReputationState& reputation() noexcept { return reputation_; }

  void clear() noexcept {
    forces_.clear();
    offers_ = {};
    market_ = {};
    espionage_ = {};
    nuclear_ = {};
    bodies_ = {};
    reputation_ = {};
    countries_.clear();
    regions_.clear();
    relations_.clear();
    stances_.clear();
    alliances_.clear();
    sanctions_.clear();
    wars_.clear();
    trade_pacts_.clear();
    player_country_id_.clear();
  }

  void set_countries(std::vector<CountryState> countries) {
    countries_ = std::move(countries);
    rebuild_relations();
  }
  void set_regions(std::vector<RegionState> regions) { regions_ = std::move(regions); }

  /// Macro core: calibrate new countries, settle every k_settle_days (macro.hpp).
  void apply_macro_day() noexcept;
  /// Starts the budget memory of the player's country and drops any other.
  void keep_fiscal_memory() noexcept;
  void apply_economy_day() noexcept;
  void apply_stability_day() noexcept;
  void apply_unemployment_day() noexcept;
  void apply_education_day() noexcept;
  void apply_healthcare_day() noexcept;
  void apply_corruption_day() noexcept;
  void apply_approval_day() noexcept;
  void apply_inflation_day() noexcept;
  void apply_interest_rate_day() noexcept;
  void apply_crime_day() noexcept;
  void apply_gdp_day() noexcept;
  /// Effort pipelines and national stocks (docs/INERTIA_ARCHITECTURE.md 2.2,
  /// 2.3). Runs before apply_gdp_day so GDP sees the day's level change.
  void apply_inertia_day() noexcept;
  /// Seeds every country's inertia state for a new game (called by
  /// seed_starting_programs, after the sliders are set) or for a save from
  /// before it existed. Breakaway countries have none.
  void seed_inertia(const std::vector<data::StatRow>& rows);
  /// Laws in force (laws.hpp): cooldown and counters, capital regeneration,
  /// slider bands, approval, and the unrest of a recent change. Runs first in
  /// advance_day so the bands hold whatever set the sliders.
  void apply_laws_day() noexcept;
  /// Stage 5: trade volumes, real exchange rate, current account, reserves
  /// (external.hpp). Runs before inflation so import prices reach today's
  /// Phillips target.
  void apply_external_day() noexcept;
  /// Stage 6a: blocked trade partners, missing imported inputs, their
  /// propagation through domestic supply chains, and the supply factor on
  /// potential output (industry.hpp). Runs before the external day.
  void apply_industry_day() noexcept;
  void apply_rebellion_day() noexcept;
  void apply_population_day() noexcept;
  void apply_relations_day() noexcept;
  void apply_resources_day() noexcept;
  void apply_international_trade_day() noexcept;
  /// Output, use and sharing for worlds with and without seeded output, and
  /// private trade for seeded ones (goods.hpp).
  void apply_goods_output_day() noexcept;
  void apply_even_output_day() noexcept;
  void apply_private_trade_day() noexcept;
  /// Trade agreement income for both partners (called at the end of
  /// apply_international_trade_day, after its period reset).
  void apply_trade_pacts_day() noexcept;
  void apply_resource_gdp_penalties_day() noexcept;
  void advance_day(DeterministicRng& rng) noexcept;

  /// Once a month, every country except the player adjusts its tax rate and
  /// spending sliders. Reads that country's deficit (`budget_balance`), debt
  /// load, inflation, unemployment, approval, resource shortages, and recent
  /// growth. Personality only changes how hard each signal pulls. Each slider
  /// steps at most `k_ai_slider_step` toward a target near the default, so a
  /// lasting signal stops instead of walking to the cap. When a fiscal crisis
  /// and a social crisis are both present, the stronger one keeps full weight
  /// and the other is damped. Personality is `government_personality` of iso2,
  /// or of id when iso2 is empty, and is not saved.
  void apply_ai_governments() noexcept;

  /// AI governments enact and repeal laws by need and personality (laws.hpp,
  /// ai_law_to_enact). Run monthly from apply_ai_governments.
  void apply_ai_laws(const std::vector<std::vector<std::size_t>>& neighbours);
  /// Keeps one AI country from legislating on its own, so a scripted run
  /// (gsg_headless --proof) decides its laws. Its government also faces no
  /// elections or coups (politics.hpp), which would repeal scripted laws and
  /// change its personality mid-plan. Empty clears. Not saved.
  void set_scripted_laws(std::string_view country_id) { no_ai_laws_id_ = country_id; }
  [[nodiscard]] const std::string& scripted_laws_country() const noexcept { return no_ai_laws_id_; }

  /// P2f (assessment.hpp): every AI country reads its salient countries
  /// (neighbours, allies, the highest-gravity ten) and sets its stance toward
  /// each to the assessment's offset, zero inside the deadband. Run monthly
  /// at the end of apply_ai_governments. `neighbours` is land_neighbours().
  void apply_ai_assessment(const std::vector<std::vector<std::size_t>>& neighbours) noexcept;

  [[nodiscard]] friend bool operator==(const WorldState& a, const WorldState& b) noexcept {
    return a.countries_ == b.countries_ && a.regions_ == b.regions_ &&
           a.relations_ == b.relations_ && a.stances_ == b.stances_ &&
           a.alliances_ == b.alliances_ && a.sanctions_ == b.sanctions_ &&
           a.wars_ == b.wars_ && a.trade_pacts_ == b.trade_pacts_ &&
           a.player_country_id_ == b.player_country_id_ &&
           a.forces_ == b.forces_ && a.offers_ == b.offers_ &&
           a.market_ == b.market_ && a.espionage_ == b.espionage_ &&
           a.reputation_ == b.reputation_ && a.nuclear_ == b.nuclear_ && a.bodies_ == b.bodies_;
  }

private:
  void rebuild_relations() noexcept;
  void append_country_preserving_relations(CountryState country);
  void secede_region_at(std::size_t region_index);
  // Hands a seceding region to a breakaway founded the same day by the same
  // parent, moving its GDP share of treasury, debt and army like a secession.
  void join_breakaway_at(std::size_t region_index, const std::string& breakaway_id);
  [[nodiscard]] std::string make_breakaway_country_id(const RegionState& region) const;
  [[nodiscard]] std::string make_breakaway_iso2() const;
  [[nodiscard]] std::size_t find_country_index(std::string_view id) const noexcept;
  [[nodiscard]] static std::size_t pair_index(std::size_t i, std::size_t j,
                                             std::size_t n) noexcept;
  [[nodiscard]] bool goods_seeded() const noexcept;
  [[nodiscard]] bool trade_blocked_between(std::size_t a, std::size_t b) const noexcept;

  [[nodiscard]] bool at_war_at(std::size_t country_index) const noexcept;

  std::vector<CountryState> countries_;
  mutable CountryLookup lookup_;
  std::vector<RegionState> regions_;
  std::vector<double> relations_;
  std::vector<double> stances_;
  std::vector<char> alliances_; // 0/1; same pair order as relations_
  std::vector<char> sanctions_; // 0/1; from * n + toward
  std::vector<char> wars_;      // 0/1; same pair order as relations_
  std::vector<MilestoneEvent> milestones_;
  std::vector<PoliticsEvent> politics_events_;
  std::vector<char> trade_pacts_; // 0/1; same pair order as relations_
  /// Empty = no player country (default new game / older saves).
  std::string no_ai_laws_id_;
  std::string player_country_id_;
  ForcesState forces_;
  OffersState offers_;
  MarketState market_;
  EspionageState espionage_;
  NuclearState nuclear_;
  WorldBodiesState bodies_;
  ReputationState reputation_;
};

} // namespace gsg
