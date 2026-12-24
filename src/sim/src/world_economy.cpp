// The daily budget: revenue, spending, debt and the fiscal calibration.
#include "gsg/sim/world_state.hpp"
#include "world_state_detail.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg {
using namespace detail;

void WorldState::apply_economy_day() noexcept {
  const OwnedRegions owned_regions(countries_, regions_);
  for (auto& country : countries_) {
    country.period = {};
    double base = 0.0;
    double production = 0.0;
    double developed = 0.0;
    double national_gdp = 0.0;
    double unemployment_sum = 0.0;
    double population = 0.0;
    std::size_t owned = 0;
    for (const auto& region : owned_regions.of(country)) {
      ++owned;
      population += clamp_low_zero(region.population);
      // Rebelling regions contribute no GDP to the country that day.
      if (!region.rebelling) {
        national_gdp += clamp_low_zero(region.gdp);
      }
      const double infra = clamp01(region.infrastructure);
      const double research_mult =
          1.0 +
          EconomyParams::k_research_production_factor *
              clamp_low_zero(country.research_level);
      // Population is not applied here. GDP is the single size scale below.
      const double effective_production =
          region.production * (0.5 + infra) * research_mult;
      base += effective_production * (1.0 - clamp01(region.unrest));
      production += region.production;
      developed += effective_production;
      unemployment_sum += clamp01(region.unemployment);
    }

    advance_fiscal_memory(country);
    if (country.fiscal.active && country.macro.calibrated() && production > 0.0 &&
        developed > 0.0) {
      const double development = developed / production;
      if (country.fiscal.development <= 0.0) {
        country.fiscal.development = development;
      }
      base *= country.fiscal.development / development;
    }
    const double tax = clamp01(country.tax_rate);
    // income scales relative to default tax so T=0.5 preserves prior base income.
    double income = base * (effective_tax_rate(country) / EconomyParams::k_default_tax_rate);
    // GDP scale: national_gdp / (default_gdp * owned). Default gdp on every
    // owned region leaves income unchanged. No regions → leave income as-is.
    const double owned_d = static_cast<double>(owned);
    // One size scale, shared by income and costs. 1 at reference GDP.
    double budget_scale = 1.0;
    if (owned > 0) {
      budget_scale =
          national_gdp / (EconomyParams::k_default_region_gdp * owned_d);
      income *= budget_scale;
    }
    // Stage 3: fiscal accounts in GDP units. On the first calibrated economy
    // day, find the multipliers that make default-tax revenue equal the real
    // tax_revenue_share of yearly GDP (per day), and today's spending (at the
    // starting sliders) equal that revenue: a balanced primary budget is the
    // calibration assumption, since the roster has no spending data. Both
    // still move with GDP, unrest, sliders and the yields below afterwards.
    if (country.macro.calibrated() && owned > 0 && national_gdp > 0.0) {
      MacroState& m = country.macro;
      if (!m.fiscal_calibrated()) {
        const double target = clamp01(country.tax_revenue_share) * national_gdp /
                              MacroParams::k_days_per_year;
        const double raw_neutral_income = base * budget_scale;
        // Starting program spending (education, health, research, stability,
        // agriculture, energy, materials) is part of the balanced budget too,
        // so the calibrated scale holds it. D-017.
        // The player may move sliders before the first day, so the memory
        // holds the starting ones (D-073).
        const auto start = [&](Service s) {
          return country.fiscal.active ? country.fiscal.used_to[static_cast<std::size_t>(s)]
                                       : service_slider(country, s);
        };
        const double program_raw =
            (EconomyParams::k_placeholder_edu_invest_cost_per_region *
                 start(Service::Education) +
             EconomyParams::k_placeholder_health_invest_cost_per_region *
                 start(Service::Healthcare) +
             EconomyParams::k_placeholder_research_cost_per_region *
                 start(Service::Research) +
             EconomyParams::k_placeholder_stability_cost_per_region *
                 start(Service::Stability) +
             EconomyParams::k_placeholder_agriculture_cost_per_region *
                 start(Service::Agriculture) +
             EconomyParams::k_placeholder_energy_cost_per_region *
                 start(Service::Energy) +
             EconomyParams::k_placeholder_materials_cost_per_region *
                 start(Service::Materials)) *
            owned_d * budget_scale;
        const double raw_costs =
            (EconomyParams::k_placeholder_upkeep_per_region +
             EconomyParams::k_placeholder_public_spend_per_region *
                 start(Service::PublicSpending)) *
                owned_d * budget_scale +
            program_raw;
        // Military spending line; the supported army's upkeep equals it, so
        // the military total at that army is twice the line.
        const double raw_military = EconomyParams::k_placeholder_military_cost_per_region *
                                    clamp01(country.military_spending) * owned_d *
                                    budget_scale;
        // Real military share of GDP (the slider maps 2% of GDP to 0.25).
        const double military_share =
            clamp01(country.military_spending) *
            EconomyParams::k_military_gdp_share_at_default /
            EconomyParams::k_default_military_spending;
        const double military_target =
            military_share * national_gdp / MacroParams::k_days_per_year;
        // Spending is set so the starting debt ratio is stable without any
        // policy change: primary balance pb* = d0 · (r − π − g) per year, the
        // debt law in real terms (debt erodes with π; g is potential growth).
        const double d0 = debt_ratio_of(country.debt, national_gdp);
        const double stabilising =
            d0 * (clamp01(country.interest_rate) - clamp_inflation(country.inflation) -
                  m.potential_growth);
        double cost_target = target - stabilising * national_gdp / MacroParams::k_days_per_year -
                             military_target;
        if (cost_target < 0.25 * target) {
          cost_target = 0.25 * target;
        }
        if (target > 0.0 && raw_neutral_income > 0.0 && raw_costs > 0.0) {
          m.revenue_scale = target / raw_neutral_income;
          m.cost_scale = cost_target / raw_costs;
          if (country.fiscal.active) {
            country.fiscal.cost_base = m.cost_scale;
          }
          m.military_scale =
              raw_military > 0.0 ? military_target / (2.0 * raw_military) : m.cost_scale;
          country.treasury = MacroParams::k_starting_cash_share * national_gdp;
        }
      }
      if (m.fiscal_calibrated()) {
        income *= m.revenue_scale;
      }
    }
    // Low approval reduces tax income only (spending costs unchanged).
    const double approval = clamp01(country.approval);
    if (approval < EconomyParams::k_default_approval) {
      income -= income * EconomyParams::k_approval_low_income_penalty *
                (EconomyParams::k_default_approval - approval);
    }
    // Revenue split. Yield 1 at default unemployment and domestic prices <= 1,
    // so the collected total stays equal to statutory income.
    const double unemployment =
        owned > 0 ? unemployment_sum / owned_d : EconomyParams::k_default_unemployment;
    // Calibrated countries measure lost yield against their own natural rate.
    double unemployment_gap =
        unemployment - (country.macro.calibrated() ? country.macro.natural_unemployment
                                                   : EconomyParams::k_default_unemployment);
    if (unemployment_gap < 0.0) {
      unemployment_gap = 0.0;
    }
    double income_yield =
        1.0 - EconomyParams::k_revenue_unemployment_yield * unemployment_gap;
    if (income_yield < 0.0) {
      income_yield = 0.0;
    }
    const double price_index = (country.domestic_food_price + country.domestic_energy_price +
                                country.domestic_materials_price) /
                               3.0;
    double price_gap = price_index - 1.0;
    if (price_gap < 0.0) {
      price_gap = 0.0;
    }
    double consumption_yield = 1.0 - EconomyParams::k_revenue_price_yield * price_gap;
    if (consumption_yield < 0.0) {
      consumption_yield = 0.0;
    }
    const double income_gross = income * EconomyParams::k_revenue_income_share;
    const double consumption_gross = income * EconomyParams::k_revenue_consumption_share;
    const double production_gross = income - income_gross - consumption_gross;
    const double income_part = income_gross * income_yield;
    const double consumption_part = consumption_gross * consumption_yield;
    const double production_part = production_gross;
    const double tax_base_loss =
        (income_gross - income_part) + (consumption_gross - consumption_part);
    income = income_part + production_part + consumption_part;

    // Real receipts lose value to inflation the tax system did not expect
    // (collection lags). Calibrated countries compare with expected inflation.
    double inflation_reference = EconomyParams::k_default_inflation;
    if (country.macro.calibrated() &&
        country.macro.expected_inflation > inflation_reference) {
      inflation_reference = country.macro.expected_inflation;
    }
    const double inflation_gap = clamp_inflation(country.inflation) - inflation_reference;
    double purchasing_power_loss = 0.0;
    if (inflation_gap > 0.0 && income > 0.0) {
      purchasing_power_loss =
          income * EconomyParams::k_inflation_purchasing_power * inflation_gap;
      if (purchasing_power_loss > income) {
        purchasing_power_loss = income;
      }
      income -= purchasing_power_loss;
    }

    // Same collection steps as `income`, starting from default tax. At the
    // default tax rate this matches `income` bit for bit.
    double neutral_income = base;
    if (owned > 0) {
      neutral_income *= budget_scale;
    }
    if (country.macro.fiscal_calibrated()) {
      neutral_income *= country.macro.revenue_scale;
      // From here on budget_scale prices every cost line in GDP units.
      budget_scale *= country.macro.cost_scale;
    }
    if (approval < EconomyParams::k_default_approval) {
      neutral_income -= neutral_income * EconomyParams::k_approval_low_income_penalty *
                        (EconomyParams::k_default_approval - approval);
    }
    const double neutral_income_gross =
        neutral_income * EconomyParams::k_revenue_income_share;
    const double neutral_consumption_gross =
        neutral_income * EconomyParams::k_revenue_consumption_share;
    const double neutral_production_gross =
        neutral_income - neutral_income_gross - neutral_consumption_gross;
    neutral_income = neutral_income_gross * income_yield + neutral_production_gross +
                     neutral_consumption_gross * consumption_yield;
    if (inflation_gap > 0.0 && neutral_income > 0.0) {
      double neutral_loss =
          neutral_income * EconomyParams::k_inflation_purchasing_power * inflation_gap;
      if (neutral_loss > neutral_income) {
        neutral_loss = neutral_income;
      }
      neutral_income -= neutral_loss;
    }

    const double upkeep =
        EconomyParams::k_placeholder_upkeep_per_region * owned_d * budget_scale;
    const double spend_level = clamp01(country.spending_level);
    const double public_spend =
        EconomyParams::k_placeholder_public_spend_per_region * spend_level * owned_d *
        budget_scale;

    const double military = clamp01(country.military_spending);
    // Stage 3: military lines are priced with their own scale (see macro.hpp).
    double military_budget_scale = budget_scale;
    if (country.macro.fiscal_calibrated() && country.macro.cost_scale > 0.0) {
      military_budget_scale =
          budget_scale / country.macro.cost_scale * country.macro.military_scale;
    }
    const double military_cost =
        EconomyParams::k_placeholder_military_cost_per_region * military * owned_d *
        military_budget_scale;

    const double invest = clamp01(country.infrastructure_investment);
    const double invest_cost =
        EconomyParams::k_placeholder_infra_invest_cost_per_region * invest * owned_d *
        budget_scale;

    const double educate = clamp01(country.education_investment);
    const double educate_cost =
        EconomyParams::k_placeholder_edu_invest_cost_per_region * educate * owned_d *
        budget_scale;

    const double health_invest = clamp01(country.healthcare_investment);
    const double health_invest_cost =
        EconomyParams::k_placeholder_health_invest_cost_per_region * health_invest *
        owned_d * budget_scale;

    const double anti = clamp01(country.anti_corruption_spending);
    const double anti_cost =
        EconomyParams::k_placeholder_anti_corruption_cost_per_region * anti * owned_d *
        budget_scale;

    const double police = clamp01(country.policing_spending);
    const double police_cost =
        EconomyParams::k_placeholder_policing_cost_per_region * police * owned_d *
        budget_scale;

    const double welfare = clamp01(country.welfare_spending);
    const double welfare_cost =
        EconomyParams::k_placeholder_welfare_cost_per_region * welfare * owned_d *
        budget_scale;

    const double research = clamp01(country.research_spending);
    const double research_cost =
        EconomyParams::k_placeholder_research_cost_per_region * research * owned_d *
        budget_scale;
    country.research_level = clamp_low_zero(
        country.research_level +
        EconomyParams::k_research_level_gain * service_running(country, Service::Research) -
        EconomyParams::k_research_level_decay);

    const double stability_spend = clamp01(country.stability_spending);
    const double stability_cost =
        EconomyParams::k_placeholder_stability_cost_per_region * stability_spend *
        owned_d * budget_scale;

    const double agriculture = clamp01(country.agriculture_spending);
    const double agriculture_cost =
        EconomyParams::k_placeholder_agriculture_cost_per_region * agriculture *
        owned_d * budget_scale;

    const double energy_spend = clamp01(country.energy_spending);
    const double energy_cost =
        EconomyParams::k_placeholder_energy_cost_per_region * energy_spend * owned_d *
        budget_scale;

    const double materials_spend = clamp01(country.materials_spending);
    const double materials_cost =
        EconomyParams::k_placeholder_materials_cost_per_region * materials_spend *
        owned_d * budget_scale;

    const double other_costs = upkeep + public_spend + military_cost + invest_cost +
                               educate_cost + health_invest_cost + anti_cost + police_cost +
                               welfare_cost + research_cost + stability_cost +
                               agriculture_cost + energy_cost + materials_cost;
    const bool ai = !player_country_id_.empty() && country.id != player_country_id_;
    adjust_army(country, military, owned_d, population, income, other_costs,
                military_budget_scale, ai);
    country.readiness = move_toward(clamp01(country.readiness),
                                    readiness_target(military, country.research_level),
                                    EconomyParams::k_readiness_step);

    // Army upkeep scales with strength (paid with other costs; unpaid → debt).
    double army_upkeep =
        tuned_army(country, owned_d, population) *
        EconomyParams::k_army_upkeep_per_strength * military_budget_scale;
    if (is_adopted(country.government, "professional_army")) {
      army_upkeep *= LawParams::k_professional_upkeep;  // P2e
    }

    // Treasury never goes below 0; unpaid daily costs become debt.
    const double costs = other_costs + army_upkeep;
    country.period.tax_income = income + purchasing_power_loss + tax_base_loss;
    country.period.income_tax = income_part;
    country.period.production_tax = production_part;
    country.period.consumption_tax = consumption_part;
    country.period.tax_base_loss = tax_base_loss;
    country.period.purchasing_power = purchasing_power_loss;
    country.period.upkeep = upkeep;
    country.period.public_spending = public_spend;
    country.period.military_spending = military_cost;
    country.period.infrastructure = invest_cost;
    country.period.education = educate_cost;
    country.period.healthcare = health_invest_cost;
    country.period.anti_corruption = anti_cost;
    country.period.policing = police_cost;
    country.period.welfare = welfare_cost;
    country.period.research = research_cost;
    country.period.stability = stability_cost;
    country.period.agriculture = agriculture_cost;
    country.period.energy = energy_cost;
    country.period.materials = materials_cost;
    country.period.army_upkeep = army_upkeep;

    const double opening_cash = country.treasury;
    const double available = country.treasury + income;
    if (costs <= available) {
      country.treasury = available - costs;
    } else {
      country.period.borrowing = costs - available;
      country.debt = clamp_low_zero(country.debt + country.period.borrowing);
      country.treasury = 0.0;
    }

    // Single daily interest charge: debt * interest_rate / days_per_year.
    // Paid from treasury when possible; else unpaid interest is added to debt.
    // (apply_interest_rate_day only drifts the rate — it does not accrue again.)
    const double interest =
        country.debt * clamp01(country.interest_rate) /
        EconomyParams::k_interest_rate_days_per_year;
    country.last_debt_interest = interest;
    // Fiscal balance for this economy day. Financing (repayment, new borrowing)
    // is already in the cash lines and is not added again here.
    country.period.budget_balance = income - costs - interest;
    // Default-slider costs: public spending and military at their defaults,
    // program sliders at 0. Upkeep and army upkeep are not sliders.
    const double neutral_public =
        EconomyParams::k_placeholder_public_spend_per_region *
        EconomyParams::k_default_spending_level * owned_d * budget_scale;
    const double neutral_military =
        EconomyParams::k_placeholder_military_cost_per_region *
        EconomyParams::k_default_military_spending * owned_d * military_budget_scale;
    const double neutral_costs =
        upkeep + neutral_public + neutral_military + army_upkeep;
    // Interest sits in the cash balance only. Debt load is a separate trend term.
    country.period.fiscal_gap = (income - neutral_income) - (costs - neutral_costs);
    if (interest > 0.0) {
      if (country.treasury >= interest) {
        country.period.interest_paid = interest;
        country.treasury -= interest;
      } else {
        country.period.interest_paid = country.treasury;
        country.period.interest_unpaid = interest - country.treasury;
        country.debt = clamp_low_zero(country.debt + country.period.interest_unpaid);
        country.treasury = 0.0;
      }
    }

    // Calibrated countries hold a cash reserve (D-063): while cash is below it,
    // the day's deficit is borrowed instead of taken from cash, and a surplus
    // stays in cash. Only the budget is refinanced, so money the player spends
    // on orders or aid stays spent until a surplus earns it back.
    double kept_surplus = 0.0;
    if (country.macro.fiscal_calibrated()) {
      // The reserve shrinks as debt climbs over its start, so a country whose
      // debt runs away spends its cash instead of paying interest to hold it.
      const double national = national_gdp_of(owned_regions.of(country), country.id);
      const double start_ratio = country.macro.start_debt_ratio;
      double reserve = MacroParams::k_starting_cash_share * national;
      if (start_ratio > 0.0 && national > 0.0) {
        const double drift = country.debt / national / start_ratio - 1.0;
        reserve *= 1.0 - clamp01(drift / MacroParams::k_reserve_debt_drift);
      }
      const double room = clamp_low_zero(reserve - country.treasury);
      const double cash_used = clamp_low_zero(opening_cash - country.treasury);
      const double refinanced = std::min(cash_used, room);
      country.period.borrowing += refinanced;
      country.debt = clamp_low_zero(country.debt + refinanced);
      country.treasury += refinanced;
      kept_surplus = clamp_low_zero(reserve - opening_cash);
    }

    // The rest of a surplus pays debt before the player slider spends the cash
    // buffer.
    const double operating =
        income - costs - country.period.interest_paid - kept_surplus;
    if (operating > 0.0 && country.debt > 0.0 && country.treasury > 0.0) {
      double surplus_pay = operating;
      if (surplus_pay > country.debt) {
        surplus_pay = country.debt;
      }
      if (surplus_pay > country.treasury) {
        surplus_pay = country.treasury;
      }
      country.period.debt_repayment += surplus_pay;
      country.treasury = clamp_low_zero(country.treasury - surplus_pay);
      country.debt = clamp_low_zero(country.debt - surplus_pay);
    }

    // Stage 2: GDP and every budget flow here are real (index) units, while
    // debt is nominal. Inflation therefore erodes its real value each day:
    // the (1+g) of the debt law with g nominal. Only once calibrated, so
    // the placeholder interest tests keep their exact figures.
    if (country.macro.calibrated() && country.debt > 0.0) {
      const double inflation_now = clamp_inflation(country.inflation);
      if (inflation_now > 0.0) {
        const double erosion =
            country.debt * inflation_now / EconomyParams::k_interest_rate_days_per_year;
        country.period.debt_inflation_erosion = erosion;
        country.debt = clamp_low_zero(country.debt - erosion);
      }
    }

    // Optional extra repayment: min(debt, treasury, 10 * R).
    const double repay_level = clamp01(country.debt_repayment);
    const double repay_cap =
        EconomyParams::k_debt_repayment_scale * repay_level * budget_scale;
    double payment = country.debt;
    if (country.treasury < payment) {
      payment = country.treasury;
    }
    if (repay_cap < payment) {
      payment = repay_cap;
    }

    if (payment > 0.0) {
      country.period.debt_repayment += payment;
      country.treasury = clamp_low_zero(country.treasury - payment);
      country.debt = clamp_low_zero(country.debt - payment);
    }

    // Tax pressure: above default raises unrest; below default lowers it.
    // Past the harsh limit each extra point bites harder (D-018).
    const double harsh_tax = tax - EconomyParams::k_harsh_tax_rate;
    const double tax_pressure =
        EconomyParams::k_placeholder_tax_unrest_pressure * (tax - EconomyParams::k_default_tax_rate) +
        (harsh_tax > 0.0 ? EconomyParams::k_harsh_policy_unrest * harsh_tax : 0.0) +
        FiscalParams::k_unrest_tax_rise * tax_shock(country);

    // Public spending: above default calms people, below default unsettles
    // them at the same rate, and cuts past the harsh limit bite harder
    // (D-018). Positive spend_relief lowers unrest.
    // What people get is what runs, not what the slider asks for (D-073).
    const double services = service_running(country, Service::PublicSpending);
    const double above_spend = services - EconomyParams::k_default_spending_level;
    const double harsh_cut = EconomyParams::k_harsh_spending_level - services;
    const double spend_relief =
        EconomyParams::k_placeholder_spend_unrest_relief * above_spend -
        (harsh_cut > 0.0 ? EconomyParams::k_harsh_policy_unrest * harsh_cut : 0.0) -
        FiscalParams::k_unrest_service_cut * service_cut(country);

    const double infra_gain = EconomyParams::k_placeholder_infra_invest_gain *
                              service_running(country, Service::Infrastructure);
    const double edu_gain = EconomyParams::k_placeholder_edu_invest_gain *
                            service_running(country, Service::Education);
    const double research_gain =
        EconomyParams::k_placeholder_research_education_gain *
        service_running(country, Service::Research);
    const double health_gain =
        EconomyParams::k_placeholder_health_invest_gain *
        service_running(country, Service::Healthcare);
    const double anti_reduction =
        EconomyParams::k_placeholder_anti_corruption_reduction *
        service_running(country, Service::AntiCorruption);
    country.corruption = clamp01(country.corruption - anti_reduction);
    const double police_reduction =
        EconomyParams::k_placeholder_policing_crime_reduction *
        service_running(country, Service::Policing);
    const double police_unrest_reduction =
        EconomyParams::k_placeholder_policing_unrest_reduction *
        service_running(country, Service::Policing);
    const double welfare_reduction =
        EconomyParams::k_placeholder_welfare_unemployment_reduction *
        service_running(country, Service::Welfare);
    const double stability_reduction =
        EconomyParams::k_placeholder_stability_unrest_reduction *
        service_running(country, Service::Stability);
    const double research_for_output = clamp_low_zero(country.research_level);
    const double deterrence = military_deterrence(country);
    const double projection = military_power_projection(country);
    const double base_deterrence = EconomyParams::k_placeholder_initial_army_strength *
                                   EconomyParams::k_default_readiness;
    const double base_projection =
        base_deterrence *
        (EconomyParams::k_projection_research_base + research_for_output);
    double military_relief = 0.0;
    if (deterrence > base_deterrence) {
      military_relief +=
          EconomyParams::k_deterrence_unrest * (deterrence - base_deterrence);
    }
    if (projection > base_projection) {
      military_relief +=
          EconomyParams::k_projection_unrest * (projection - base_projection);
    }
    if (military_relief > EconomyParams::k_military_unrest_cap) {
      military_relief = EconomyParams::k_military_unrest_cap;
    }
    for (auto& region : owned_regions.of(country)) {
      const double policy_before = region.unrest;
      region.unrest = clamp01(region.unrest + tax_pressure - spend_relief -
                              stability_reduction - police_unrest_reduction -
                              military_relief);
      {
        // One clamped step for five levers: split the real change in
        // proportion to each lever's nominal push (exact when not clamped).
        const double parts[] = {tax_pressure, -spend_relief, -stability_reduction,
                                -police_unrest_reduction, -military_relief};
        const UnrestCause causes[] = {UnrestCause::Tax, UnrestCause::PublicSpending,
                                      UnrestCause::StabilitySpending,
                                      UnrestCause::Policing, UnrestCause::Military};
        double nominal = 0.0;
        for (const double part : parts) {
          nominal += part;
        }
        const double actual = region.unrest - policy_before;
        if (nominal != 0.0 && actual != 0.0) {
          for (std::size_t k = 0; k < 5; ++k) {
            region.unrest_causes[static_cast<std::size_t>(causes[k])] +=
                actual * (parts[k] / nominal);
          }
        }
      }
      // Stock bonus uses infrastructure before today's wear so reference
      // infrastructure 0.5 still yields the old unit gain exactly.
      const double infra_for_output = region.infrastructure;
      region.infrastructure = clamp01(region.infrastructure -
                                      EconomyParams::k_placeholder_infra_decay +
                                      infra_gain);
      region.education = clamp01(region.education + edu_gain + research_gain);
      region.healthcare = clamp01(region.healthcare + health_gain);
      region.crime = clamp01(region.crime - police_reduction);
      region.unemployment = clamp01(region.unemployment - welfare_reduction);
      // Seeded output counts the programs itself (goods.hpp).
      if (region.goods_yield_set) {
        continue;
      }
      const double food_gain = resource_spend_gain(
          region.population, region.production, infra_for_output, research_for_output,
          service_running(country, Service::Agriculture), EconomyParams::k_food_consumption_per_population,
          EconomyParams::k_placeholder_agriculture_food_gain);
      const double energy_gain = resource_spend_gain(
          region.population, region.production, infra_for_output, research_for_output,
          service_running(country, Service::Energy), EconomyParams::k_energy_consumption_per_population,
          EconomyParams::k_placeholder_energy_stock_gain);
      const double materials_gain = resource_spend_gain(
          region.population, region.production, infra_for_output, research_for_output,
          service_running(country, Service::Materials), EconomyParams::k_materials_consumption_per_population,
          EconomyParams::k_placeholder_materials_stock_gain);
      region.food = clamp_low_zero(region.food + food_gain);
      region.energy = clamp_low_zero(region.energy + energy_gain);
      region.materials = clamp_low_zero(region.materials + materials_gain);
    }
  }
}

} // namespace gsg
