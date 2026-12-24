// Regional GDP, the external sector and industry.
#include "gsg/sim/sea.hpp"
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

void WorldState::apply_gdp_day() noexcept {
  for (auto& country : countries_) {
    country.period.gdp_infrastructure = 0.0;
    country.period.gdp_education = 0.0;
    country.period.gdp_unemployment = 0.0;
    country.period.gdp_unrest = 0.0;
    country.period.gdp_inflation = 0.0;
    country.period.gdp_corruption = 0.0;
    country.period.gdp_healthcare = 0.0;
    country.period.gdp_crime = 0.0;
    country.period.gdp_tax = 0.0;
    country.period.gdp_public_spending = 0.0;
    country.period.gdp_debt = 0.0;
    country.period.gdp_programs = 0.0;
    country.period.gdp_sectors = 0.0;
    country.period.gdp_trend = 0.0;
    country.period.gdp_floor = 0.0;
    country.period.gdp_potential = 0.0;
    country.period.gdp_gap_closing = 0.0;
    country.period.gdp_employment = 0.0;
    country.period.gdp_external = 0.0;
    country.period.gdp_supply_chain = 0.0;
    country.period.gdp_inertia = 0.0;
  }

  const OwnedRegions owned_regions(countries_, regions_);
  std::vector<double> national_gdp(countries_.size(), 0.0);
  for (std::size_t i = 0; i < countries_.size(); ++i) {
    national_gdp[i] = national_gdp_of(owned_regions.of(countries_[i]), countries_[i].id);
  }

  for (auto& region : regions_) {
    region.gdp_at_day_start = region.gdp;
    const double base = region.gdp;
    const double infra = clamp01(region.infrastructure);
    const double education = clamp01(region.education);
    const double unemployment = clamp01(region.unemployment);
    const double unrest = clamp01(region.unrest);
    double d_infra = base * EconomyParams::k_gdp_infra_rate * infra;
    double d_edu = base * EconomyParams::k_gdp_education_rate * education;
    double d_unemp = -base * EconomyParams::k_gdp_unemployment_rate * unemployment;
    double d_unrest = -base * EconomyParams::k_gdp_unrest_rate * unrest;

    double inflation = EconomyParams::k_default_inflation;
    double corruption = EconomyParams::k_default_corruption;
    double tax = EconomyParams::k_default_tax_rate;
    double spend = EconomyParams::k_default_spending_level;
    double debt = 0.0;
    double program = 0.0;
    CountryState* owner = find_country(region.country);
    if (owner != nullptr) {
      inflation = owner->inflation;
      corruption = owner->corruption;
      tax = clamp01(owner->tax_rate);
      spend = service_running(*owner, Service::PublicSpending);
      debt = clamp_low_zero(owner->debt);
      program = (service_running(*owner, Service::Infrastructure) +
                 service_running(*owner, Service::Education) +
                 service_running(*owner, Service::Healthcare) +
                 service_running(*owner, Service::Research) +
                 service_running(*owner, Service::Agriculture)) /
                5.0;
    }
    double d_infl = 0.0;
    if (inflation > EconomyParams::k_default_inflation) {
      d_infl = -base * EconomyParams::k_gdp_inflation_penalty_rate *
               (inflation - EconomyParams::k_default_inflation);
    }
    double d_corrupt = 0.0;
    if (corruption > EconomyParams::k_default_corruption) {
      d_corrupt = -base * EconomyParams::k_gdp_corruption_penalty_rate *
                  (corruption - EconomyParams::k_default_corruption);
    }
    const double healthcare = clamp01(region.healthcare);
    double d_health = 0.0;
    if (healthcare < EconomyParams::k_gdp_healthcare_threshold) {
      d_health = -base * EconomyParams::k_gdp_healthcare_penalty_rate *
                 (EconomyParams::k_gdp_healthcare_threshold - healthcare);
    }
    double d_edu_gap = 0.0;
    if (education < EconomyParams::k_gdp_education_threshold) {
      d_edu_gap = -base * EconomyParams::k_gdp_education_penalty_rate *
                  (EconomyParams::k_gdp_education_threshold - education);
    }
    const double crime = clamp01(region.crime);
    double d_crime = 0.0;
    if (crime > EconomyParams::k_default_crime) {
      d_crime = -base * EconomyParams::k_gdp_crime_penalty_rate *
                (crime - EconomyParams::k_default_crime);
    }
    double d_unrest_gap = 0.0;
    if (unrest > EconomyParams::k_gdp_unrest_threshold) {
      d_unrest_gap = -base * EconomyParams::k_gdp_unrest_penalty_rate *
                     (unrest - EconomyParams::k_gdp_unrest_threshold);
    }
    const double tax_gap = tax - EconomyParams::k_default_tax_rate;
    double d_tax =
        tax_gap > 0.0 ? -base * EconomyParams::k_gdp_tax_burden_rate * tax_gap : 0.0;
    const double d_spend =
        base * EconomyParams::k_gdp_budget_spend_rate *
        (spend - EconomyParams::k_default_spending_level);
    double national = 0.0;
    if (owner != nullptr) {
      for (std::size_t i = 0; i < countries_.size(); ++i) {
        if (&countries_[i] == owner) {
          national = national_gdp[i];
          break;
        }
      }
    }
    // Debt slows growth through borrowing costs, not by its size alone:
    // the real interest rate above neutral (which includes the risk premium
    // on high debt) cuts demand growth (macro.hpp, k_rate_demand_effect).
    (void)debt;
    double d_debt = 0.0;
    if (owner != nullptr) {
      // Ex-ante real rate: the rate minus the inflation people expect.
      const double expected = owner->macro.calibrated() ? owner->macro.expected_inflation
                                                        : EconomyParams::k_default_inflation;
      const double real_gap =
          clamp01(owner->interest_rate) - expected - MacroParams::k_neutral_real_rate;
      d_debt = -base * MacroParams::k_rate_demand_effect * real_gap /
               MacroParams::k_days_per_year;
    }
    // P2e: the program flows keep their value at the calibrated sliders and a
    // share of any change from there (InertiaParams::k_flow_deviation, times
    // the bandwidth efficiency): lasting output comes from the stocks.
    const bool damped = owner != nullptr && owner->inertia.seeded;
    double flow_share = 1.0;
    std::array<double, 7> start{};
    if (damped) {
      start = owner->inertia.start_sliders;
      flow_share = InertiaParams::k_flow_deviation * owner->inertia_explain.efficiency;
      const double program_start =
          (start[0] + start[1] + start[2] + start[3] + start[4]) / 5.0;
      program = program_start + flow_share * (program - program_start);
    }
    const double d_program = base * EconomyParams::k_gdp_program_rate * program;
    const SectorMix mix = sector_mix(region, owner);
    double spend_index = mix.spend_index;
    if (damped) {
      const double start_index = sector_spend_index(owner, start[4], start[5], start[6], start[1],
                                                    start[2], start[3]);
      spend_index = start_index + flow_share * (spend_index - start_index);
    }
    const double d_sector =
        base * EconomyParams::k_gdp_sector_rate * (spend_index - 1.0);

    double d_trend = 0.0;
    if (owner != nullptr) {
      double investment = (service_running(*owner, Service::Research) +
                           service_running(*owner, Service::Education) +
                           service_running(*owner, Service::Infrastructure)) /
                          3.0;
      if (damped) {
        const double investment_start = (start[3] + start[1] + start[0]) / 3.0;
        investment = investment_start + flow_share * (investment - investment_start);
      }
      double fiscal = 0.0;
      if (national > 0.0) {
        fiscal = owner->period.fiscal_gap / national;
      }
      // Debt load left the trend: it now acts through the interest rate.
      double trend = EconomyParams::k_gdp_trend_investment * investment +
                     EconomyParams::k_gdp_trend_fiscal * fiscal;
      if (trend > EconomyParams::k_gdp_trend_cap) {
        trend = EconomyParams::k_gdp_trend_cap;
      } else if (trend < -EconomyParams::k_gdp_trend_cap) {
        trend = -EconomyParams::k_gdp_trend_cap;
      }
      d_trend = base * trend;
    }

    // Stage 2 (macro.hpp): once the owner is calibrated, regional GDP follows
    // potential. Structural conditions set the output LEVEL, so only their
    // change since yesterday moves GDP (the calibrated start is an
    // equilibrium). Potential per person grows with capital and technology,
    // and the national output gap closes at k_gap_closing a year. Demand
    // terms (spending, programs, sectors, trend, real rate) stay as flows;
    // they open a gap that the closing term and the Taylor rule pull back.
    double d_potential = 0.0;
    double d_close = 0.0;
    double d_employ = 0.0;
    if (owner != nullptr && owner->macro.calibrated()) {
      const StructureTerms now = structure_terms(
          infra, education, healthcare, clamp01(corruption), crime, unrest,
          clamp_inflation(inflation), tax, EconomyParams::k_default_tax_rate, unemployment);
      if (!region.structure_set) {
        region.structure = now;
        region.structure_set = true;
      }
      const StructureTerms& was = region.structure;
      d_infra = base * (now.infrastructure - was.infrastructure);
      // Education, healthcare and crime still drift toward placeholder
      // targets in their own systems, not toward the calibrated start, so
      // they would move output for no real reason. They join the level
      // channel once those systems get calibrated dynamics (human capital,
      // ECONOMY_PLAN stage 7). Until then they do not move GDP here.
      d_edu = 0.0;
      d_edu_gap = 0.0;
      d_health = 0.0;
      d_corrupt = base * (now.corruption - was.corruption);
      d_crime = 0.0;
      d_unrest = base * (now.unrest - was.unrest);
      d_unrest_gap = 0.0;
      d_infl = base * (now.inflation - was.inflation);
      d_tax = base * (now.tax - was.tax);
      // Unemployment is the Okun image of the gap, not a separate cause of
      // output: feeding it back would double count. Kept for reporting.
      d_employ = 0.0;
      d_unemp = 0.0;
      region.structure = now;
      d_potential =
          base * owner->macro.potential_growth / MacroParams::k_days_per_year;
      d_close = -base * MacroParams::k_gap_closing * owner->macro.output_gap /
                MacroParams::k_days_per_year;
    }

    // Stage 5: net exports are a demand line. Their change since yesterday
    // (as a share of potential) moves output; the gap-closing term above
    // brings it back to potential over time (external.hpp).
    double d_external = 0.0;
    if (owner != nullptr && owner->macro.calibrated() && owner->external.active()) {
      d_external = base * owner->external_explain.net_exports_change;
    }

    // Stage 6a: missing inputs scale output with potential (a level line),
    // so the gap does not read a supply loss as weak demand (industry.hpp).
    double d_supply = 0.0;
    if (owner != nullptr && owner->macro.calibrated() && owner->industry.active()) {
      d_supply = base * owner->industry_explain.supply_change;
    }

    // Inertia stocks scale potential (a level line, like the supply factor),
    // so a built stock holds output instead of being closed as a demand gap.
    double d_inertia = 0.0;
    if (owner != nullptr && owner->macro.calibrated() && owner->inertia.seeded) {
      d_inertia = base * owner->inertia_explain.level_change;
    }

    double next = base + d_infra + d_edu + d_edu_gap + d_unemp + d_unrest + d_unrest_gap +
                  d_infl + d_corrupt + d_health + d_crime + d_tax + d_spend + d_debt +
                  d_program + d_sector + d_trend + d_potential + d_close + d_employ +
                  d_external + d_supply + d_inertia;
    double floor = 0.0;
    if (next < 0.0) {
      floor = -next;
      next = 0.0;
    }
    // Energy/materials empty+shortage GDP penalties run after produce/consume/
    // share/trade so they use same-day stocks (apply_resource_gdp_penalties_day).
    region.gdp = next;
    write_sector_output(region, owner);
    note_gdp_drop(region);
    if (owner != nullptr) {
      owner->period.gdp_infrastructure += d_infra;
      owner->period.gdp_education += d_edu + d_edu_gap;
      owner->period.gdp_unemployment += d_unemp;
      owner->period.gdp_unrest += d_unrest + d_unrest_gap;
      owner->period.gdp_inflation += d_infl;
      owner->period.gdp_corruption += d_corrupt;
      owner->period.gdp_healthcare += d_health;
      owner->period.gdp_crime += d_crime;
      owner->period.gdp_tax += d_tax;
      owner->period.gdp_public_spending += d_spend;
      owner->period.gdp_debt += d_debt;
      owner->period.gdp_programs += d_program;
      owner->period.gdp_sectors += d_sector;
      owner->period.gdp_trend += d_trend;
      owner->period.gdp_floor += floor;
      owner->period.gdp_potential += d_potential;
      owner->period.gdp_gap_closing += d_close;
      owner->period.gdp_employment += d_employ;
      owner->period.gdp_external += d_external;
      owner->period.gdp_supply_chain += d_supply;
      owner->period.gdp_inertia += d_inertia;
    }
  }
}

std::size_t WorldState::seed_external_sector(const std::vector<data::StatRow>& rows) {
  const OwnedRegions owned_regions(countries_, regions_);
  // (iso3, indicator) -> value, only for rows that carry a number.
  std::unordered_map<std::string, double> values;
  values.reserve(rows.size());
  for (const auto& row : rows) {
    if (!row.value.has_value() || row.status == data::StatStatus::Missing ||
        row.status == data::StatStatus::Unknown || !std::isfinite(*row.value)) {
      continue;
    }
    values[row.iso3 + '|' + row.indicator] = *row.value;
  }
  const auto find = [&](const std::string& iso, std::string_view indicator) -> const double* {
    const auto it = values.find(iso + '|' + std::string(indicator));
    return it == values.end() ? nullptr : &it->second;
  };

  std::size_t active = 0;
  for (auto& country : countries_) {
    ExternalState x;
    const double* exports = find(country.id, "exports_pct_gdp");
    const double* imports = find(country.id, "imports_pct_gdp");
    if (exports != nullptr && imports != nullptr && *exports > 0.0 && *imports > 0.0) {
      x.export_share0 = *exports / 100.0;
      x.import_share0 = *imports / 100.0;
      const double* ca = find(country.id, "current_account_pct_gdp");
      x.current_account0 = ca != nullptr ? *ca / 100.0 : x.export_share0 - x.import_share0;
      x.income_share0 = x.current_account0 - (x.export_share0 - x.import_share0);
      x.net_exports = x.export_share0 - x.import_share0;
    }
    const double* gdp_usd = find(country.id, "gdp_usd");
    if (gdp_usd != nullptr && *gdp_usd > 0.0) {
      x.world_weight = *gdp_usd;
      const double* reserves = find(country.id, "reserves_usd");
      if (reserves != nullptr && *reserves >= 0.0) {
        x.reserves0 = *reserves / *gdp_usd;
        x.reserves = x.reserves0;
      }
    }
    const double* fx = find(country.id, "fx_lcu_per_usd");
    if (fx != nullptr && *fx > 0.0) {
      x.nominal_fx = *fx;
    }
    country.external = x;
    country.external_explain = ExternalExplain{};

    // Stage 6a: sector accounts and supply chains.
    IndustryState ind;
    const double* agriculture = find(country.id, "agriculture_va_pct_gdp");
    const double* industry = find(country.id, "industry_va_pct_gdp");
    if (agriculture != nullptr && industry != nullptr) {
      const double* manufacturing = find(country.id, "manufacturing_va_pct_gdp");
      const double* rents = find(country.id, "natural_resource_rents_pct_gdp");
      ind.shares = sector_shares(*agriculture, *industry,
                                 manufacturing != nullptr ? *manufacturing : -1.0,
                                 rents != nullptr ? *rents : -1.0);
    }
    if (x.active()) {
      ind.import_penetration = import_penetration(x.export_share0, x.import_share0);
    }
    country.industry = ind;
    country.industry_explain = IndustryExplain{};
    if (x.active()) {
      ++active;
    }
  }
  // Dollar value of each country's GDP unit, fixed here so that losing
  // regions later does not change what its money is worth abroad. Countries
  // without a sourced dollar GDP use the world average.
  double usd_sum = 0.0;
  double gdp_sum = 0.0;
  for (auto& country : countries_) {
    const double gdp = national_gdp_of(owned_regions.of(country), country.id);
    country.usd_per_unit = 0.0;
    if (country.external.world_weight > 0.0 && gdp > 0.0) {
      country.usd_per_unit = country.external.world_weight / gdp;
      usd_sum += country.external.world_weight;
      gdp_sum += gdp;
    }
  }
  if (gdp_sum > 0.0) {
    for (auto& country : countries_) {
      if (!(country.usd_per_unit > 0.0)) {
        country.usd_per_unit = usd_sum / gdp_sum;
      }
    }
  }
  return active;
}

void WorldState::apply_industry_day() noexcept {
  const std::size_t n = countries_.size();
  const double dt = 1.0 / IndustryParams::k_days_per_year;
  const SeaControl sea = sea_control(*this);
  for (std::size_t i = 0; i < n; ++i) {
    CountryState& country = countries_[i];
    IndustryExplain e;
    IndustryState& s = country.industry;
    e.supply_factor = s.supply_factor;
    if (!s.active() || !country.macro.calibrated()) {
      country.industry_explain = e;
      continue;
    }
    if (s.trades()) {
      // Share of the rest of the world (by sourced GDP in US dollars) this
      // country cannot trade with today.
      double weight = 0.0;
      double blocked = 0.0;
      for (std::size_t j = 0; j < n; ++j) {
        const double w = countries_[j].external.world_weight;
        if (j == i || !(w > 0.0)) {
          continue;
        }
        weight += w;
        if (trade_blocked_between(i, j)) {
          blocked += w;
        } else {
          blocked += w * sea.loss(i, j); // the way round a closed strait
        }
      }
      e.blocked = weight > 0.0 ? blocked / weight : 0.0;
      if (!s.blocked_set) {
        // Trade the country already could not do at the start is priced in.
        s.blocked0 = e.blocked;
        s.blocked_set = true;
      }
      e.shock = std::max(0.0, e.blocked - s.blocked0);
      // P2e: a sanction-resistant economy re-routes more at once and adapts
      // faster; strategic reserves cushion the first shock.
      const double diversion = immediate_diversion(*this, country);
      double adapt_dt = dt;
      if (ratchet_tier(country, Ratchet::SanctionResistant) > 0) {
        adapt_dt = dt * InertiaParams::k_resistant_adaptation;
      }
      e.missing = (1.0 - diversion) * std::max(0.0, e.shock - s.adapted);
      s.adapted = adapt(s.adapted, e.shock, adapt_dt);
      e.loss = supply_losses(s.import_penetration, e.missing);
    }
    const double next = supply_factor(s.shares, e.loss);
    e.supply_change = s.supply_factor > 0.0 ? next / s.supply_factor - 1.0 : 0.0;
    s.supply_factor = next;
    e.supply_factor = next;
    e.scarcity_inflation = IndustryParams::k_scarcity_inflation * (1.0 - next);
    country.industry_explain = e;
  }
}

void WorldState::apply_external_day() noexcept {
  const OwnedRegions owned_regions(countries_, regions_);
  using P = ExternalParams;
  // World demand: output gaps of the calibrated trading countries, weighted
  // by their sourced GDP in US dollars (game GDP is not comparable across
  // countries). Read before any country moves, so the order does not matter.
  double weight_sum = 0.0;
  double weighted_gap = 0.0;
  for (const auto& country : countries_) {
    if (country.external.active() && country.macro.calibrated() &&
        country.external.world_weight > 0.0) {
      weight_sum += country.external.world_weight;
      weighted_gap += country.external.world_weight * country.macro.output_gap;
    }
  }
  const double dt = 1.0 / P::k_days_per_year;

  for (auto& country : countries_) {
    ExternalExplain e;
    ExternalState& x = country.external;
    if (!x.active() || !country.macro.calibrated()) {
      country.external_explain = e;
      continue;
    }
    const double national = national_gdp_of(owned_regions.of(country), country.id);
    const double premium = country_premium(country, debt_ratio_of(country.debt, national));
    // Real return a foreign saver earns: the rate, net of the default premium,
    // less today's inflation. Today's inflation rather than the expected path,
    // because expectations in high-inflation countries are anchored toward 2%
    // faster than prices move, which would show a large real rate that no
    // saver is paid.
    const double real_rate =
        clamp01(country.interest_rate) - premium - clamp_inflation(country.inflation);
    if (!x.rates_set) {
      // The start is an equilibrium: today's real rate and premium are the
      // reference, so the currency only moves when they change.
      x.real_rate0 = real_rate;
      x.premium0 = premium;
      x.rates_set = true;
    }
    const double gap = country.macro.output_gap;
    // The rest of the world: every other trading country (a country's own
    // boom is not foreign demand for its exports).
    double world_gap = 0.0;
    {
      double w = weight_sum;
      double wg = weighted_gap;
      if (x.world_weight > 0.0) {
        w -= x.world_weight;
        wg -= x.world_weight * gap;
      }
      world_gap = w > 0.0 ? wg / w : 0.0;
    }
    // Stage 6a: partners the country cannot trade with, and has not yet
    // replaced, buy nothing and sell nothing (industry.hpp).
    const double reach = 1.0 - std::clamp(country.industry_explain.missing, 0.0, 1.0);
    e.exports = reach * export_share(x.export_share0, x.real_fx, world_gap);
    e.imports = reach * import_share(x.import_share0, x.real_fx, gap);
    e.net_exports = e.exports - e.imports;
    e.current_account = e.net_exports + x.income_share0;
    // Demand line for GDP: only the parts of net exports that domestic income
    // does not set (relative prices and foreign demand). Imports that rise
    // with the country's own output are a leak already inside that output;
    // feeding them back as a separate demand shock would count them twice and,
    // for economies that import more than 2/3 of GDP, make the gap explode.
    // Imports lost to blocked partners are a supply loss (the supply factor),
    // not extra demand for home goods, so they stay at the unblocked level here.
    const double demand_line =
        e.exports - import_share(x.import_share0, x.real_fx, 0.0);

    if (x.has_reserves()) {
      e.reserve_months = reserve_months(x.reserves, e.imports);
      const double start_months = reserve_months(x.reserves0, x.import_share0);
      const double threshold = std::min(P::k_adequate_import_months, start_months);
      e.reserve_stress = reserve_stress(e.reserve_months, threshold);
    }

    FxInputs in;
    in.real_rate = real_rate;
    in.real_rate0 = x.real_rate0;
    in.premium = premium;
    in.premium0 = x.premium0;
    in.current_account = e.current_account;
    in.current_account0 = x.current_account0;
    in.reserve_stress = e.reserve_stress;
    in.real_fx = x.real_fx;
    const double change = real_fx_change(in, e);
    x.real_fx = step_real_fx(x.real_fx, change, dt);
    if (x.has_reserves()) {
      x.reserves = std::max(0.0, x.reserves + (e.current_account - x.current_account0) * dt);
    }
    if (x.nominal_fx > 0.0) {
      const double nominal =
          change + clamp_inflation(country.inflation) - P::k_world_inflation;
      x.nominal_fx *= std::exp(nominal * dt);
    }
    e.import_inflation = import_price_inflation(e.imports, change);
    e.net_exports_change = demand_line - x.net_exports;
    x.net_exports = demand_line;
    country.external_explain = e;
  }
}

} // namespace gsg
