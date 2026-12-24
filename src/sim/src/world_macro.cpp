// National macro day: output gap, policy rate, potential growth.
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

double macro_policy_rate(const CountryState& country) noexcept {
  const double gap = country.macro.calibrated() ? country.macro.output_gap : 0.0;
  // A country with chronic high inflation disinflates gradually: its central
  // bank leans against inflation above the expected path, while anchoring
  // pulls expectations toward π* (stage 3). Otherwise a 30% inflation would
  // demand a 16% real rate and crash output.
  double target = MacroParams::k_inflation_target;
  if (country.macro.calibrated() && country.macro.expected_inflation > target) {
    target = country.macro.expected_inflation;
  }
  return taylor_rate(MacroParams::k_neutral_real_rate, clamp_inflation(country.inflation),
                     target, gap, MacroParams::k_taylor_inflation, MacroParams::k_taylor_gap);
}

void WorldState::apply_macro_day() noexcept {
  const OwnedRegions owned_regions(countries_, regions_);
  for (auto& country : countries_) {
    MacroState& m = country.macro;
    const MacroTotals totals = macro_totals(owned_regions.of(country), country.id);
    if (!m.calibrated()) {
      // Calibrate from today's real figures: u* is today's unemployment,
      // K is k_capital_output_ratio years of output, and A is whatever makes
      // potential equal today's output. The starting gap is therefore 0.
      if (totals.output <= 0.0 || totals.population <= 0.0) {
        continue;
      }
      m.natural_unemployment = totals.unemployed / totals.population;
      m.capital = MacroParams::k_capital_output_ratio * totals.output;
      m.start_output_per_person = totals.output / totals.population;
      m.start_debt_ratio =
          debt_ratio_of(country.debt, national_gdp_of(owned_regions.of(country), country.id));
      const double labor = totals.population * (1.0 - m.natural_unemployment);
      m.tfp = calibrate_tfp(totals.output, m.capital, labor, MacroParams::k_capital_share);
      if (m.tfp <= 0.0) {
        m.capital = 0.0;
        continue;
      }
      m.expected_inflation = clamp_inflation(country.inflation);
      m.output_gap = 0.0;
      // Starting potential growth per person from capital deepening:
      // α · (s·Y − δK) / K at K = k_capital_output_ratio · Y.
      m.potential_growth =
          MacroParams::k_capital_share *
          (MacroParams::k_private_investment_share / MacroParams::k_capital_output_ratio -
           MacroParams::k_depreciation);
      m.days_since_settle = 0;
      m.policy_rate = macro_policy_rate(country);
      // The roster has no interest rates, so the starting rate is the rule's
      // own rate (Taylor + risk premium). Otherwise a 4% placeholder would
      // meet real inflation and give a large negative real rate for years.
      {
        const double ratio =
            debt_ratio_of(country.debt, national_gdp_of(owned_regions.of(country), country.id));
        country.interest_rate = clamp01(
            m.policy_rate + country_premium(country, ratio));
      }
      for (auto& region : owned_regions.of(country)) {
        region.chronic_unrest = chronic_pressure(region, country);
      }
      country.macro_explain = MacroExplain{};
      country.macro_explain.output = totals.output;
      country.macro_explain.potential = totals.output;
      country.macro_explain.labor_natural = labor;
      continue;
    }

    ++m.days_since_settle;
    if (m.days_since_settle < MacroParams::k_settle_days) {
      continue;
    }
    const double dt = static_cast<double>(m.days_since_settle) / MacroParams::k_days_per_year;
    m.days_since_settle = 0;
    MacroExplain e;
    const double potential_before =
        potential_of(m, totals.population,
                     country.industry.supply_factor * inertia_level_factor(country.inertia) *
                         (1.0 - ForcesParams::k_war_damage_output *
                                    war_damage_index(owned_regions.of(country), country.id)));

    // Capital: K' = K + (I − δK)·dt with I = (s + public share · infra slider)·Y.
    const double invest_share =
        MacroParams::k_private_investment_share *
            (1.0 - FiscalParams::k_tax_flight * tax_burden(country)) +
        MacroParams::k_public_investment_share *
            service_running(country, Service::Infrastructure);
    e.investment = invest_share * totals.output;
    e.depreciation = MacroParams::k_depreciation * m.capital;
    m.capital = accumulate_capital(m.capital, e.investment, MacroParams::k_depreciation, dt);
    // Technology: research raises A.
    e.tfp_growth = MacroParams::k_tfp_research_growth * clamp_low_zero(country.research_level);
    m.tfp *= 1.0 + e.tfp_growth * dt;

    e.output = totals.output;
    e.labor_natural = totals.population * (1.0 - clamp01(m.natural_unemployment));
    e.potential = potential_of(m, totals.population,
                     country.industry.supply_factor * inertia_level_factor(country.inertia) *
                         (1.0 - ForcesParams::k_war_damage_output *
                                    war_damage_index(owned_regions.of(country), country.id)));
    e.potential_growth =
        potential_before > 0.0 ? (e.potential / potential_before - 1.0) / dt : 0.0;
    m.output_gap = std::clamp(output_gap(e.output, e.potential), -0.5, 0.5);
    m.potential_growth = e.potential_growth;

    const double inflation = clamp_inflation(country.inflation);
    m.expected_inflation =
        update_expectations(m.expected_inflation, inflation, MacroParams::k_inflation_target,
                            MacroParams::k_expectation_adaptive,
                            MacroParams::k_expectation_anchor, dt);
    m.policy_rate = macro_policy_rate(country);

    e.unemployment_target =
        okun_unemployment(m.natural_unemployment, m.output_gap, MacroParams::k_okun);
    e.phillips_expected = m.expected_inflation;
    e.phillips_gap = MacroParams::k_phillips_slope * m.output_gap;
    e.taylor_neutral = MacroParams::k_neutral_real_rate + inflation;
    e.taylor_inflation =
        MacroParams::k_taylor_inflation * (inflation - MacroParams::k_inflation_target);
    e.taylor_gap = MacroParams::k_taylor_gap * m.output_gap;
    const double national = national_gdp_of(owned_regions.of(country), country.id);
    e.debt_ratio = debt_ratio_of(country.debt, national);
    // Stage 3.2: a debt brake. Debt above its starting ratio cuts spending;
    // debt below it changes nothing, because the player's sliders are the only
    // way spending goes up. Raising spending when debt was falling pushed
    // deficits into borrowing in a feedback loop (see docs/ECONOMY_PLAN.md).
    // P2e: a Fiscal Rule law is a commitment of its own; its holder skips the
    // automatic brake (D-014 reopened).
    // D-073: the player's lenders wait longer, but their cuts are real ones.
    // The services shrink with the budget, down to a floor, and come back
    // once debt is under the limit. In a war they hold off: lost land shrinks
    // GDP under the same debt, and cutting then would finish the country.
    if (country.fiscal.active) {
      const double base = country.fiscal.cost_base;
      if (base > 0.0 && national > 0.0) {
        const double limit = lender_limit(country);
        const double share = lender_share(country);
        const double cut =
            std::clamp(FiscalParams::k_lender_response * (e.debt_ratio - limit) / limit, 0.0,
                       FiscalParams::k_lender_step);
        const bool war = at_war_at(static_cast<std::size_t>(&country - countries_.data()));
        m.cost_scale = base * (cut > 0.0 && war ? share
                               : cut > 0.0 ? std::max(std::min(share, FiscalParams::k_lender_floor),
                                                   share * (1.0 - cut))
                                         : std::min(1.0, share + FiscalParams::k_lender_recover));
      }
    } else if (m.fiscal_calibrated() && m.start_debt_ratio > 0.0 && national > 0.0 &&
        !is_adopted(country.government, "fiscal_rule")) {
      const double drift = (e.debt_ratio - m.start_debt_ratio) / m.start_debt_ratio;
      const double cut = std::clamp(MacroParams::k_fiscal_response * drift, 0.0,
                                    MacroParams::k_fiscal_step);
      m.cost_scale *= 1.0 - cut;
    }
    e.risk_premium = country_premium(country, e.debt_ratio);
    const double primary_ratio =
        national > 0.0 ? (country.period.budget_balance + country.last_debt_interest) *
                             MacroParams::k_days_per_year / national
                       : 0.0;
    const DebtDynamics dd =
        debt_dynamics(e.debt_ratio, clamp01(country.interest_rate),
                      e.potential_growth + inflation, primary_ratio);
    e.debt_interest_growth = dd.interest_growth;
    e.debt_primary = dd.primary;
    e.real_rate_gap = clamp01(country.interest_rate) - m.expected_inflation -
                      MacroParams::k_neutral_real_rate;
    e.demand_growth_effect = -MacroParams::k_rate_demand_effect * e.real_rate_gap;
    country.macro_explain = e;
  }
}

} // namespace gsg
