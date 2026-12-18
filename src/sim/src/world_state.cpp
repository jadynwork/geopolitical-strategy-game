#include <algorithm>
#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string_view>
#include <unordered_map>
#include <string>
#include <utility>
#include <vector>

namespace gsg {
namespace {

[[nodiscard]] double clamp01(double value) noexcept {
  if (value < 0.0) {
    return 0.0;
  }
  if (value > 1.0) {
    return 1.0;
  }
  return value;
}

[[nodiscard]] double clamp_low_zero(double value) noexcept {
  return value < 0.0 ? 0.0 : value;
}

// Records the change since `before` (after clamping) under `cause`, so the
// recorded causes always sum to the day's real change in unrest.
void note_unrest(RegionState& region, UnrestCause cause, double before) noexcept {
  region.unrest_causes[static_cast<std::size_t>(cause)] += region.unrest - before;
}

[[nodiscard]] double clamp_inflation(double value) noexcept {
  if (value < EconomyParams::k_inflation_min) {
    return EconomyParams::k_inflation_min;
  }
  if (value > EconomyParams::k_inflation_max) {
    return EconomyParams::k_inflation_max;
  }
  return value;
}

[[nodiscard]] double resource_input_coverage(const RegionState& region) noexcept {
  const auto cover = [](double stock, double use) noexcept {
    const double reserve = use * EconomyParams::k_resource_shortage_coverage_days;
    if (!(reserve > 0.0)) {
      return 1.0;
    }
    const double held = stock > 0.0 ? stock : 0.0;
    double coverage = held / reserve;
    if (coverage > 1.0) {
      coverage = 1.0;
    }
    return coverage;
  };
  const double food =
      cover(region.food, region.population * EconomyParams::k_food_consumption_per_population);
  const double energy =
      cover(region.energy, region.population * EconomyParams::k_energy_consumption_per_population);
  const double materials = cover(
      region.materials, region.population * EconomyParams::k_materials_consumption_per_population);
  return (food + energy + materials) / 3.0;
}

void note_gdp_drop(RegionState& region) noexcept {
  const double before = region.gdp_at_day_start;
  if (!(before > 0.0) || !(region.gdp < before)) {
    region.gdp_drop = 0.0;
    return;
  }
  region.gdp_drop = (before - region.gdp) / before;
}

[[nodiscard]] double clamp11(double value) noexcept {
  if (value < -1.0) {
    return -1.0;
  }
  if (value > 1.0) {
    return 1.0;
  }
  return value;
}

[[nodiscard]] double debt_ratio_of(double debt, double national_gdp) noexcept {
  if (debt <= 0.0) {
    return 0.0;
  }
  if (national_gdp > 0.0) {
    return debt / national_gdp;
  }
  return debt / EconomyParams::k_inflation_debt_scale;
}

/// Spending bonus for one resource. At reference population, production, and
/// infrastructure this is `unit_gain * spending` (the old flat daily gain).
[[nodiscard]] double resource_spend_gain(double population, double production,
                                         double infrastructure, double research_level,
                                         double spending, double consumption,
                                         double unit_gain) noexcept {
  if (spending == 0.0 || unit_gain == 0.0 || consumption <= 0.0) {
    return 0.0;
  }
  const double reference = EconomyParams::k_default_region_population * consumption;
  if (reference <= 0.0) {
    return 0.0;
  }
  const double prod_factor =
      (EconomyParams::k_placeholder_region_production > 0.0
           ? clamp_low_zero(production) / EconomyParams::k_placeholder_region_production
           : 0.0) *
      (0.5 + clamp01(infrastructure)) *
      (1.0 + EconomyParams::k_research_production_factor * clamp_low_zero(research_level));
  const double daily = clamp_low_zero(population) * consumption;
  return unit_gain * spending * (daily / reference) * prod_factor;
}

struct SectorMix {
  double agriculture{EconomyParams::k_sector_agriculture_share};
  double industry{EconomyParams::k_sector_industry_share};
  double services{EconomyParams::k_sector_services_share};
  double spend_index{1.0};
};

[[nodiscard]] double stock_coverage(double stock, double reserve) noexcept {
  if (reserve <= 0.0) {
    return 1.0;
  }
  const double ratio = clamp_low_zero(stock) / reserve;
  return ratio > 1.0 ? 1.0 : ratio;
}

[[nodiscard]] SectorMix sector_mix(const RegionState& region,
                                   const CountryState* owner) noexcept {
  const double agriculture = owner != nullptr ? clamp01(owner->agriculture_spending) : 0.0;
  const double energy = owner != nullptr ? clamp01(owner->energy_spending) : 0.0;
  const double materials = owner != nullptr ? clamp01(owner->materials_spending) : 0.0;
  const double education = owner != nullptr ? clamp01(owner->education_investment) : 0.0;
  const double healthcare = owner != nullptr ? clamp01(owner->healthcare_investment) : 0.0;
  const double research = owner != nullptr ? clamp01(owner->research_spending) : 0.0;

  const double agriculture_mult =
      1.0 + EconomyParams::k_sector_spend_weight * agriculture;
  const double industry_mult =
      1.0 + EconomyParams::k_sector_spend_weight * 0.5 * (energy + materials);
  const double services_mult =
      1.0 + EconomyParams::k_sector_spend_weight * ((education + healthcare + research) / 3.0);

  const double days = EconomyParams::k_resource_shortage_coverage_days;
  const double food_reserve =
      region.population * EconomyParams::k_food_consumption_per_population * days;
  const double energy_reserve =
      region.population * EconomyParams::k_energy_consumption_per_population * days;
  const double materials_reserve =
      region.population * EconomyParams::k_materials_consumption_per_population * days;
  const double industry_coverage =
      0.5 * (stock_coverage(region.energy, energy_reserve) +
             stock_coverage(region.materials, materials_reserve));

  // Stage 6a: a country with sourced value-added shares uses them in place
  // of the placeholder anchors (industry.hpp).
  double agriculture_share = EconomyParams::k_sector_agriculture_share;
  double industry_share = EconomyParams::k_sector_industry_share;
  double services_share = EconomyParams::k_sector_services_share;
  if (owner != nullptr && owner->industry.active()) {
    const SectorArray& s = owner->industry.shares;
    agriculture_share = s[static_cast<std::size_t>(Sector::agriculture)];
    industry_share = s[static_cast<std::size_t>(Sector::extraction)] +
                     s[static_cast<std::size_t>(Sector::manufacturing)] +
                     s[static_cast<std::size_t>(Sector::other_industry)];
    services_share = s[static_cast<std::size_t>(Sector::services)];
  }
  const double agriculture_weight =
      agriculture_share * agriculture_mult * stock_coverage(region.food, food_reserve);
  const double industry_weight = industry_share * industry_mult * industry_coverage;
  const double services_weight = services_share * services_mult;
  const double weight = agriculture_weight + industry_weight + services_weight;

  SectorMix mix;
  mix.spend_index = agriculture_share * agriculture_mult + industry_share * industry_mult +
                    services_share * services_mult;
  if (weight > 0.0) {
    mix.agriculture = agriculture_weight / weight;
    mix.industry = industry_weight / weight;
    mix.services = services_weight / weight;
  }
  return mix;
}

void write_sector_output(RegionState& region, const CountryState* owner) noexcept {
  const SectorMix mix = sector_mix(region, owner);
  const double gdp = clamp_low_zero(region.gdp);
  region.agriculture_output = gdp * mix.agriculture;
  region.industry_output = gdp * mix.industry;
  region.services_output = gdp * mix.services;
}

/// 0 on a one-day reserve, in (0, 1) for a surplus, in [-1, 0) for a shortage.
[[nodiscard]] double stock_position(double stock, double reserve) noexcept {
  if (!(reserve > 0.0)) {
    return 0.0;
  }
  const double coverage = clamp_low_zero(stock) / reserve;
  if (coverage > 1.0) {
    const double extra = coverage - 1.0;
    return extra / (1.0 + extra);
  }
  if (coverage < 1.0) {
    return coverage - 1.0;
  }
  return 0.0;
}

[[nodiscard]] GoodsTrade compute_goods_trade(const RegionState& region,
                                            const CountryState* owner) noexcept {
  GoodsTrade trade;
  if (region.rebelling) {
    return trade;
  }
  const double gdp = clamp_low_zero(region.gdp);
  const SectorMix mix = sector_mix(region, owner);
  const double agriculture = gdp * mix.agriculture;
  const double industry = gdp * mix.industry;
  const double days = EconomyParams::k_resource_shortage_coverage_days;
  const double food_pos = stock_position(
      region.food, region.population * EconomyParams::k_food_consumption_per_population * days);
  const double energy_pos = stock_position(
      region.energy,
      region.population * EconomyParams::k_energy_consumption_per_population * days);
  const double materials_pos = stock_position(
      region.materials,
      region.population * EconomyParams::k_materials_consumption_per_population * days);

  const auto add_export = [&trade](double volume, double position) noexcept {
    if (position > 0.0 && volume > 0.0) {
      trade.exports += volume * position;
    }
  };
  const auto add_import = [&trade](double volume, double position) noexcept {
    if (position < 0.0 && volume > 0.0) {
      trade.imports += volume * (-position);
    }
  };

  add_export(agriculture, food_pos);
  add_import(gdp * EconomyParams::k_sector_agriculture_share, food_pos);
  add_export(0.5 * industry, energy_pos);
  add_import(gdp * EconomyParams::k_sector_industry_share * 0.5, energy_pos);
  add_export(0.5 * industry, materials_pos);
  add_import(gdp * EconomyParams::k_sector_industry_share * 0.5, materials_pos);
  return trade;
}

[[nodiscard]] double national_gdp_of(const std::vector<RegionState>& regions,
                                     std::string_view country_id) noexcept {
  double gdp = 0.0;
  for (const auto& region : regions) {
    if (region.country == country_id && !region.rebelling) {
      gdp += clamp_low_zero(region.gdp);
    }
  }
  return gdp;
}

[[nodiscard]] double move_toward(double value, double target, double step) noexcept {
  if (value < target) {
    const double next = value + step;
    return next < target ? next : target;
  }
  if (value > target) {
    const double next = value - step;
    return next > target ? next : target;
  }
  return value;
}

[[nodiscard]] double readiness_target(double military, double research_level) noexcept {
  const double research = clamp_low_zero(research_level);
  double target = clamp01(military) *
                  (1.0 + EconomyParams::k_research_readiness_factor * research);
  if (target < 0.0) {
    return 0.0;
  }
  if (target > 1.0) {
    return 1.0;
  }
  return target;
}

/// Positive manpower changes stop at the population cap and at what today's
/// cash can upkeep. Shrinking is not limited by cash.
void adjust_army(CountryState& country, double military, double owned_d,
                 double population, double income, double other_costs,
                 double budget_scale, bool ai) noexcept {
  const double army = clamp_low_zero(country.army_strength);
  const double cap =
      population > 0.0 ? population * EconomyParams::k_max_mobilization /
                             EconomyParams::k_personnel_per_strength
                       : 0.0;
  double delta = 0.0;
  if (ai) {
    double target = EconomyParams::k_army_supported_per_region * clamp01(military) * owned_d;
    if (target > cap) {
      target = cap;
    }
    if (target < 0.0) {
      target = 0.0;
    }
    const double step = EconomyParams::k_placeholder_army_growth_per_region * owned_d;
    delta = move_toward(army, target, step) - army;
  } else {
    delta = EconomyParams::k_placeholder_army_growth_per_region *
            (clamp01(military) - EconomyParams::k_default_military_spending) * owned_d;
    if (delta > 0.0) {
      // Upkeep of this ceiling matches the military spending line, and the
      // population cap is the other stop. Spending at the default does not
      // reach this branch (its daily change is zero).
      double ceiling =
          EconomyParams::k_army_supported_per_region * clamp01(military) * owned_d;
      if (ceiling > cap) {
        ceiling = cap;
      }
      const double room = ceiling - army;
      if (room <= 0.0) {
        delta = 0.0;
      } else if (delta > room) {
        delta = room;
      }
    }
  }
  if (delta > 0.0) {
    const double rate = EconomyParams::k_army_upkeep_per_strength * budget_scale;
    if (rate > 0.0) {
      const double cash_room = (country.treasury + income - other_costs) / rate - army;
      if (cash_room <= 0.0) {
        delta = 0.0;
      } else if (delta > cash_room) {
        delta = cash_room;
      }
    }
  }
  country.army_strength = clamp_low_zero(army + delta);
}

} // namespace

double military_deterrence(const CountryState& country) noexcept {
  const double army = country.army_strength < 0.0 ? 0.0 : country.army_strength;
  double ready = country.readiness;
  if (ready < 0.0) {
    ready = 0.0;
  } else if (ready > 1.0) {
    ready = 1.0;
  }
  return army * ready;
}

double military_power_projection(const CountryState& country) noexcept {
  const double research = country.research_level < 0.0 ? 0.0 : country.research_level;
  return military_deterrence(country) *
         (EconomyParams::k_projection_research_base + research);
}

GoodsTrade region_goods_trade(const RegionState& region,
                             const CountryState* owner) noexcept {
  return compute_goods_trade(region, owner);
}

WorldState WorldState::from_world_data(const data::WorldData& data) {
  WorldState world;
  world.countries_.reserve(data.countries.size());
  for (const auto& c : data.countries) {
    CountryState live;
    live.id = c.id;
    live.name = c.name;
    live.iso2 = c.iso2;
    live.capital_region = c.capital_region;
    live.treasury = EconomyParams::k_placeholder_initial_treasury;
    live.debt = c.debt.has_value() ? clamp_low_zero(*c.debt) : EconomyParams::k_default_debt;
    live.debt_repayment = EconomyParams::k_default_debt_repayment;
    live.spending_level = EconomyParams::k_default_spending_level;
    live.tax_rate = EconomyParams::k_default_tax_rate;
    live.military_spending = EconomyParams::k_default_military_spending;
    if (c.military_gdp_share.has_value() &&
        EconomyParams::k_military_gdp_share_at_default > 0.0) {
      live.military_spending = clamp01(
          *c.military_gdp_share / EconomyParams::k_military_gdp_share_at_default *
          EconomyParams::k_default_military_spending);
    }
    live.army_strength = EconomyParams::k_placeholder_initial_army_strength;
    if (c.active_personnel.has_value()) {
      live.army_strength =
          clamp_low_zero(*c.active_personnel / EconomyParams::k_personnel_per_strength);
    }
    // Research starts at 0, so readiness begins on its spending target.
    live.readiness = live.military_spending;
    live.infrastructure_investment = EconomyParams::k_default_infrastructure_investment;
    live.education_investment = EconomyParams::k_default_education_investment;
    live.healthcare_investment = EconomyParams::k_default_healthcare_investment;
    live.anti_corruption_spending = EconomyParams::k_default_anti_corruption_spending;
    live.policing_spending = EconomyParams::k_default_policing_spending;
    live.welfare_spending = EconomyParams::k_default_welfare_spending;
    live.research_spending = EconomyParams::k_default_research_spending;
    live.research_level = EconomyParams::k_default_research_level;
    live.stability_spending = EconomyParams::k_default_stability_spending;
    live.agriculture_spending = EconomyParams::k_default_agriculture_spending;
    live.energy_spending = EconomyParams::k_default_energy_spending;
    live.materials_spending = EconomyParams::k_default_materials_spending;
    live.corruption = c.corruption.has_value() ? clamp01(*c.corruption)
                                               : EconomyParams::k_default_corruption;
    live.approval = c.approval.has_value() ? clamp01(*c.approval)
                                           : EconomyParams::k_default_approval;
    live.inflation = c.inflation.has_value() ? clamp_inflation(*c.inflation)
                                             : EconomyParams::k_default_inflation;
    live.interest_rate = c.interest_rate.has_value() ? clamp01(*c.interest_rate)
                                                     : EconomyParams::k_default_interest_rate;
    live.tax_revenue_share = c.tax_revenue_share.has_value()
                                 ? clamp01(*c.tax_revenue_share)
                                 : MacroParams::k_default_tax_revenue_share;
    world.countries_.push_back(std::move(live));
  }

  world.regions_.reserve(data.regions.size());
  for (const auto& r : data.regions) {
    RegionState live;
    live.id = r.id;
    live.country = r.country;
    live.name = r.name;
    live.unrest = clamp01(r.unrest);
    live.baseline_unrest = live.unrest;
    live.production = EconomyParams::k_placeholder_region_production;
    live.high_unrest_days = 0;
    live.rebelling = false;
    live.rebelling_days = 0;
    live.population = r.population.has_value()
                          ? clamp_low_zero(*r.population)
                          : EconomyParams::k_default_region_population;
    live.infrastructure = r.infrastructure.has_value()
                              ? clamp01(*r.infrastructure)
                              : EconomyParams::k_default_infrastructure;
    live.unemployment = r.unemployment.has_value() ? clamp01(*r.unemployment)
                                                   : EconomyParams::k_default_unemployment;
    const double starting_stock =
        EconomyParams::starting_resource_stock(live.population);
    live.food = r.food.has_value() ? clamp_low_zero(*r.food) : starting_stock;
    live.energy = r.energy.has_value() ? clamp_low_zero(*r.energy) : starting_stock;
    live.materials =
        r.materials.has_value() ? clamp_low_zero(*r.materials) : starting_stock;
    live.education = r.education.has_value() ? clamp01(*r.education)
                                             : EconomyParams::k_default_education;
    live.healthcare = r.healthcare.has_value() ? clamp01(*r.healthcare)
                                               : EconomyParams::k_default_healthcare;
    live.crime = r.crime.has_value() ? clamp01(*r.crime) : EconomyParams::k_default_crime;
    live.gdp = r.gdp.has_value() ? clamp_low_zero(*r.gdp) : EconomyParams::k_default_region_gdp;
    world.regions_.push_back(std::move(live));
  }
  // A seeded army larger than spending can support is cut back to that
  // ceiling so day-1 upkeep stays on the military line. Placeholder armies
  // (no personnel field) sit at or under the same ceiling.
  for (auto& country : world.countries_) {
    std::size_t owned = 0;
    double population = 0.0;
    for (const auto& region : world.regions_) {
      if (region.country != country.id) {
        continue;
      }
      ++owned;
      population += clamp_low_zero(region.population);
    }
    const double owned_d = static_cast<double>(owned);
    double ceiling =
        EconomyParams::k_army_supported_per_region * country.military_spending * owned_d;
    const double pop_cap =
        population > 0.0 ? population * EconomyParams::k_max_mobilization /
                               EconomyParams::k_personnel_per_strength
                         : 0.0;
    if (ceiling > pop_cap) {
      ceiling = pop_cap;
    }
    if (country.army_strength > ceiling) {
      country.army_strength = ceiling;
    }
  }
  world.rebuild_relations();
  return world;
}

void WorldState::rebuild_relations() noexcept {
  const std::size_t n = countries_.size();
  const std::size_t pairs = n < 2 ? 0 : (n * (n - 1)) / 2;
  relations_.assign(pairs, EconomyParams::k_default_relation);
  stances_.assign(n * n, EconomyParams::k_default_stance);
  alliances_.assign(pairs, 0);
  sanctions_.assign(n * n, 0);
  wars_.assign(pairs, 0);
}

std::size_t WorldState::pair_index(std::size_t i, std::size_t j, std::size_t n) noexcept {
  if (i > j) {
    const std::size_t tmp = i;
    i = j;
    j = tmp;
  }
  // pairs (0,1)..(0,n-1), (1,2)..(1,n-1), ...
  return i * (2 * n - i - 1) / 2 + (j - i - 1);
}

std::size_t WorldState::find_country_index(std::string_view id) const noexcept {
  for (std::size_t i = 0; i < countries_.size(); ++i) {
    if (countries_[i].id == id) {
      return i;
    }
  }
  return countries_.size();
}

const CountryState* WorldState::find_country(std::string_view id) const noexcept {
  for (const auto& c : countries_) {
    if (c.id == id) {
      return &c;
    }
  }
  return nullptr;
}

CountryState* WorldState::find_country(std::string_view id) noexcept {
  for (auto& c : countries_) {
    if (c.id == id) {
      return &c;
    }
  }
  return nullptr;
}

std::size_t WorldState::seed_starting_programs(const std::vector<data::StatRow>& rows) {
  // Every program starts at the neutral level (D-017). Research then takes its
  // sourced level where the pack has one: R&D spending / GDP (PR 16
  // rnd_expenditure_pct_gdp), read against k_research_share_at_full. The pack
  // has no spending share for education, health, stability, agriculture,
  // energy or materials, so those stay neutral.
  std::unordered_map<std::string, double> rnd;
  for (const auto& row : rows) {
    if (row.indicator != "rnd_expenditure_pct_gdp" || !row.value.has_value() ||
        row.status == data::StatStatus::Missing || row.status == data::StatStatus::Unknown ||
        !std::isfinite(*row.value) || *row.value < 0.0) {
      continue;
    }
    rnd[row.iso3] = *row.value;
  }
  std::size_t sourced = 0;
  for (auto& country : countries_) {
    country.education_investment = EconomyParams::k_neutral_program_spending;
    country.healthcare_investment = EconomyParams::k_neutral_program_spending;
    country.stability_spending = EconomyParams::k_neutral_program_spending;
    country.agriculture_spending = EconomyParams::k_neutral_program_spending;
    country.energy_spending = EconomyParams::k_neutral_program_spending;
    country.materials_spending = EconomyParams::k_neutral_program_spending;
    country.research_spending = EconomyParams::k_neutral_program_spending;
    const auto it = rnd.find(country.id);
    if (it != rnd.end()) {
      country.research_spending =
          clamp01(it->second / 100.0 / EconomyParams::k_research_share_at_full);
      ++sourced;
    }
  }
  return sourced;
}

namespace {

/// The military scale that fiscal calibration sets (apply_economy_day). Military
/// target and military cost both scale with GDP, so the GDP and budget scales
/// cancel: the value is c·K / (k_default_military_spending · days · 2 ·
/// k_placeholder_military_cost_per_region), with c the military GDP share at
/// default and K the reference region GDP. It is exact for a military share
/// above zero.
[[nodiscard]] double planned_military_scale() noexcept {
  return EconomyParams::k_military_gdp_share_at_default * EconomyParams::k_default_region_gdp /
         (EconomyParams::k_default_military_spending * MacroParams::k_days_per_year * 2.0 *
          EconomyParams::k_placeholder_military_cost_per_region);
}

} // namespace

double WorldState::army_upkeep_of(const CountryState& country) const noexcept {
  double gdp = 0.0;
  std::size_t owned = 0;
  for (const auto& region : regions_) {
    if (region.country != country.id) {
      continue;
    }
    ++owned;
    if (!region.rebelling) {
      gdp += clamp_low_zero(region.gdp);
    }
  }
  double budget_scale = 1.0;
  if (owned > 0) {
    budget_scale = gdp / (EconomyParams::k_default_region_gdp * static_cast<double>(owned));
  }
  if (country.macro.fiscal_calibrated()) {
    budget_scale *= country.macro.military_scale;
  } else {
    // Before the first economy day the calibrated military scale is not stored
    // yet. Calibration sets it to the same value for every country with a
    // military share above zero (see planned_military_scale), so the day-one
    // figure matches the first day's.
    budget_scale *= planned_military_scale();
  }
  return clamp_low_zero(country.army_strength) * EconomyParams::k_army_upkeep_per_strength *
         budget_scale;
}

bool WorldState::set_player_country(std::string_view id_or_iso2) noexcept {
  if (id_or_iso2.empty()) {
    player_country_id_.clear();
    return true;
  }
  auto ascii_lower = [](char c) noexcept {
    const auto uc = static_cast<unsigned char>(c);
    return static_cast<char>(std::tolower(uc));
  };
  auto iequals = [&](std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
      return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
      if (ascii_lower(a[i]) != ascii_lower(b[i])) {
        return false;
      }
    }
    return true;
  };
  for (const auto& c : countries_) {
    if (iequals(c.id, id_or_iso2) || iequals(c.iso2, id_or_iso2)) {
      player_country_id_ = c.id;
      return true;
    }
  }
  return false;
}

bool WorldState::set_spending_level(std::string_view country_id, double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->spending_level = clamp01(level);
  return true;
}

bool WorldState::set_tax_rate(std::string_view country_id, double rate) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->tax_rate = clamp01(rate);
  return true;
}

bool WorldState::set_military_spending(std::string_view country_id, double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->military_spending = clamp01(level);
  return true;
}

bool WorldState::set_infrastructure_investment(std::string_view country_id,
                                               double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->infrastructure_investment = clamp01(level);
  return true;
}

bool WorldState::set_education_investment(std::string_view country_id,
                                          double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->education_investment = clamp01(level);
  return true;
}

bool WorldState::set_healthcare_investment(std::string_view country_id,
                                           double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->healthcare_investment = clamp01(level);
  return true;
}

bool WorldState::set_anti_corruption_spending(std::string_view country_id,
                                              double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->anti_corruption_spending = clamp01(level);
  return true;
}

bool WorldState::set_policing_spending(std::string_view country_id,
                                       double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->policing_spending = clamp01(level);
  return true;
}

bool WorldState::set_welfare_spending(std::string_view country_id,
                                      double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->welfare_spending = clamp01(level);
  return true;
}

bool WorldState::set_research_spending(std::string_view country_id,
                                       double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->research_spending = clamp01(level);
  return true;
}

bool WorldState::set_stability_spending(std::string_view country_id,
                                        double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->stability_spending = clamp01(level);
  return true;
}

bool WorldState::set_agriculture_spending(std::string_view country_id,
                                          double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->agriculture_spending = clamp01(level);
  return true;
}

bool WorldState::set_energy_spending(std::string_view country_id,
                                     double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->energy_spending = clamp01(level);
  return true;
}

bool WorldState::set_materials_spending(std::string_view country_id,
                                        double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->materials_spending = clamp01(level);
  return true;
}

bool WorldState::set_debt_repayment(std::string_view country_id, double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->debt_repayment = clamp01(level);
  return true;
}

bool WorldState::set_stance(std::string_view from_id, std::string_view toward_id,
                            double stance) noexcept {
  if (from_id == toward_id) {
    return false;
  }
  const std::size_t from = find_country_index(from_id);
  const std::size_t toward = find_country_index(toward_id);
  const std::size_t n = countries_.size();
  if (from >= n || toward >= n || stances_.size() != n * n) {
    return false;
  }
  stances_[from * n + toward] = clamp11(stance);
  return true;
}

bool WorldState::set_relation(std::string_view a_id, std::string_view b_id,
                              double score) noexcept {
  if (a_id == b_id) {
    return false;
  }
  const std::size_t a = find_country_index(a_id);
  const std::size_t b = find_country_index(b_id);
  const std::size_t n = countries_.size();
  if (a >= n || b >= n) {
    return false;
  }
  const std::size_t idx = pair_index(a, b, n);
  if (idx >= relations_.size()) {
    return false;
  }
  relations_[idx] = clamp11(score);
  // Wartime relations cannot rise above the hostile threshold.
  if (idx < wars_.size() && wars_[idx] != 0 &&
      relations_[idx] > EconomyParams::k_relation_hostile_threshold) {
    relations_[idx] = EconomyParams::k_relation_hostile_threshold;
  }
  // Hostile pairs cannot remain allied.
  if (idx < alliances_.size() &&
      relations_[idx] <= EconomyParams::k_relation_hostile_threshold) {
    alliances_[idx] = 0;
  }
  return true;
}

bool WorldState::set_alliance(std::string_view a_id, std::string_view b_id,
                              bool allied_flag) noexcept {
  if (a_id == b_id) {
    return false;
  }
  const std::size_t a = find_country_index(a_id);
  const std::size_t b = find_country_index(b_id);
  const std::size_t n = countries_.size();
  if (a >= n || b >= n) {
    return false;
  }
  const std::size_t idx = pair_index(a, b, n);
  if (idx >= alliances_.size()) {
    return false;
  }
  alliances_[idx] = allied_flag ? 1 : 0;
  return true;
}

double WorldState::relation_between(std::string_view a_id,
                                    std::string_view b_id) const noexcept {
  if (a_id == b_id) {
    return EconomyParams::k_default_relation;
  }
  const std::size_t a = find_country_index(a_id);
  const std::size_t b = find_country_index(b_id);
  const std::size_t n = countries_.size();
  if (a >= n || b >= n) {
    return EconomyParams::k_default_relation;
  }
  const std::size_t idx = pair_index(a, b, n);
  if (idx >= relations_.size()) {
    return EconomyParams::k_default_relation;
  }
  return relations_[idx];
}

double WorldState::stance_toward(std::string_view from_id,
                                 std::string_view toward_id) const noexcept {
  if (from_id == toward_id) {
    return EconomyParams::k_default_stance;
  }
  const std::size_t from = find_country_index(from_id);
  const std::size_t toward = find_country_index(toward_id);
  const std::size_t n = countries_.size();
  if (from >= n || toward >= n || stances_.size() != n * n) {
    return EconomyParams::k_default_stance;
  }
  return stances_[from * n + toward];
}

bool WorldState::allied(std::string_view a_id, std::string_view b_id) const noexcept {
  if (a_id == b_id) {
    return false;
  }
  const std::size_t a = find_country_index(a_id);
  const std::size_t b = find_country_index(b_id);
  const std::size_t n = countries_.size();
  if (a >= n || b >= n) {
    return false;
  }
  const std::size_t idx = pair_index(a, b, n);
  if (idx >= alliances_.size()) {
    return false;
  }
  return alliances_[idx] != 0;
}

bool WorldState::send_aid(std::string_view from_id, std::string_view to_id,
                          double amount) noexcept {
  if (amount < 0.0 || from_id == to_id) {
    return false;
  }
  const std::size_t from = find_country_index(from_id);
  const std::size_t to = find_country_index(to_id);
  const std::size_t n = countries_.size();
  if (from >= n || to >= n) {
    return false;
  }
  auto& donor = countries_[from];
  auto& recipient = countries_[to];
  const double available = clamp_low_zero(donor.treasury);
  const double sent = amount < available ? amount : available;
  donor.treasury = clamp_low_zero(donor.treasury - sent);
  recipient.treasury = clamp_low_zero(recipient.treasury + sent);
  donor.last_aid_sent += sent;
  recipient.last_aid_received += sent;
  if (sent > 0.0) {
    const std::size_t idx = pair_index(from, to, n);
    if (idx < relations_.size()) {
      relations_[idx] = clamp11(
          relations_[idx] + sent * EconomyParams::k_aid_relation_per_treasury_unit);
      if (idx < wars_.size() && wars_[idx] != 0 &&
          relations_[idx] > EconomyParams::k_relation_hostile_threshold) {
        relations_[idx] = EconomyParams::k_relation_hostile_threshold;
      }
    }
  }
  return true;
}

bool WorldState::set_sanction(std::string_view from_id, std::string_view toward_id,
                              bool active) noexcept {
  if (from_id == toward_id) {
    return false;
  }
  const std::size_t from = find_country_index(from_id);
  const std::size_t toward = find_country_index(toward_id);
  const std::size_t n = countries_.size();
  if (from >= n || toward >= n || sanctions_.size() != n * n) {
    return false;
  }
  sanctions_[from * n + toward] = active ? 1 : 0;
  if (active) {
    const std::size_t idx = pair_index(from, toward, n);
    if (idx < alliances_.size()) {
      alliances_[idx] = 0;
    }
  }
  return true;
}

bool WorldState::sanctioning(std::string_view from_id,
                             std::string_view toward_id) const noexcept {
  if (from_id == toward_id) {
    return false;
  }
  const std::size_t from = find_country_index(from_id);
  const std::size_t toward = find_country_index(toward_id);
  const std::size_t n = countries_.size();
  if (from >= n || toward >= n || sanctions_.size() != n * n) {
    return false;
  }
  return sanctions_[from * n + toward] != 0;
}

bool WorldState::set_war(std::string_view a_id, std::string_view b_id,
                         bool at_war_flag) noexcept {
  if (a_id == b_id) {
    return false;
  }
  const std::size_t a = find_country_index(a_id);
  const std::size_t b = find_country_index(b_id);
  const std::size_t n = countries_.size();
  if (a >= n || b >= n) {
    return false;
  }
  const std::size_t idx = pair_index(a, b, n);
  if (idx >= wars_.size()) {
    return false;
  }
  wars_[idx] = at_war_flag ? 1 : 0;
  if (at_war_flag) {
    if (idx < alliances_.size()) {
      alliances_[idx] = 0;
    }
    if (idx < relations_.size() &&
        relations_[idx] > EconomyParams::k_relation_hostile_threshold) {
      relations_[idx] = EconomyParams::k_relation_hostile_threshold;
    }
    // Sanctions between the pair are left unchanged (trade already blocked).
  }
  return true;
}

bool WorldState::at_war(std::string_view a_id, std::string_view b_id) const noexcept {
  if (a_id == b_id) {
    return false;
  }
  const std::size_t a = find_country_index(a_id);
  const std::size_t b = find_country_index(b_id);
  const std::size_t n = countries_.size();
  if (a >= n || b >= n) {
    return false;
  }
  const std::size_t idx = pair_index(a, b, n);
  if (idx >= wars_.size()) {
    return false;
  }
  return wars_[idx] != 0;
}

bool WorldState::trade_blocked_between(std::size_t a, std::size_t b) const noexcept {
  const std::size_t n = countries_.size();
  if (a >= n || b >= n || a == b) {
    return true;
  }
  const std::size_t idx = pair_index(a, b, n);
  if (idx < relations_.size() &&
      relations_[idx] <= EconomyParams::k_relation_hostile_threshold) {
    return true;
  }
  if (idx < wars_.size() && wars_[idx] != 0) {
    return true;
  }
  if (sanctions_.size() == n * n &&
      (sanctions_[a * n + b] != 0 || sanctions_[b * n + a] != 0)) {
    return true;
  }
  return false;
}

namespace {

/// National totals the macro core reads. Output is in "average people":
/// population times the per-person GDP index over the reference index.
struct MacroTotals {
  double population{0.0};
  double output{0.0};
  double unemployed{0.0};
};

[[nodiscard]] MacroTotals macro_totals(const std::vector<RegionState>& regions,
                                       std::string_view country_id) noexcept {
  MacroTotals t;
  for (const auto& region : regions) {
    if (region.country != country_id || region.rebelling) {
      continue;
    }
    const double people = clamp_low_zero(region.population);
    t.population += people;
    t.output += people * clamp_low_zero(region.gdp) / EconomyParams::k_default_region_gdp;
    t.unemployed += people * clamp01(region.unemployment);
  }
  return t;
}

/// Daily unrest the threshold rules add for one region today.
// Daily unrest from corruption above the high threshold, ramped (D-011).
[[nodiscard]] double corruption_unrest(double corruption) noexcept {
  const double above = corruption - EconomyParams::k_corruption_high_threshold;
  if (!(above > 0.0)) {
    return 0.0;
  }
  const double share = above / EconomyParams::k_corruption_unrest_ramp;
  return EconomyParams::k_corruption_high_unrest * (share < 1.0 ? share : 1.0);
}

[[nodiscard]] double chronic_pressure(const RegionState& region,
                                      const CountryState& owner) noexcept {
  double p = 0.0;
  if (region.education < EconomyParams::k_education_low_threshold) {
    p += EconomyParams::k_education_low_unrest;
  }
  if (region.healthcare < EconomyParams::k_healthcare_low_threshold) {
    p += EconomyParams::k_healthcare_low_unrest;
  }
  if (region.crime > EconomyParams::k_crime_high_threshold) {
    p += EconomyParams::k_crime_high_unrest;
  }
  p += corruption_unrest(owner.corruption);
  if (owner.approval < EconomyParams::k_approval_low_threshold) {
    p += EconomyParams::k_approval_low_unrest;
  }
  if (owner.inflation > EconomyParams::k_inflation_high_threshold) {
    p += EconomyParams::k_inflation_high_unrest;
  }
  return p;
}

/// Sovereign risk premium for a country. Lenders already priced the debt a
/// country starts with, so the premium starts above max(safe ratio, its
/// calibrated starting ratio) (stage 3).
[[nodiscard]] double country_premium(const CountryState& country, double debt_ratio) noexcept {
  double safe = MacroParams::k_safe_debt_ratio;
  if (country.macro.calibrated() && country.macro.start_debt_ratio > safe) {
    safe = country.macro.start_debt_ratio;
  }
  return risk_premium(debt_ratio, safe, MacroParams::k_risk_premium_slope,
                      MacroParams::k_risk_premium_cap);
}

[[nodiscard]] double potential_of(const MacroState& m, double population,
                                  double supply_factor = 1.0) noexcept {
  const double labor = population * (1.0 - clamp01(m.natural_unemployment));
  // Stage 6a: missing imported inputs scale potential down (industry.hpp).
  return supply_factor * cobb_douglas(m.tfp, m.capital, labor, MacroParams::k_capital_share);
}

} // namespace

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
  for (auto& country : countries_) {
    MacroState& m = country.macro;
    const MacroTotals totals = macro_totals(regions_, country.id);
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
          debt_ratio_of(country.debt, national_gdp_of(regions_, country.id));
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
            debt_ratio_of(country.debt, national_gdp_of(regions_, country.id));
        country.interest_rate = clamp01(
            m.policy_rate + country_premium(country, ratio));
      }
      for (auto& region : regions_) {
        if (region.country == country.id) {
          region.chronic_unrest = chronic_pressure(region, country);
        }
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
        potential_of(m, totals.population, country.industry.supply_factor);

    // Capital: K' = K + (I − δK)·dt with I = (s + public share · infra slider)·Y.
    const double invest_share =
        MacroParams::k_private_investment_share +
        MacroParams::k_public_investment_share * clamp01(country.infrastructure_investment);
    e.investment = invest_share * totals.output;
    e.depreciation = MacroParams::k_depreciation * m.capital;
    m.capital = accumulate_capital(m.capital, e.investment, MacroParams::k_depreciation, dt);
    // Technology: research raises A.
    e.tfp_growth = MacroParams::k_tfp_research_growth * clamp_low_zero(country.research_level);
    m.tfp *= 1.0 + e.tfp_growth * dt;

    e.output = totals.output;
    e.labor_natural = totals.population * (1.0 - clamp01(m.natural_unemployment));
    e.potential = potential_of(m, totals.population, country.industry.supply_factor);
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
    const double national = national_gdp_of(regions_, country.id);
    e.debt_ratio = debt_ratio_of(country.debt, national);
    // Stage 3.2: a debt brake. Debt above its starting ratio cuts spending;
    // debt below it changes nothing, because the player's sliders are the only
    // way spending goes up. Raising spending when debt was falling pushed
    // deficits into borrowing in a feedback loop (see docs/ECONOMY_PLAN.md).
    if (m.fiscal_calibrated() && m.start_debt_ratio > 0.0 && national > 0.0) {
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

void WorldState::apply_economy_day() noexcept {
  for (auto& country : countries_) {
    country.period = {};
    double base = 0.0;
    double national_gdp = 0.0;
    double unemployment_sum = 0.0;
    double population = 0.0;
    std::size_t owned = 0;
    for (const auto& region : regions_) {
      if (region.country != country.id) {
        continue;
      }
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
      unemployment_sum += clamp01(region.unemployment);
    }

    const double tax = clamp01(country.tax_rate);
    // income scales relative to default tax so T=0.5 preserves prior base income.
    double income = base * (tax / EconomyParams::k_default_tax_rate);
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
        const double program_raw =
            (EconomyParams::k_placeholder_edu_invest_cost_per_region *
                 clamp01(country.education_investment) +
             EconomyParams::k_placeholder_health_invest_cost_per_region *
                 clamp01(country.healthcare_investment) +
             EconomyParams::k_placeholder_research_cost_per_region *
                 clamp01(country.research_spending) +
             EconomyParams::k_placeholder_stability_cost_per_region *
                 clamp01(country.stability_spending) +
             EconomyParams::k_placeholder_agriculture_cost_per_region *
                 clamp01(country.agriculture_spending) +
             EconomyParams::k_placeholder_energy_cost_per_region *
                 clamp01(country.energy_spending) +
             EconomyParams::k_placeholder_materials_cost_per_region *
                 clamp01(country.materials_spending)) *
            owned_d * budget_scale;
        const double raw_costs =
            (EconomyParams::k_placeholder_upkeep_per_region +
             EconomyParams::k_placeholder_public_spend_per_region *
                 clamp01(country.spending_level)) *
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
        EconomyParams::k_research_level_gain * research -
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
    const double army_upkeep =
        clamp_low_zero(country.army_strength) *
        EconomyParams::k_army_upkeep_per_strength * military_budget_scale;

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

    // A primary surplus pays debt before the player slider spends the cash buffer.
    const double operating = income - costs - country.period.interest_paid;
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
        (harsh_tax > 0.0 ? EconomyParams::k_harsh_policy_unrest * harsh_tax : 0.0);

    // Public spending: above default calms people, below default unsettles
    // them at the same rate, and cuts past the harsh limit bite harder
    // (D-018). Positive spend_relief lowers unrest.
    const double above_spend = spend_level - EconomyParams::k_default_spending_level;
    const double harsh_cut = EconomyParams::k_harsh_spending_level - spend_level;
    const double spend_relief =
        EconomyParams::k_placeholder_spend_unrest_relief * above_spend -
        (harsh_cut > 0.0 ? EconomyParams::k_harsh_policy_unrest * harsh_cut : 0.0);

    const double infra_gain = EconomyParams::k_placeholder_infra_invest_gain * invest;
    const double edu_gain = EconomyParams::k_placeholder_edu_invest_gain * educate;
    const double research_gain =
        EconomyParams::k_placeholder_research_education_gain * research;
    const double health_gain =
        EconomyParams::k_placeholder_health_invest_gain * health_invest;
    const double anti_reduction =
        EconomyParams::k_placeholder_anti_corruption_reduction * anti;
    country.corruption = clamp01(country.corruption - anti_reduction);
    const double police_reduction =
        EconomyParams::k_placeholder_policing_crime_reduction * police;
    const double police_unrest_reduction =
        EconomyParams::k_placeholder_policing_unrest_reduction * police;
    const double welfare_reduction =
        EconomyParams::k_placeholder_welfare_unemployment_reduction * welfare;
    const double stability_reduction =
        EconomyParams::k_placeholder_stability_unrest_reduction * stability_spend;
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
    for (auto& region : regions_) {
      if (region.country != country.id) {
        continue;
      }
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
      const double food_gain = resource_spend_gain(
          region.population, region.production, infra_for_output, research_for_output,
          agriculture, EconomyParams::k_food_consumption_per_population,
          EconomyParams::k_placeholder_agriculture_food_gain);
      const double energy_gain = resource_spend_gain(
          region.population, region.production, infra_for_output, research_for_output,
          energy_spend, EconomyParams::k_energy_consumption_per_population,
          EconomyParams::k_placeholder_energy_stock_gain);
      const double materials_gain = resource_spend_gain(
          region.population, region.production, infra_for_output, research_for_output,
          materials_spend, EconomyParams::k_materials_consumption_per_population,
          EconomyParams::k_placeholder_materials_stock_gain);
      region.food = clamp_low_zero(region.food + food_gain);
      region.energy = clamp_low_zero(region.energy + energy_gain);
      region.materials = clamp_low_zero(region.materials + materials_gain);
    }
  }
}

void WorldState::apply_stability_day() noexcept {
  for (const auto& country : countries_) {
    const bool broke = country.treasury == 0.0;
    const double debt_ratio =
        debt_ratio_of(country.debt, national_gdp_of(regions_, country.id));
    // Debt unsettles people when lenders start charging for it (fiscal
    // stress), not by its size alone: unrest scales with the risk premium,
    // which is 0 below the safe debt ratio (macro.hpp).
    const double premium =
        country_premium(country, debt_ratio);
    double debt_unrest = EconomyParams::k_debt_unrest_rate * premium;
    if (debt_unrest > EconomyParams::k_debt_unrest_cap) {
      debt_unrest = EconomyParams::k_debt_unrest_cap;
    }
    // Stage 3: with the budget in GDP units an empty treasury just means the
    // deficit is borrowed, which is normal. It unsettles people in
    // proportion to fiscal stress: the risk premium over its cap.
    double broke_raise = EconomyParams::k_placeholder_broke_unrest_raise;
    if (country.macro.fiscal_calibrated()) {
      broke_raise *= premium / MacroParams::k_risk_premium_cap;
    }
    for (auto& region : regions_) {
      if (region.country != country.id) {
        continue;
      }
      if (broke) {
        const double before = region.unrest;
        region.unrest = clamp01(region.unrest + broke_raise);
        note_unrest(region, UnrestCause::FiscalStress, before);
      }
      // Calibrated countries recover toward baseline even with an empty
      // treasury: the empty treasury is only unsettling through the premium
      // (raised above). Without this, a country stuck at zero cash could
      // never calm down, and its unrest would feed back into output and
      // unemployment with no way out. Uncalibrated countries keep the
      // original rule: no recovery while broke.
      if (!broke || country.macro.fiscal_calibrated()) {
        const double baseline = clamp01(region.baseline_unrest);
        const double delta = baseline - region.unrest;
        // Flat step near the baseline, proportional pull far from it, so a
        // chronic pressure settles at baseline + pressure / rate instead of
        // climbing until the region rebels (balance D-008).
        const double proportional =
            EconomyParams::k_unrest_recover_rate * (delta < 0.0 ? -delta : delta);
        const double step =
            proportional > EconomyParams::k_placeholder_stable_unrest_recover
                ? proportional
                : EconomyParams::k_placeholder_stable_unrest_recover;
        const double before = region.unrest;
        if (delta > 0.0) {
          region.unrest = clamp01(region.unrest + (delta < step ? delta : step));
        } else if (delta < 0.0 && !region.rebelling) {
          // Rebelling regions do not drift unrest downward.
          const double down = -delta;
          region.unrest = clamp01(region.unrest - (down < step ? down : step));
        }
        note_unrest(region, UnrestCause::Recovery, before);
      }
      if (debt_unrest > 0.0) {
        const double before = region.unrest;
        region.unrest = clamp01(region.unrest + debt_unrest);
        note_unrest(region, UnrestCause::FiscalStress, before);
      }
      // Stage 2: conditions the region already had at calibration are its
      // normal. Offset their threshold pushes while they persist.
      if (region.chronic_unrest > 0.0) {
        const double now = chronic_pressure(region, country);
        const double before = region.unrest;
        region.unrest =
            clamp01(region.unrest - (now < region.chronic_unrest ? now : region.chronic_unrest));
        note_unrest(region, UnrestCause::LongStanding, before);
      }
    }
  }
}

void WorldState::apply_unemployment_day() noexcept {
  const std::size_t n = countries_.size();
  std::vector<char> at_war_flag(n, 0);
  std::vector<char> rebelling_flag(n, 0);
  for (std::size_t i = 0; i < n; ++i) {
    for (std::size_t j = i + 1; j < n; ++j) {
      if (at_war(countries_[i].id, countries_[j].id)) {
        at_war_flag[i] = 1;
        at_war_flag[j] = 1;
      }
    }
  }
  for (const auto& region : regions_) {
    if (!region.rebelling) {
      continue;
    }
    for (std::size_t i = 0; i < n; ++i) {
      if (countries_[i].id == region.country) {
        rebelling_flag[i] = 1;
        break;
      }
    }
  }

  for (auto& region : regions_) {
    const double unrest = clamp01(region.unrest);
    // Natural rate (calibrated from the real starting figure) minus Okun's
    // β·output gap. Unrest above the region's normal level adds joblessness.
    const CountryState* macro_owner = find_country(region.country);
    double natural = EconomyParams::k_default_unemployment;
    double okun = 0.0;
    double unrest_above = unrest;
    if (macro_owner != nullptr && macro_owner->macro.calibrated()) {
      natural = macro_owner->macro.natural_unemployment;
      okun = -MacroParams::k_okun * macro_owner->macro.output_gap;
      unrest_above = unrest - clamp01(region.baseline_unrest);
      if (unrest_above < 0.0) {
        unrest_above = 0.0;
      }
    }
    double target = natural + okun +
                    EconomyParams::k_unemployment_unrest_weight * unrest_above;

    double gdp_pressure =
        EconomyParams::k_unemployment_gdp_drop_weight * clamp_low_zero(region.gdp_drop);
    if (gdp_pressure > EconomyParams::k_unemployment_gdp_drop_cap) {
      gdp_pressure = EconomyParams::k_unemployment_gdp_drop_cap;
    }
    // Calibrated countries get the output → jobs link from Okun's law on the
    // gap; a one-day GDP drop would count it twice.
    if (macro_owner == nullptr || !macro_owner->macro.calibrated()) {
      target += gdp_pressure;
    }
    target += EconomyParams::k_unemployment_shortage_weight *
              (1.0 - resource_input_coverage(region));

    const CountryState* owner = find_country(region.country);
    std::size_t owner_index = n;
    for (std::size_t i = 0; i < n; ++i) {
      if (countries_[i].id == region.country) {
        owner_index = i;
        break;
      }
    }
    if (owner_index < n && at_war_flag[owner_index] != 0) {
      target += EconomyParams::k_unemployment_war_pressure;
    }
    if (owner_index < n && rebelling_flag[owner_index] != 0) {
      target += EconomyParams::k_unemployment_rebellion_pressure;
    }
    const double education = clamp01(region.education);
    const double education_above = education - EconomyParams::k_default_education;
    // Stage 2: education still drifts toward a placeholder target in its own
    // system, so a calibrated country does not take this relief yet (same
    // rule as the GDP level channel; ECONOMY_PLAN stage 7).
    const bool calibrated_owner = macro_owner != nullptr && macro_owner->macro.calibrated();
    if (education_above > 0.0 && !calibrated_owner) {
      target -= EconomyParams::k_unemployment_education_relief * education_above;
    }
    if (owner != nullptr) {
      target -= EconomyParams::k_unemployment_investment_relief *
                clamp01(owner->infrastructure_investment);
      const double spend_above =
          clamp01(owner->spending_level) - EconomyParams::k_default_spending_level;
      if (spend_above > 0.0) {
        target -= EconomyParams::k_unemployment_spending_relief * spend_above;
      }
    }
    if (macro_owner != nullptr && macro_owner->macro.calibrated()) {
      // Stage 2: the region's real starting rate is an equilibrium. Level
      // terms (education relief, shortages, ...) then act only through
      // their change since calibration.
      if (!region.unemployment_offset_set) {
        region.unemployment_offset = clamp01(region.unemployment) - target;
        region.unemployment_offset_set = true;
      }
      target += region.unemployment_offset;
    }
    target = clamp01(target);

    double unemployment = clamp01(region.unemployment);
    const double step = EconomyParams::k_unemployment_adjust_step;
    const double delta = target - unemployment;
    if (delta > 0.0) {
      unemployment = clamp01(unemployment + (delta < step ? delta : step));
    } else if (delta < 0.0) {
      const double down = -delta;
      unemployment = clamp01(unemployment - (down < step ? down : step));
    }
    region.unemployment = unemployment;

    // Joblessness above the natural rate is what people feel as a crisis.
    const double above = unemployment - natural;
    if (above > 0.0) {
      const double before = region.unrest;
      region.unrest =
          clamp01(unrest + EconomyParams::k_unemployment_unrest_pressure * above);
      note_unrest(region, UnrestCause::Unemployment, before);
    }
  }
}

void WorldState::apply_education_day() noexcept {
  for (auto& region : regions_) {
    double spend = EconomyParams::k_default_spending_level;
    if (const auto* country = find_country(region.country)) {
      spend = clamp01(country->spending_level);
    }
    const double infra = clamp01(region.infrastructure);
    region.education = clamp01(
        region.education - EconomyParams::k_education_decay +
        EconomyParams::k_education_gain_rate * spend * (0.5 + infra));

    if (region.education < EconomyParams::k_education_low_threshold) {
      const double before = region.unrest;
      region.unrest = clamp01(region.unrest + EconomyParams::k_education_low_unrest);
      note_unrest(region, UnrestCause::Education, before);
    }
  }
}

void WorldState::apply_healthcare_day() noexcept {
  for (auto& region : regions_) {
    double spend = EconomyParams::k_default_spending_level;
    if (const auto* country = find_country(region.country)) {
      spend = clamp01(country->spending_level);
    }
    const double infra = clamp01(region.infrastructure);
    region.healthcare = clamp01(
        region.healthcare - EconomyParams::k_healthcare_decay +
        EconomyParams::k_healthcare_gain_rate * spend * (0.5 + infra));

    if (region.healthcare < EconomyParams::k_healthcare_low_threshold) {
      const double before = region.unrest;
      region.unrest = clamp01(region.unrest + EconomyParams::k_healthcare_low_unrest);
      note_unrest(region, UnrestCause::Healthcare, before);
    }
  }
}

void WorldState::apply_corruption_day() noexcept {
  for (auto& country : countries_) {
    const double spend = clamp01(country.spending_level);
    const double baseline = EconomyParams::k_default_spending_level;
    if (spend > baseline) {
      country.corruption = clamp01(
          country.corruption -
          EconomyParams::k_corruption_spend_rate * (spend - baseline));
    } else if (spend < baseline) {
      country.corruption = clamp01(
          country.corruption +
          EconomyParams::k_corruption_spend_rate * (baseline - spend));
    }

    const double push = corruption_unrest(country.corruption);
    if (push > 0.0) {
      for (auto& region : regions_) {
        if (region.country != country.id) {
          continue;
        }
        const double before = region.unrest;
        region.unrest = clamp01(region.unrest + push);
        note_unrest(region, UnrestCause::Corruption, before);
      }
    }
  }
}

void WorldState::apply_approval_day() noexcept {
  for (auto& country : countries_) {
    double unrest_sum = 0.0;
    std::size_t owned = 0;
    for (const auto& region : regions_) {
      if (region.country != country.id) {
        continue;
      }
      unrest_sum += clamp01(region.unrest);
      ++owned;
    }
    if (owned == 0) {
      continue;
    }

    const double avg_unrest = unrest_sum / static_cast<double>(owned);
    const double spend = clamp01(country.spending_level);
    const double debt_ratio =
        debt_ratio_of(country.debt, national_gdp_of(regions_, country.id));
    double fiscal = country.treasury == 0.0 ? EconomyParams::k_approval_broke_penalty : 0.0;
    if (fiscal > 0.0 && country.macro.fiscal_calibrated()) {
      // Stage 3: borrowing a deficit only costs approval under fiscal stress.
      fiscal *= country_premium(country, debt_ratio) /
                MacroParams::k_risk_premium_cap;
    }
    // Voters feel the debt through its service cost (interest / GDP), not
    // the stock itself: a large debt at a low rate costs little approval,
    // and a risk premium makes the same debt hurt more.
    // Calibrated countries: the real service cost (rate − expected inflation),
    // since inflation erodes the debt (stage 3).
    double service_rate = clamp01(country.interest_rate);
    if (country.macro.calibrated()) {
      service_rate -= country.macro.expected_inflation;
      if (service_rate < 0.0) {
        service_rate = 0.0;
      }
    }
    double debt_penalty = EconomyParams::k_approval_debt_weight * debt_ratio * service_rate;
    if (debt_penalty > EconomyParams::k_approval_debt_penalty_cap) {
      debt_penalty = EconomyParams::k_approval_debt_penalty_cap;
    }
    fiscal += debt_penalty;
    double excess_unemployment = 0.0;
    for (const auto& region : regions_) {
      if (region.country != country.id) {
        continue;
      }
      const double natural = country.macro.calibrated()
                                 ? country.macro.natural_unemployment
                                 : EconomyParams::k_default_unemployment;
      const double above = clamp01(region.unemployment) - natural;
      if (above > 0.0) {
        excess_unemployment += above;
      }
    }
    excess_unemployment /= static_cast<double>(owned);
    double unemployment_penalty =
        EconomyParams::k_approval_unemployment_weight * excess_unemployment;
    if (unemployment_penalty > EconomyParams::k_approval_unemployment_cap) {
      unemployment_penalty = EconomyParams::k_approval_unemployment_cap;
    }
    // Stage 3: calibrated countries feel inflation above what they expected.
    double approval_inflation_reference = EconomyParams::k_default_inflation;
    if (country.macro.calibrated() &&
        country.macro.expected_inflation > approval_inflation_reference) {
      approval_inflation_reference = country.macro.expected_inflation;
    }
    const double inflation_gap =
        clamp_inflation(country.inflation) - approval_inflation_reference;
    double inflation_penalty = 0.0;
    if (inflation_gap > 0.0) {
      inflation_penalty = EconomyParams::k_approval_inflation_weight * inflation_gap;
      if (inflation_penalty > EconomyParams::k_approval_inflation_cap) {
        inflation_penalty = EconomyParams::k_approval_inflation_cap;
      }
    }
    // Output per person against the reference economy. Region gdp is already
    // a per-person index (k_default_region_gdp is the reference; see the
    // roster SOURCES.md), so take its population-weighted mean rather than
    // dividing summed GDP by headcount again. Rebelling regions are already
    // out of national GDP; leave them out of the headcount too.
    double living = 0.0;
    double living_population = 0.0;
    double living_output = 0.0;
    for (const auto& region : regions_) {
      if (region.country != country.id || region.rebelling) {
        continue;
      }
      const double people = clamp_low_zero(region.population);
      living_population += people;
      living_output += clamp_low_zero(region.gdp) * people;
    }
    if (living_population > 0.0) {
      // Stage 3: calibrated countries judge living standards against their
      // own start (growth pleases, decline hurts), not the world average,
      // which would fix poorer countries' approval low forever.
      const double reference =
          country.macro.calibrated() && country.macro.start_output_per_person > 0.0
              ? country.macro.start_output_per_person * EconomyParams::k_default_region_gdp
              : EconomyParams::k_default_region_gdp;
      const double ratio = (living_output / living_population) / reference;
      living = EconomyParams::k_approval_living_weight * (ratio - 1.0);
      const double cap = EconomyParams::k_approval_living_cap;
      if (living > cap) {
        living = cap;
      } else if (living < -cap) {
        living = -cap;
      }
    }
    const double target = clamp01(
        EconomyParams::k_default_approval -
        EconomyParams::k_approval_unrest_weight * avg_unrest +
        EconomyParams::k_approval_spend_weight *
            (spend - EconomyParams::k_default_spending_level) -
        fiscal - unemployment_penalty - inflation_penalty + living);

    double approval = clamp01(country.approval);
    const double step = EconomyParams::k_approval_adjust_step;
    const double delta = target - approval;
    if (delta > 0.0) {
      approval = clamp01(approval + (delta < step ? delta : step));
    } else if (delta < 0.0) {
      const double down = -delta;
      approval = clamp01(approval - (down < step ? down : step));
    }
    country.approval = approval;

    if (country.approval < EconomyParams::k_approval_low_threshold) {
      for (auto& region : regions_) {
        if (region.country != country.id) {
          continue;
        }
        const double before = region.unrest;
        region.unrest =
            clamp01(region.unrest + EconomyParams::k_approval_low_unrest);
        note_unrest(region, UnrestCause::Approval, before);
      }
    }
  }
}

void WorldState::apply_inflation_day() noexcept {
  for (auto& country : countries_) {
    const double spend = clamp01(country.spending_level);
    // Expectations-augmented Phillips curve (macro.hpp): expected inflation
    // plus κ·output gap, plus supply shocks (domestic prices) and the fiscal
    // demand impulse. Debt no longer raises inflation directly; it works
    // through the risk premium on the interest rate.
    const bool calibrated = country.macro.calibrated();
    const double expected =
        calibrated ? country.macro.expected_inflation : EconomyParams::k_default_inflation;
    const double gap_term =
        calibrated ? MacroParams::k_phillips_slope * country.macro.output_gap : 0.0;
    const double spend_above = spend - EconomyParams::k_default_spending_level;
    const double spend_term =
        EconomyParams::k_inflation_spend_weight * (spend_above > 0.0 ? spend_above : 0.0);
    const double price_index = (country.domestic_food_price + country.domestic_energy_price +
                                country.domestic_materials_price) /
                               3.0;
    const double price_gap = price_index - 1.0;
    const double price_term =
        price_gap > 0.0 ? EconomyParams::k_inflation_price_weight * price_gap : 0.0;
    // Stage 5: import prices from the real exchange rate (external.hpp).
    const double import_term =
        calibrated && country.external.active() ? country.external_explain.import_inflation
                                                : 0.0;
    // Stage 6a: prices stay higher while imported inputs are missing.
    const double scarcity_term =
        calibrated && country.industry.active() ? country.industry_explain.scarcity_inflation
                                                : 0.0;
    const double target = clamp_inflation(expected + gap_term + spend_term + price_term +
                                          import_term + scarcity_term);
    country.macro_explain.phillips_import = import_term;
    country.macro_explain.phillips_scarcity = scarcity_term;
    country.macro_explain.phillips_expected = expected;
    country.macro_explain.phillips_gap = gap_term;
    country.macro_explain.phillips_supply = price_term;
    country.macro_explain.phillips_fiscal = spend_term;
    country.macro_explain.inflation_target = target;

    double inflation = clamp_inflation(country.inflation);
    const double step = EconomyParams::k_inflation_adjust_step;
    const double delta = target - inflation;
    if (delta > 0.0) {
      inflation = clamp_inflation(inflation + (delta < step ? delta : step));
    } else if (delta < 0.0) {
      const double down = -delta;
      inflation = clamp_inflation(inflation - (down < step ? down : step));
    }
    country.inflation = inflation;

    if (country.inflation > EconomyParams::k_inflation_high_threshold) {
      for (auto& region : regions_) {
        if (region.country != country.id) {
          continue;
        }
        const double before = region.unrest;
        region.unrest =
            clamp01(region.unrest + EconomyParams::k_inflation_high_unrest);
        note_unrest(region, UnrestCause::Inflation, before);
      }
    }
  }
}

void WorldState::apply_interest_rate_day() noexcept {
  for (auto& country : countries_) {
    // Taylor rule for the policy rate plus a sovereign risk premium once
    // debt / GDP passes the safe ratio (macro.hpp).
    const double debt_ratio =
        debt_ratio_of(country.debt, national_gdp_of(regions_, country.id));
    const double premium =
        country_premium(country, debt_ratio);
    const double policy = macro_policy_rate(country);
    const double target = clamp01(policy + premium);
    country.macro_explain.risk_premium = premium;
    country.macro_explain.debt_ratio = debt_ratio;

    double rate = clamp01(country.interest_rate);
    const double step = EconomyParams::k_interest_rate_adjust_step;
    const double delta = target - rate;
    if (delta > 0.0) {
      rate = clamp01(rate + (delta < step ? delta : step));
    } else if (delta < 0.0) {
      const double down = -delta;
      rate = clamp01(rate - (down < step ? down : step));
    }
    country.interest_rate = rate;
    // Debt interest is charged once in apply_economy_day (paid from treasury).
  }
}

void WorldState::apply_crime_day() noexcept {
  for (auto& region : regions_) {
    const double unemployment = clamp01(region.unemployment);
    const double target = clamp01(EconomyParams::k_crime_base +
                                  EconomyParams::k_crime_unemployment_weight * unemployment);

    double crime = clamp01(region.crime);
    const double step = EconomyParams::k_crime_adjust_step;
    const double delta = target - crime;
    if (delta > 0.0) {
      crime = clamp01(crime + (delta < step ? delta : step));
    } else if (delta < 0.0) {
      const double down = -delta;
      crime = clamp01(crime - (down < step ? down : step));
    }
    region.crime = crime;

    if (region.crime > EconomyParams::k_crime_high_threshold) {
      const double before = region.unrest;
      region.unrest = clamp01(region.unrest + EconomyParams::k_crime_high_unrest);
      note_unrest(region, UnrestCause::Crime, before);
    }
  }
}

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
  }

  std::vector<double> national_gdp(countries_.size(), 0.0);
  for (std::size_t i = 0; i < countries_.size(); ++i) {
    national_gdp[i] = national_gdp_of(regions_, countries_[i].id);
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
      spend = clamp01(owner->spending_level);
      debt = clamp_low_zero(owner->debt);
      program = (clamp01(owner->infrastructure_investment) +
                 clamp01(owner->education_investment) +
                 clamp01(owner->healthcare_investment) +
                 clamp01(owner->research_spending) +
                 clamp01(owner->agriculture_spending)) /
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
    const double d_program = base * EconomyParams::k_gdp_program_rate * program;
    const SectorMix mix = sector_mix(region, owner);
    const double d_sector =
        base * EconomyParams::k_gdp_sector_rate * (mix.spend_index - 1.0);

    double d_trend = 0.0;
    if (owner != nullptr) {
      const double investment = (clamp01(owner->research_spending) +
                                 clamp01(owner->education_investment) +
                                 clamp01(owner->infrastructure_investment)) /
                                3.0;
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

    double next = base + d_infra + d_edu + d_edu_gap + d_unemp + d_unrest + d_unrest_gap +
                  d_infl + d_corrupt + d_health + d_crime + d_tax + d_spend + d_debt +
                  d_program + d_sector + d_trend + d_potential + d_close + d_employ +
                  d_external + d_supply;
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
    }
  }
}

std::size_t WorldState::seed_external_sector(const std::vector<data::StatRow>& rows) {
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
  return active;
}

void WorldState::apply_industry_day() noexcept {
  const std::size_t n = countries_.size();
  const double dt = 1.0 / IndustryParams::k_days_per_year;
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
        }
      }
      e.blocked = weight > 0.0 ? blocked / weight : 0.0;
      if (!s.blocked_set) {
        // Trade the country already could not do at the start is priced in.
        s.blocked0 = e.blocked;
        s.blocked_set = true;
      }
      e.shock = std::max(0.0, e.blocked - s.blocked0);
      e.missing = (1.0 - IndustryParams::k_immediate_diversion) *
                  std::max(0.0, e.shock - s.adapted);
      s.adapted = adapt(s.adapted, e.shock, dt);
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
    const double national = national_gdp_of(regions_, country.id);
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

void WorldState::append_country_preserving_relations(CountryState country) {
  const std::size_t old_n = countries_.size();
  countries_.push_back(std::move(country));
  const std::size_t n = countries_.size();
  const std::size_t new_pairs = n < 2 ? 0 : (n * (n - 1)) / 2;
  std::vector<double> new_relations(new_pairs, EconomyParams::k_default_relation);
  std::vector<double> new_stances(n * n, EconomyParams::k_default_stance);
  std::vector<char> new_alliances(new_pairs, 0);
  std::vector<char> new_sanctions(n * n, 0);
  std::vector<char> new_wars(new_pairs, 0);
  for (std::size_t i = 0; i < old_n; ++i) {
    for (std::size_t j = i + 1; j < old_n; ++j) {
      const std::size_t old_idx = pair_index(i, j, old_n);
      const std::size_t new_idx = pair_index(i, j, n);
      if (old_idx < relations_.size() && new_idx < new_relations.size()) {
        new_relations[new_idx] = relations_[old_idx];
      }
      if (old_idx < alliances_.size() && new_idx < new_alliances.size()) {
        new_alliances[new_idx] = alliances_[old_idx];
      }
      if (old_idx < wars_.size() && new_idx < new_wars.size()) {
        new_wars[new_idx] = wars_[old_idx];
      }
    }
  }
  if (stances_.size() == old_n * old_n) {
    for (std::size_t from = 0; from < old_n; ++from) {
      for (std::size_t toward = 0; toward < old_n; ++toward) {
        if (from == toward) {
          continue;
        }
        new_stances[from * n + toward] = stances_[from * old_n + toward];
      }
    }
  }
  if (sanctions_.size() == old_n * old_n) {
    for (std::size_t from = 0; from < old_n; ++from) {
      for (std::size_t toward = 0; toward < old_n; ++toward) {
        if (from == toward) {
          continue;
        }
        new_sanctions[from * n + toward] = sanctions_[from * old_n + toward];
      }
    }
  }
  relations_ = std::move(new_relations);
  stances_ = std::move(new_stances);
  alliances_ = std::move(new_alliances);
  sanctions_ = std::move(new_sanctions);
  wars_ = std::move(new_wars);
}

std::string WorldState::make_breakaway_country_id(const RegionState& region) const {
  std::string id = "s_";
  id += region.id;
  if (find_country(id) == nullptr) {
    return id;
  }
  // Extremely unlikely collision: append a deterministic numeric suffix.
  for (std::uint32_t n = 2;; ++n) {
    const std::string candidate = id + "_" + std::to_string(n);
    if (find_country(candidate) == nullptr) {
      return candidate;
    }
  }
}

std::string WorldState::make_breakaway_iso2() const {
  // Prefer X0–X9, Y0–Y9, Z0–Z9 — not used by ISO alpha-2 in the roster.
  static constexpr char letters[] = {'X', 'Y', 'Z'};
  for (char letter : letters) {
    for (char digit = '0'; digit <= '9'; ++digit) {
      const std::string iso2{letter, digit};
      bool used = false;
      for (const auto& c : countries_) {
        if (c.iso2 == iso2) {
          used = true;
          break;
        }
      }
      if (!used) {
        return iso2;
      }
    }
  }
  // Fallback if somehow exhausted: grow longer codes (still deterministic).
  for (std::uint32_t n = 0;; ++n) {
    const std::string iso2 = "X" + std::to_string(n);
    bool used = false;
    for (const auto& c : countries_) {
      if (c.iso2 == iso2) {
        used = true;
        break;
      }
    }
    if (!used) {
      return iso2;
    }
  }
}

void WorldState::secede_region_at(std::size_t region_index) {
  if (region_index >= regions_.size()) {
    return;
  }
  auto& region = regions_[region_index];
  const std::string parent_id = region.country;
  auto* parent = find_country(parent_id);
  if (parent == nullptr) {
    return;
  }

  double parent_gdp_sum = 0.0;
  std::size_t owned = 0;
  for (const auto& r : regions_) {
    if (r.country != parent_id) {
      continue;
    }
    ++owned;
    parent_gdp_sum += clamp_low_zero(r.gdp);
  }
  double share = 0.0;
  if (parent_gdp_sum > 0.0) {
    share = clamp_low_zero(region.gdp) / parent_gdp_sum;
  } else if (owned > 0) {
    share = 1.0 / static_cast<double>(owned);
  }
  if (share > 1.0) {
    share = 1.0;
  }

  const double move_treasury = parent->treasury * share;
  const double move_debt = parent->debt * share;
  const double move_army = clamp_low_zero(parent->army_strength) * share;
  parent->treasury = clamp_low_zero(parent->treasury - move_treasury);
  parent->debt = clamp_low_zero(parent->debt - move_debt);
  parent->army_strength = clamp_low_zero(parent->army_strength - move_army);

  CountryState brk;
  brk.id = make_breakaway_country_id(region);
  brk.name = region.name + " Free State";
  brk.iso2 = make_breakaway_iso2();
  brk.capital_region = region.id;
  brk.treasury = move_treasury;
  brk.debt = move_debt;
  // Army is the GDP share plus the region's own rebel force — do not also
  // grant the default starting army.
  brk.army_strength = move_army + clamp_low_zero(region.rebel_strength);
  region.rebel_strength = 0.0;
  brk.readiness = parent->readiness;
  brk.seceded_from = parent_id;
  // Spending / tax use CountryState defaults (placeholder).
  append_country_preserving_relations(std::move(brk));

  region.country = countries_.back().id;
  region.rebelling = false;
  region.rebelling_days = 0;
  region.high_unrest_days = 0;

  set_relation(parent_id, countries_.back().id,
               EconomyParams::k_relation_hostile_threshold);
}

std::string_view unrest_cause_name(UnrestCause cause) noexcept {
  switch (cause) {
  case UnrestCause::Noise:
    return "Day-to-day noise";
  case UnrestCause::Tax:
    return "Tax";
  case UnrestCause::PublicSpending:
    return "Public spending";
  case UnrestCause::StabilitySpending:
    return "Stability programme";
  case UnrestCause::Policing:
    return "Policing";
  case UnrestCause::Military:
    return "Military strength";
  case UnrestCause::FiscalStress:
    return "Debt and fiscal stress";
  case UnrestCause::Recovery:
    return "Settling toward normal";
  case UnrestCause::LongStanding:
    return "Long-standing conditions";
  case UnrestCause::Unemployment:
    return "Unemployment";
  case UnrestCause::Education:
    return "Low education";
  case UnrestCause::Healthcare:
    return "Low healthcare";
  case UnrestCause::Corruption:
    return "Corruption";
  case UnrestCause::Approval:
    return "Low approval";
  case UnrestCause::Inflation:
    return "High inflation";
  case UnrestCause::Crime:
    return "Crime";
  case UnrestCause::FoodShortage:
    return "Food shortage";
  case UnrestCause::Spread:
    return "Unrest in other regions";
  case UnrestCause::GovernmentChange:
    return "Change of government";
  case UnrestCause::Count:
    break;
  }
  return "Other";
}

std::string_view unrest_stage_name(UnrestStage stage) noexcept {
  switch (stage) {
  case UnrestStage::Calm:
    return "calm";
  case UnrestStage::Grumbling:
    return "grumbling";
  case UnrestStage::Protests:
    return "protests";
  case UnrestStage::StrikesRiots:
    return "strikes and riots";
  case UnrestStage::Insurgency:
    return "insurgency";
  case UnrestStage::CivilWar:
    return "civil war";
  }
  return "calm";
}

UnrestStage unrest_stage(const RegionState& region) noexcept {
  if (region.rebelling) {
    return region.rebelling_days >= EconomyParams::k_civil_war_rebelling_days
               ? UnrestStage::CivilWar
               : UnrestStage::Insurgency;
  }
  const double unrest = clamp01(region.unrest);
  if (unrest >= EconomyParams::k_rebellion_unrest_threshold) {
    return UnrestStage::StrikesRiots;
  }
  if (unrest >= EconomyParams::k_protest_unrest_threshold) {
    return UnrestStage::Protests;
  }
  if (unrest >= EconomyParams::k_grumbling_unrest_threshold) {
    return UnrestStage::Grumbling;
  }
  return UnrestStage::Calm;
}

void WorldState::apply_rebellion_day() noexcept {
  for (auto& region : regions_) {
    const double unrest = clamp01(region.unrest);
    const bool was_rebelling = region.rebelling;
    if (unrest >= EconomyParams::k_rebellion_unrest_threshold) {
      ++region.high_unrest_days;
    } else {
      region.high_unrest_days = 0;
    }
    if (region.high_unrest_days >= EconomyParams::k_rebellion_days_required) {
      region.rebelling = true;
    }
    if (unrest < EconomyParams::k_rebellion_end_unrest) {
      region.rebelling = false;
      region.rebelling_days = 0;
      // The rebellion is over: whatever is left of its force disbands.
      region.rebel_strength = 0.0;
    } else if (region.rebelling) {
      ++region.rebelling_days;
    }
    if (region.rebelling && !was_rebelling) {
      // The region's share of the army goes over to the rebels.
      if (CountryState* owner = find_country(region.country)) {
        double people = 0.0;
        std::size_t owned = 0;
        for (const auto& r : regions_) {
          if (r.country == region.country) {
            people += clamp_low_zero(r.population);
            ++owned;
          }
        }
        const double share =
            people > 0.0 ? clamp_low_zero(region.population) / people
                         : (owned > 0 ? 1.0 / static_cast<double>(owned) : 0.0);
        const double defect = clamp_low_zero(owner->army_strength) *
                              EconomyParams::k_rebel_army_share * (share > 1.0 ? 1.0 : share);
        owner->army_strength = clamp_low_zero(owner->army_strength - defect);
        region.rebel_strength += defect;
      }
    }
  }

  // Today's stage of every region, read once after the flags update so the
  // spread below cannot move a region into a new stage on the same day.
  std::vector<UnrestStage> stages(regions_.size(), UnrestStage::Calm);
  for (std::size_t i = 0; i < regions_.size(); ++i) {
    stages[i] = unrest_stage(regions_[i]);
  }

  // Rebellion effects scale with the share of the owner's population that is
  // rebelling, not with how many regions the map happens to split it into.
  // Equal shares by region count when the country has no population. The
  // protest, strike/riot and civil-war stages use their own shares the same
  // way; a region counts in exactly one of protests / strikes-riots, and in
  // civil war it also counts as rebelling.
  for (auto& country : countries_) {
    double population = 0.0;
    double rebel_population = 0.0;
    double protest_population = 0.0;
    double riot_population = 0.0;
    double civil_war_population = 0.0;
    std::size_t owned = 0;
    std::size_t rebelling = 0;
    std::size_t protesting = 0;
    std::size_t rioting = 0;
    std::size_t civil_war = 0;
    for (std::size_t i = 0; i < regions_.size(); ++i) {
      const auto& region = regions_[i];
      if (region.country != country.id) {
        continue;
      }
      ++owned;
      const double people = clamp_low_zero(region.population);
      population += people;
      if (region.rebelling) {
        ++rebelling;
        rebel_population += people;
      }
      switch (stages[i]) {
      case UnrestStage::Protests:
        ++protesting;
        protest_population += people;
        break;
      case UnrestStage::StrikesRiots:
        ++rioting;
        riot_population += people;
        break;
      case UnrestStage::CivilWar:
        ++civil_war;
        civil_war_population += people;
        break;
      default:
        break;
      }
    }
    const auto share_of = [&](double people, std::size_t count) {
      if (population > 0.0) {
        return people / population;
      }
      if (owned > 0) {
        return static_cast<double>(count) / static_cast<double>(owned);
      }
      return 0.0;
    };
    const double share = share_of(rebel_population, rebelling);
    const double protest_share = share_of(protest_population, protesting);
    const double riot_share = share_of(riot_population, rioting);
    const double civil_war_share = share_of(civil_war_population, civil_war);

    // Same-country spread to every owned region that is not itself the
    // source; a source region does not spread onto itself, so it only takes
    // the other sources' share (deterministic; no cross-country effect).
    // Rebels spread; rioters and civil war add their own smaller/extra push.
    if (rebelling > 0 || rioting > 0) {
      for (std::size_t i = 0; i < regions_.size(); ++i) {
        auto& region = regions_[i];
        if (region.country != country.id) {
          continue;
        }
        const double own = population > 0.0
                               ? clamp_low_zero(region.population) / population
                               : 1.0 / static_cast<double>(owned);
        double rebel_part = share - (region.rebelling ? own : 0.0);
        double riot_part =
            riot_share - (stages[i] == UnrestStage::StrikesRiots ? own : 0.0);
        double civil_part =
            civil_war_share - (stages[i] == UnrestStage::CivilWar ? own : 0.0);
        double add = 0.0;
        if (rebel_part > 0.0) {
          add += EconomyParams::k_rebellion_spread_unrest_share * rebel_part;
        }
        if (riot_part > 0.0) {
          add += EconomyParams::k_riot_spread_unrest_share * riot_part;
        }
        if (civil_part > 0.0) {
          add += EconomyParams::k_civil_war_spread_unrest_share * civil_part;
        }
        if (add > 0.0) {
          const double before = region.unrest;
          region.unrest = clamp01(region.unrest + add);
          note_unrest(region, UnrestCause::Spread, before);
        }
      }
    }

    // Strikes and riots stop part of the region's output each day.
    if (rioting > 0) {
      for (std::size_t i = 0; i < regions_.size(); ++i) {
        if (regions_[i].country == country.id && stages[i] == UnrestStage::StrikesRiots) {
          regions_[i].gdp =
              clamp_low_zero(regions_[i].gdp * (1.0 - EconomyParams::k_riot_gdp_loss_rate));
        }
      }
    }

    // Approval hit + army tied down (before same-day secession). Civil war
    // ties down extra army on top of insurgency.
    const double tied = EconomyParams::k_rebellion_army_tie_down_share * share +
                        EconomyParams::k_civil_war_army_tie_down_share * civil_war_share;
    country.last_army_tied_down = tied;
    if (tied > 0.0) {
      country.army_strength = clamp_low_zero(country.army_strength - tied);
    }
    const double penalty = EconomyParams::k_rebellion_approval_penalty_share * share +
                           EconomyParams::k_protest_approval_penalty_share * protest_share +
                           EconomyParams::k_riot_approval_penalty_share * riot_share;
    if (penalty > 0.0) {
      country.approval = clamp01(country.approval - penalty);
    }
  }

  // Secession after sustained rebellion (deterministic region order). Collect
  // indices first so newly appended countries do not shift the scan.
  std::vector<std::size_t> seceding;
  for (std::size_t i = 0; i < regions_.size(); ++i) {
    if (regions_[i].rebelling &&
        regions_[i].rebelling_days >=
            EconomyParams::k_secession_rebelling_days_required) {
      seceding.push_back(i);
    }
  }
  // Regions of one parent that secede on the same day form one breakaway
  // state, founded by the most populous of them (tie: lower index). With real
  // first-level regions a collapsing country otherwise splits into dozens of
  // one-province states.
  std::vector<std::string> parents;
  for (const std::size_t idx : seceding) {
    const auto& c = regions_[idx].country;
    if (std::find(parents.begin(), parents.end(), c) == parents.end()) {
      parents.push_back(c);
    }
  }
  for (const auto& parent_id : parents) {
    std::vector<std::size_t> group;
    for (const std::size_t idx : seceding) {
      if (regions_[idx].country == parent_id) {
        group.push_back(idx);
      }
    }
    // A country cannot secede from itself (D-012): when every region it still
    // owns is ready to secede, there is no parent left to break away from.
    // Before this, the last regions of a collapsed country formed a new
    // country, which then did the same, over and over (Venezuela's 25 regions
    // became 85 countries in three years). Such a country in full rebellion
    // gets a change of government instead of dissolving (gameplay call): the
    // new government takes a default approval mandate and the revolt ends.
    // Approval and the rebellion flags are the only state this touches, so
    // save format and daily work are unchanged.
    std::size_t owned = 0;
    for (const auto& r : regions_) {
      if (r.country == parent_id) {
        ++owned;
      }
    }
    if (group.size() >= owned) {
      CountryState* ruler = find_country(parent_id);
      if (ruler != nullptr) {
        ruler->approval = EconomyParams::k_default_approval;
      }
      for (auto& r : regions_) {
        if (r.country != parent_id) {
          continue;
        }
        // The rebels are the new government: their force rejoins the army.
        if (ruler != nullptr) {
          ruler->army_strength += clamp_low_zero(r.rebel_strength);
        }
        r.rebel_strength = 0.0;
        r.rebelling = false;
        r.rebelling_days = 0;
        r.high_unrest_days = 0;
        if (r.unrest > EconomyParams::k_rebellion_end_unrest) {
          const double before = r.unrest;
          r.unrest = EconomyParams::k_rebellion_end_unrest;
          note_unrest(r, UnrestCause::GovernmentChange, before);
        }
      }
      continue;
    }
    std::stable_sort(group.begin(), group.end(), [&](std::size_t a, std::size_t b) {
      return regions_[a].population > regions_[b].population;
    });
    std::string breakaway_id;
    for (const std::size_t idx : group) {
      // Re-check: guard if unrest ended somehow.
      if (!(regions_[idx].rebelling &&
            regions_[idx].rebelling_days >=
                EconomyParams::k_secession_rebelling_days_required)) {
        continue;
      }
      if (breakaway_id.empty()) {
        secede_region_at(idx);
        breakaway_id = regions_[idx].country;
      } else {
        join_breakaway_at(idx, breakaway_id);
      }
    }
  }
}

void WorldState::join_breakaway_at(std::size_t region_index,
                                   const std::string& breakaway_id) {
  if (region_index >= regions_.size()) {
    return;
  }
  auto& region = regions_[region_index];
  auto* parent = find_country(region.country);
  auto* breakaway = find_country(breakaway_id);
  if (parent == nullptr || breakaway == nullptr || parent == breakaway) {
    return;
  }
  double parent_gdp_sum = 0.0;
  std::size_t owned = 0;
  for (const auto& r : regions_) {
    if (r.country != region.country) {
      continue;
    }
    ++owned;
    parent_gdp_sum += clamp_low_zero(r.gdp);
  }
  double share = 0.0;
  if (parent_gdp_sum > 0.0) {
    share = clamp_low_zero(region.gdp) / parent_gdp_sum;
  } else if (owned > 0) {
    share = 1.0 / static_cast<double>(owned);
  }
  if (share > 1.0) {
    share = 1.0;
  }
  const double move_treasury = parent->treasury * share;
  const double move_debt = parent->debt * share;
  const double move_army = clamp_low_zero(parent->army_strength) * share;
  parent->treasury = clamp_low_zero(parent->treasury - move_treasury);
  parent->debt = clamp_low_zero(parent->debt - move_debt);
  parent->army_strength = clamp_low_zero(parent->army_strength - move_army);
  breakaway->treasury += move_treasury;
  breakaway->debt += move_debt;
  breakaway->army_strength += move_army + clamp_low_zero(region.rebel_strength);
  region.rebel_strength = 0.0;

  region.country = breakaway_id;
  region.rebelling = false;
  region.rebelling_days = 0;
  region.high_unrest_days = 0;
}

void WorldState::apply_population_day() noexcept {
  for (auto& region : regions_) {
    const double unrest = clamp01(region.unrest);
    double growth =
        region.population * EconomyParams::k_population_growth_rate * (1.0 - unrest);
    if (region.healthcare < EconomyParams::k_healthcare_low_threshold) {
      growth *= EconomyParams::k_healthcare_low_growth_factor;
    }
    region.population = clamp_low_zero(region.population + growth);
  }
}

void WorldState::apply_resources_day() noexcept {
  // 1) Differentiated regional production (non-rebelling), then consumption.
  for (auto& region : regions_) {
    const auto* country = find_country(region.country);
    const double agri =
        country != nullptr ? clamp01(country->agriculture_spending) : 0.0;
    const double energy_spend =
        country != nullptr ? clamp01(country->energy_spending) : 0.0;
    const double materials_spend =
        country != nullptr ? clamp01(country->materials_spending) : 0.0;
    const double research_level =
        country != nullptr ? clamp_low_zero(country->research_level) : 0.0;

    const double food_use =
        region.population * EconomyParams::k_food_consumption_per_population;
    const double energy_use =
        region.population * EconomyParams::k_energy_consumption_per_population;
    const double materials_use =
        region.population * EconomyParams::k_materials_consumption_per_population;

    if (!region.rebelling) {
      const double infra = clamp01(region.infrastructure);
      const double prod_factor =
          (EconomyParams::k_placeholder_region_production > 0.0
               ? region.production / EconomyParams::k_placeholder_region_production
               : 0.0) *
          (0.5 + infra) *
          (1.0 + EconomyParams::k_research_production_factor * research_level);
      const double input_scale =
          1.0 - EconomyParams::k_shortage_output_cut * (1.0 - resource_input_coverage(region));
      const double food_out =
          food_use * prod_factor * input_scale *
          (1.0 + EconomyParams::k_resource_primary_boost * agri +
           EconomyParams::k_resource_secondary_boost * energy_spend +
           EconomyParams::k_resource_secondary_boost * materials_spend);
      const double energy_out =
          energy_use * prod_factor * input_scale *
          (1.0 + EconomyParams::k_resource_primary_boost * energy_spend +
           EconomyParams::k_resource_secondary_boost * agri +
           EconomyParams::k_resource_secondary_boost * materials_spend);
      const double materials_out =
          materials_use * prod_factor * input_scale *
          (1.0 + EconomyParams::k_resource_primary_boost * materials_spend +
           EconomyParams::k_resource_secondary_boost * agri +
           EconomyParams::k_resource_secondary_boost * energy_spend);
      region.food = clamp_low_zero(region.food + food_out);
      region.energy = clamp_low_zero(region.energy + energy_out);
      region.materials = clamp_low_zero(region.materials + materials_out);
    }

    region.food = clamp_low_zero(region.food - food_use);
    region.energy = clamp_low_zero(region.energy - energy_use);
    region.materials = clamp_low_zero(region.materials - materials_use);
  }

  // 2) Domestic sharing within each country (non-rebelling only).
  auto share_one = [this](double RegionState::*stock_member,
                          double (*use_of)(const RegionState&)) {
    for (const auto& country : countries_) {
      std::vector<std::size_t> idxs;
      idxs.reserve(regions_.size());
      for (std::size_t i = 0; i < regions_.size(); ++i) {
        if (regions_[i].country == country.id && !regions_[i].rebelling) {
          idxs.push_back(i);
        }
      }
      for (const std::size_t recv : idxs) {
        const double reserve =
            use_of(regions_[recv]) * EconomyParams::k_resource_shortage_coverage_days;
        double need = reserve - regions_[recv].*stock_member;
        if (need <= 0.0) {
          continue;
        }
        for (const std::size_t don : idxs) {
          if (don == recv) {
            continue;
          }
          const double don_reserve =
              use_of(regions_[don]) * EconomyParams::k_resource_shortage_coverage_days;
          const double surplus = regions_[don].*stock_member - don_reserve;
          if (surplus <= 0.0) {
            continue;
          }
          const double x = surplus < need ? surplus : need;
          regions_[don].*stock_member =
              clamp_low_zero(regions_[don].*stock_member - x);
          regions_[recv].*stock_member =
              clamp_low_zero(regions_[recv].*stock_member + x);
          need -= x;
          if (need <= 0.0) {
            break;
          }
        }
      }
    }
  };
  share_one(&RegionState::food, [](const RegionState& r) {
    return r.population * EconomyParams::k_food_consumption_per_population;
  });
  share_one(&RegionState::energy, [](const RegionState& r) {
    return r.population * EconomyParams::k_energy_consumption_per_population;
  });
  share_one(&RegionState::materials, [](const RegionState& r) {
    return r.population * EconomyParams::k_materials_consumption_per_population;
  });

  // 3) International trade for remaining shortages.
  apply_international_trade_day();

  // 4) Shortage / empty penalties after sharing + trade.
  for (auto& region : regions_) {
    const double food_use =
        region.population * EconomyParams::k_food_consumption_per_population;
    const double food_before = region.unrest;
    if (region.food == 0.0) {
      region.unrest = clamp01(region.unrest + EconomyParams::k_food_empty_unrest);
    } else {
      const double food_reserve =
          food_use * EconomyParams::k_resource_shortage_coverage_days;
      if (food_reserve > 0.0 && region.food < food_reserve) {
        const double severity = 1.0 - (region.food / food_reserve);
        region.unrest = clamp01(
            region.unrest + EconomyParams::k_food_shortage_unrest * severity);
      }
    }
    note_unrest(region, UnrestCause::FoodShortage, food_before);
  }
  apply_resource_gdp_penalties_day();
}

void WorldState::apply_relations_day() noexcept {
  const std::size_t n = countries_.size();
  const std::size_t pairs = n < 2 ? 0 : (n * (n - 1)) / 2;
  if (n < 2 || relations_.size() != pairs || stances_.size() != n * n ||
      alliances_.size() != pairs || sanctions_.size() != n * n ||
      wars_.size() != pairs) {
    rebuild_relations();
  }
  for (std::size_t i = 0; i < n; ++i) {
    for (std::size_t j = i + 1; j < n; ++j) {
      const double stance_ij = stances_[i * n + j];
      const double stance_ji = stances_[j * n + i];
      const bool pushed = stance_ij != 0.0 || stance_ji != 0.0;
      const double target =
          pushed ? 0.5 * (stance_ij + stance_ji) : EconomyParams::k_default_relation;
      const double step = pushed ? EconomyParams::k_relation_stance_step
                                 : EconomyParams::k_relation_decay_step;
      const std::size_t idx = pair_index(i, j, n);
      relations_[idx] = clamp11(move_toward(relations_[idx], target, step));

      const bool either_sanctions =
          sanctions_[i * n + j] != 0 || sanctions_[j * n + i] != 0;
      if (either_sanctions) {
        relations_[idx] = clamp11(relations_[idx] -
                                  EconomyParams::k_sanction_relation_step);
      }

      const bool wartime = wars_[idx] != 0;
      // Wartime relations cannot drift above the hostile threshold.
      if (wartime &&
          relations_[idx] > EconomyParams::k_relation_hostile_threshold) {
        relations_[idx] = EconomyParams::k_relation_hostile_threshold;
      }

      const bool stances_friendly =
          stance_ij >= EconomyParams::k_relation_friendly_threshold &&
          stance_ji >= EconomyParams::k_relation_friendly_threshold;
      const bool not_hostile =
          relations_[idx] > EconomyParams::k_relation_hostile_threshold;
      if (alliances_[idx] != 0) {
        if (!stances_friendly || !not_hostile || either_sanctions || wartime) {
          alliances_[idx] = 0;
        }
      } else if (stances_friendly && not_hostile && !either_sanctions &&
                 !wartime) {
        alliances_[idx] = 1;
      }
      // Improve toward the friendly level when below it (do not pull down).
      if (alliances_[idx] != 0 &&
          relations_[idx] < EconomyParams::k_alliance_relation_target) {
        relations_[idx] = clamp11(move_toward(
            relations_[idx], EconomyParams::k_alliance_relation_target,
            EconomyParams::k_alliance_relation_step));
      }
    }
  }
}

namespace {

[[nodiscard]] double trade_prod_cap(const RegionState& region, double research) noexcept {
  const double output =
      (EconomyParams::k_placeholder_region_production > 0.0
           ? clamp_low_zero(region.production) /
                 EconomyParams::k_placeholder_region_production
           : 0.0) *
      (0.5 + clamp01(region.infrastructure)) *
      (1.0 + EconomyParams::k_research_production_factor * clamp_low_zero(research));
  return output > 1.0 ? 1.0 : output;
}

} // namespace

double domestic_price_factor(double stock, double reserve) noexcept {
  if (!(reserve > 0.0)) {
    return 1.0;
  }
  const double held = stock > 0.0 ? stock : 0.0;
  const double coverage = held / reserve;
  if (coverage < 1.0) {
    return 1.0 + EconomyParams::k_domestic_shortage_price * (1.0 - coverage);
  }
  const double extra = coverage - 1.0;
  const double glut = extra / (1.0 + extra);
  return 1.0 - EconomyParams::k_domestic_surplus_ease * glut;
}

double trade_unit_price(double base_price, double consumption_per_population,
                        const RegionState& buyer, double buyer_stock, double buyer_research,
                        const RegionState& seller, double seller_stock, double seller_research,
                        double relation) noexcept {
  if (base_price <= 0.0) {
    return 0.0;
  }
  const double buyer_reserve = clamp_low_zero(buyer.population) * consumption_per_population *
                               EconomyParams::k_resource_shortage_coverage_days;
  double severity = 1.0;
  if (buyer_reserve > 0.0) {
    double gap = buyer_reserve - clamp_low_zero(buyer_stock);
    if (gap < 0.0) {
      gap = 0.0;
    }
    severity = gap / buyer_reserve;
    if (severity > 1.0) {
      severity = 1.0;
    }
  }
  const double buyer_prod = trade_prod_cap(buyer, buyer_research);
  const double buyer_factor =
      1.0 + EconomyParams::k_trade_shortage_premium * severity *
                (1.0 + EconomyParams::k_trade_import_dependence * (1.0 - buyer_prod));

  const double seller_reserve = clamp_low_zero(seller.population) * consumption_per_population *
                                EconomyParams::k_resource_shortage_coverage_days;
  double glut = 0.0;
  if (seller_reserve > 0.0) {
    const double surplus = clamp_low_zero(seller_stock) - seller_reserve;
    if (surplus > 0.0) {
      const double abundance = surplus / seller_reserve;
      glut = abundance / (1.0 + abundance);
    }
  } else if (seller_stock > 0.0) {
    glut = 1.0;
  }
  const double seller_prod = trade_prod_cap(seller, seller_research);
  const double seller_factor =
      1.0 / (1.0 + EconomyParams::k_trade_surplus_discount * glut *
                       (1.0 + EconomyParams::k_trade_export_ease * seller_prod));

  const double relation_factor =
      1.0 - EconomyParams::k_trade_relation_discount * relation;
  double factor = buyer_factor * seller_factor * relation_factor;
  if (factor < EconomyParams::k_trade_price_min_factor) {
    factor = EconomyParams::k_trade_price_min_factor;
  }
  if (factor > EconomyParams::k_trade_price_max_factor) {
    factor = EconomyParams::k_trade_price_max_factor;
  }
  return base_price * factor;
}

void WorldState::apply_international_trade_day() noexcept {
  for (auto& country : countries_) {
    country.last_trade_balance = 0.0;
    country.period.trade = 0.0;
    country.period.trade_borrowing = 0.0;
    country.last_food_exported = 0.0;
    country.last_food_imported = 0.0;
    country.last_energy_exported = 0.0;
    country.last_energy_imported = 0.0;
    country.last_materials_exported = 0.0;
    country.last_materials_imported = 0.0;
  }

  auto pay = [](CountryState& buyer, CountryState& seller, double payment) {
    if (payment <= 0.0) {
      return;
    }
    // Stage 3: once a country keeps its budget in GDP units, resource trade
    // is settled by its private sector, not its treasury. The trade still
    // shows in the external balance and in GDP (net exports, prices).
    buyer.last_trade_balance -= payment;
    seller.last_trade_balance += payment;
    if (!seller.macro.fiscal_calibrated()) {
      seller.treasury = clamp_low_zero(seller.treasury + payment);
      seller.period.trade += payment;
    }
    if (buyer.macro.fiscal_calibrated()) {
      return;
    }
    if (buyer.treasury >= payment) {
      buyer.treasury -= payment;
      buyer.period.trade -= payment;
    } else {
      const double unpaid = payment - buyer.treasury;
      buyer.period.trade -= buyer.treasury;
      buyer.period.trade_borrowing += unpaid;
      buyer.debt = clamp_low_zero(buyer.debt + unpaid);
      buyer.treasury = 0.0;
    }
  };

  auto trade_one = [this, &pay](double RegionState::*stock_member, double consumption,
                                double base_price, double CountryState::*exported_member,
                                double CountryState::*imported_member) {
    const auto use_of = [consumption](const RegionState& region) {
      return region.population * consumption;
    };
    for (std::size_t bi = 0; bi < countries_.size(); ++bi) {
      for (std::size_t ri = 0; ri < regions_.size(); ++ri) {
        if (regions_[ri].country != countries_[bi].id || regions_[ri].rebelling) {
          continue;
        }
        const double reserve =
            use_of(regions_[ri]) * EconomyParams::k_resource_shortage_coverage_days;
        double need = reserve - regions_[ri].*stock_member;
        if (need <= 0.0) {
          continue;
        }
        for (std::size_t si = 0; si < countries_.size(); ++si) {
          if (si == bi) {
            continue;
          }
          if (trade_blocked_between(bi, si)) {
            continue;
          }
          for (std::size_t di = 0; di < regions_.size(); ++di) {
            if (regions_[di].country != countries_[si].id ||
                regions_[di].rebelling) {
              continue;
            }
            const double don_reserve =
                use_of(regions_[di]) * EconomyParams::k_resource_shortage_coverage_days;
            const double surplus = regions_[di].*stock_member - don_reserve;
            if (surplus <= 0.0) {
              continue;
            }
            const double x = surplus < need ? surplus : need;
            const std::size_t pair = pair_index(bi, si, countries_.size());
            const double relation =
                pair < relations_.size() ? relations_[pair] : EconomyParams::k_default_relation;
            const double price = trade_unit_price(
                base_price, consumption, regions_[ri], regions_[ri].*stock_member,
                countries_[bi].research_level, regions_[di], regions_[di].*stock_member,
                countries_[si].research_level, relation);
            const double payment = x * price;
            regions_[di].*stock_member =
                clamp_low_zero(regions_[di].*stock_member - x);
            regions_[ri].*stock_member =
                clamp_low_zero(regions_[ri].*stock_member + x);
            pay(countries_[bi], countries_[si], payment);
            countries_[si].*exported_member =
                clamp_low_zero(countries_[si].*exported_member + x);
            countries_[bi].*imported_member =
                clamp_low_zero(countries_[bi].*imported_member + x);
            need -= x;
            if (need <= 0.0) {
              break;
            }
          }
          if (need <= 0.0) {
            break;
          }
        }
      }
    }
  };

  trade_one(&RegionState::food, EconomyParams::k_food_consumption_per_population,
            EconomyParams::k_trade_food_price, &CountryState::last_food_exported,
            &CountryState::last_food_imported);
  trade_one(&RegionState::energy, EconomyParams::k_energy_consumption_per_population,
            EconomyParams::k_trade_energy_price, &CountryState::last_energy_exported,
            &CountryState::last_energy_imported);
  trade_one(&RegionState::materials, EconomyParams::k_materials_consumption_per_population,
            EconomyParams::k_trade_materials_price, &CountryState::last_materials_exported,
            &CountryState::last_materials_imported);
}

void WorldState::apply_resource_gdp_penalties_day() noexcept {
  for (auto& country : countries_) {
    country.period.gdp_energy = 0.0;
    country.period.gdp_materials = 0.0;
    country.period.gdp_food_price = 0.0;
    country.period.gdp_energy_price = 0.0;
    country.period.gdp_materials_price = 0.0;
    country.period.gdp_net_exports = 0.0;
    country.period.net_exports = 0.0;
    country.period.net_exports_borrowing = 0.0;
    country.goods_exports = 0.0;
    country.goods_imports = 0.0;
    country.domestic_food_price = 0.0;
    country.domestic_energy_price = 0.0;
    country.domestic_materials_price = 0.0;
  }
  for (auto& region : regions_) {
    const double before = region.gdp;
    double energy_hit = 0.0;
    const double energy_consumed =
        region.population * EconomyParams::k_energy_consumption_per_population;
    const double energy_shortage_stock =
        energy_consumed * EconomyParams::k_resource_shortage_coverage_days;
    if (region.energy == 0.0) {
      energy_hit = before * EconomyParams::k_gdp_energy_empty_penalty_rate;
    } else if (energy_shortage_stock > 0.0 && region.energy < energy_shortage_stock) {
      const double severity = 1.0 - (region.energy / energy_shortage_stock);
      energy_hit = before * EconomyParams::k_gdp_energy_shortage_penalty_rate * severity;
    }
    double materials_hit = 0.0;
    const double materials_consumed =
        region.population * EconomyParams::k_materials_consumption_per_population;
    const double materials_shortage_stock =
        materials_consumed * EconomyParams::k_resource_shortage_coverage_days;
    if (region.materials == 0.0) {
      materials_hit = before * EconomyParams::k_gdp_materials_empty_penalty_rate;
    } else if (materials_shortage_stock > 0.0 &&
               region.materials < materials_shortage_stock) {
      const double severity = 1.0 - (region.materials / materials_shortage_stock);
      materials_hit =
          before * EconomyParams::k_gdp_materials_shortage_penalty_rate * severity;
    }
    const double next = clamp_low_zero(before - energy_hit - materials_hit);
    const double actual_loss = before - next;
    const double raw_loss = energy_hit + materials_hit;
    if (raw_loss > 0.0 && actual_loss != raw_loss) {
      const double scale = actual_loss / raw_loss;
      energy_hit *= scale;
      materials_hit *= scale;
    }
    region.gdp = next;
    if (auto* owner = find_country(region.country)) {
      owner->period.gdp_energy -= energy_hit;
      owner->period.gdp_materials -= materials_hit;
    }

    const double food_reserve =
        region.population * EconomyParams::k_food_consumption_per_population *
        EconomyParams::k_resource_shortage_coverage_days;
    const double food_price = domestic_price_factor(region.food, food_reserve);
    const double energy_price = domestic_price_factor(region.energy, energy_shortage_stock);
    const double materials_price =
        domestic_price_factor(region.materials, materials_shortage_stock);
    const auto price_delta = [](double gdp, double price) noexcept {
      if (price > 1.0) {
        return -gdp * EconomyParams::k_gdp_domestic_price_rate * (price - 1.0);
      }
      if (price < 1.0) {
        return gdp * EconomyParams::k_gdp_domestic_price_rate * (1.0 - price);
      }
      return 0.0;
    };
    double food_delta = price_delta(region.gdp, food_price);
    double energy_delta = price_delta(region.gdp, energy_price);
    double materials_delta = price_delta(region.gdp, materials_price);
    const double priced = clamp_low_zero(region.gdp + food_delta + energy_delta + materials_delta);
    const double raw_price = food_delta + energy_delta + materials_delta;
    const double actual_price = priced - region.gdp;
    if (raw_price < 0.0 && actual_price != raw_price) {
      const double scale = actual_price / raw_price;
      food_delta *= scale;
      energy_delta *= scale;
      materials_delta *= scale;
    }
    region.gdp = priced;

    CountryState* owner = find_country(region.country);
    const GoodsTrade trade = compute_goods_trade(region, owner);
    double trade_delta = EconomyParams::k_net_export_rate * trade.net();
    const double traded = clamp_low_zero(region.gdp + trade_delta);
    const double actual_trade = traded - region.gdp;
    if (actual_trade != trade_delta) {
      trade_delta = actual_trade;
    }
    region.gdp = traded;
    if (region.gdp_at_day_start > 0.0) {
      note_gdp_drop(region);
    }
    if (owner != nullptr) {
      owner->goods_exports += trade.exports;
      owner->goods_imports += trade.imports;
      owner->period.gdp_net_exports += trade_delta;
      owner->period.gdp_food_price += food_delta;
      owner->period.gdp_energy_price += energy_delta;
      owner->period.gdp_materials_price += materials_delta;
      const double weight = region.population > 0.0 ? region.population : 0.0;
      owner->domestic_food_price += food_price * weight;
      owner->domestic_energy_price += energy_price * weight;
      owner->domestic_materials_price += materials_price * weight;
    }
    write_sector_output(region, owner);
  }
  for (auto& country : countries_) {
    // Stage 3: goods trade is private once the budget is in GDP units; it
    // still moves GDP through the net_exports line above.
    if (country.macro.fiscal_calibrated()) {
      continue;
    }
    const double cash =
        EconomyParams::k_net_export_rate * (country.goods_exports - country.goods_imports);
    if (cash > 0.0) {
      country.treasury += cash;
      country.period.net_exports = cash;
    } else if (cash < 0.0) {
      const double bill = -cash;
      if (country.treasury >= bill) {
        country.treasury -= bill;
        country.period.net_exports = -bill;
      } else {
        const double paid = country.treasury > 0.0 ? country.treasury : 0.0;
        country.period.net_exports = -paid;
        country.period.net_exports_borrowing = bill - paid;
        country.debt = clamp_low_zero(country.debt + country.period.net_exports_borrowing);
        country.treasury = 0.0;
      }
    }
  }
  for (auto& country : countries_) {
    double weight = 0.0;
    for (const auto& region : regions_) {
      if (region.country == country.id && region.population > 0.0) {
        weight += region.population;
      }
    }
    if (weight > 0.0) {
      country.domestic_food_price /= weight;
      country.domestic_energy_price /= weight;
      country.domestic_materials_price /= weight;
    } else {
      country.domestic_food_price = 1.0;
      country.domestic_energy_price = 1.0;
      country.domestic_materials_price = 1.0;
    }
  }
}

void WorldState::advance_day(DeterministicRng& rng) noexcept {
  for (auto& country : countries_) {
    country.last_aid_sent = 0.0;
    country.last_aid_received = 0.0;
  }
  constexpr double k_span = 0.002;
  for (auto& region : regions_) {
    region.unrest_causes = UnrestCauses{};
    const double unit = static_cast<double>(rng.next_u32()) * (1.0 / 4294967296.0);
    const double delta = (unit - 0.5) * k_span;
    const double before = region.unrest;
    region.unrest = clamp01(region.unrest + delta);
    note_unrest(region, UnrestCause::Noise, before);
  }
  apply_macro_day();
  apply_economy_day();
  apply_stability_day();
  apply_unemployment_day();
  apply_education_day();
  apply_healthcare_day();
  apply_corruption_day();
  apply_approval_day();
  apply_industry_day();
  apply_external_day();
  apply_inflation_day();
  apply_interest_rate_day();
  apply_crime_day();
  apply_gdp_day();
  apply_rebellion_day();
  apply_population_day();
  apply_relations_day();
  apply_resources_day();
  apply_forces_day(*this);
}

namespace {

struct AiWeights {
  double tax_tighten;
  double tax_ease;
  double spend_cut;
  double spend_ease;
  double welfare;
  double health;
  double invest;
  double military_war;
  double military_cut;
  double repay;
  double shortage;
  double approval;
};

[[nodiscard]] AiWeights ai_weights(GovernmentPersonality personality) noexcept {
  switch (personality) {
  case GovernmentPersonality::growth:
    return {0.70, 0.80, 0.60, 0.75, 0.50, 0.45, 1.00, 0.40, 0.55, 0.50, 0.90, 0.40};
  case GovernmentPersonality::austerity:
    return {1.00, 0.55, 1.00, 0.55, 0.40, 0.30, 0.45, 0.35, 0.90, 1.00, 0.65, 0.25};
  case GovernmentPersonality::populist:
    return {0.60, 1.00, 0.55, 1.00, 1.00, 0.90, 0.55, 0.30, 0.45, 0.30, 0.95, 1.00};
  case GovernmentPersonality::militarist:
    return {0.85, 0.55, 0.70, 0.60, 0.40, 0.35, 0.50, 1.00, 0.35, 0.60, 0.70, 0.30};
  }
  return {0.70, 0.70, 0.70, 0.70, 0.50, 0.45, 0.60, 0.45, 0.55, 0.55, 0.75, 0.40};
}

[[nodiscard]] double clamp_unit(double value) noexcept {
  if (value < 0.0) {
    return 0.0;
  }
  if (value > 1.0) {
    return 1.0;
  }
  return value;
}

[[nodiscard]] double larger_of(double a, double b) noexcept { return a > b ? a : b; }

[[nodiscard]] double stock_shortage(double stock, double daily_use) noexcept {
  const double reserve = daily_use * EconomyParams::k_resource_shortage_coverage_days;
  if (!(reserve > 0.0)) {
    return 0.0;
  }
  const double held = stock > 0.0 ? stock : 0.0;
  if (held >= reserve) {
    return 0.0;
  }
  return 1.0 - held / reserve;
}

void pull_slider(double& slot, double target, double lo, double hi) noexcept {
  if (target < lo) {
    target = lo;
  }
  if (target > hi) {
    target = hi;
  }
  slot = move_toward(slot, target, EconomyParams::k_ai_slider_step);
}

} // namespace

GovernmentPersonality government_personality(std::string_view iso_or_id) noexcept {
  std::uint32_t hash = 2166136261u;
  for (const char ch : iso_or_id) {
    auto c = static_cast<unsigned char>(ch);
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<unsigned char>(c - 'A' + 'a');
    }
    hash ^= c;
    hash *= 16777619u;
  }
  return static_cast<GovernmentPersonality>(hash % 4u);
}

void WorldState::apply_ai_governments() noexcept {
  for (auto& country : countries_) {
    if (!player_country_id_.empty() && country.id == player_country_id_) {
      continue;
    }

    const std::string_view key =
        country.iso2.empty() ? std::string_view{country.id} : std::string_view{country.iso2};
    const GovernmentPersonality personality = government_personality(key);
    const AiWeights w = ai_weights(personality);

    double unemployment_sum = 0.0;
    double food_short = 0.0;
    double energy_short = 0.0;
    double materials_short = 0.0;
    double growth_sum = 0.0;
    int growth_samples = 0;
    double drop_sum = 0.0;
    int owned = 0;
    for (const auto& region : regions_) {
      if (region.country != country.id) {
        continue;
      }
      ++owned;
      unemployment_sum += clamp01(region.unemployment);
      const double population = region.population > 0.0 ? region.population : 0.0;
      food_short += stock_shortage(
          region.food, population * EconomyParams::k_food_consumption_per_population);
      energy_short += stock_shortage(
          region.energy, population * EconomyParams::k_energy_consumption_per_population);
      materials_short += stock_shortage(
          region.materials, population * EconomyParams::k_materials_consumption_per_population);
      drop_sum += clamp_low_zero(region.gdp_drop);
      if (region.gdp_at_day_start > 0.0) {
        growth_sum += (region.gdp - region.gdp_at_day_start) / region.gdp_at_day_start;
        ++growth_samples;
      }
    }

    const double owned_d = static_cast<double>(owned > 0 ? owned : 1);
    const double unemployment = owned > 0 ? unemployment_sum / owned_d
                                          : EconomyParams::k_default_unemployment;
    if (owned > 0) {
      food_short /= owned_d;
      energy_short /= owned_d;
      materials_short /= owned_d;
    }

    double growth = 0.0;
    if (growth_samples > 0) {
      growth = growth_sum / static_cast<double>(growth_samples);
    } else if (owned > 0 && drop_sum > 0.0) {
      growth = -(drop_sum / owned_d);
    }
    const double national_gdp = national_gdp_of(regions_, country.id);
    if (national_gdp > 0.0) {
      growth += country.period.gdp_trend / national_gdp;
    }

    double deficit = 0.0;
    if (country.period.budget_balance < 0.0) {
      double scale = national_gdp * EconomyParams::k_ai_deficit_gdp_fraction;
      if (scale < EconomyParams::k_ai_deficit_min_scale) {
        scale = EconomyParams::k_ai_deficit_min_scale;
      }
      deficit = clamp_unit(-country.period.budget_balance / scale);
    }

    const double debt_ratio = debt_ratio_of(country.debt, national_gdp);
    double debt_pressure = 0.0;
    if (debt_ratio > EconomyParams::k_ai_debt_ignore_ratio) {
      debt_pressure = clamp_unit((debt_ratio - EconomyParams::k_ai_debt_ignore_ratio) /
                                 (1.0 - EconomyParams::k_ai_debt_ignore_ratio));
    }

    const double inflation = clamp_inflation(country.inflation);
    double inflation_pressure = 0.0;
    if (inflation > EconomyParams::k_default_inflation) {
      inflation_pressure =
          clamp_unit((inflation - EconomyParams::k_default_inflation) /
                     EconomyParams::k_ai_inflation_full_gap);
    }

    double unemployment_pressure = 0.0;
    if (unemployment > EconomyParams::k_default_unemployment) {
      unemployment_pressure =
          clamp_unit((unemployment - EconomyParams::k_default_unemployment) /
                     EconomyParams::k_ai_unemployment_full_gap);
    }

    const double approval = clamp01(country.approval);
    double disapproval = 0.0;
    if (approval < EconomyParams::k_default_approval) {
      disapproval = clamp_unit((EconomyParams::k_default_approval - approval) /
                               EconomyParams::k_ai_approval_full_gap);
    }

    double weak_growth = 0.0;
    double strong_growth = 0.0;
    if (growth < -EconomyParams::k_ai_growth_deadzone) {
      weak_growth = clamp_unit(-growth / EconomyParams::k_ai_growth_full);
    } else if (growth > EconomyParams::k_ai_growth_deadzone) {
      strong_growth = clamp_unit(growth / EconomyParams::k_ai_growth_full);
    }

    double fiscal = deficit;
    if (debt_pressure > fiscal) {
      fiscal = debt_pressure;
    }
    if (inflation_pressure > fiscal) {
      fiscal = inflation_pressure;
    }

    double social = unemployment_pressure;
    const double growth_pressure = weak_growth * 0.85;
    if (growth_pressure > social) {
      social = growth_pressure;
    }
    const double approval_pressure = disapproval * w.approval;
    if (approval_pressure > social) {
      social = approval_pressure;
    }
    if (strong_growth > 0.0) {
      social *= 1.0 - 0.5 * strong_growth;
    }
    if (fiscal < EconomyParams::k_ai_pressure_deadband) {
      fiscal = 0.0;
    }
    if (social < EconomyParams::k_ai_pressure_deadband) {
      social = 0.0;
    }

    double tighten = fiscal;
    double ease = social;
    // Both can be true. The stronger signal keeps its full weight and the
    // other is damped, so a deficit still tightens while high unemployment
    // can fund a limited stimulus. Targets below are offsets from the
    // defaults, so a lasting signal stops once the slider arrives.
    if (tighten > 0.0 && ease > 0.0) {
      if (tighten >= ease) {
        ease *= 0.35;
      } else {
        tighten *= 0.35;
      }
    }

    bool fighting = false;
    for (const auto& other : countries_) {
      if (other.id != country.id && at_war(country.id, other.id)) {
        fighting = true;
        break;
      }
    }

    const double job_need = larger_of(unemployment_pressure, weak_growth);
    const double care_need = larger_of(unemployment_pressure, disapproval);
    const double shortage_scale = tighten > 0.5 ? 0.40 : 1.0;
    const double growth_sector = personality == GovernmentPersonality::growth ? 1.0 : 0.50;

    const double tax_target = EconomyParams::k_default_tax_rate +
                              0.12 * tighten * w.tax_tighten - 0.10 * ease * w.tax_ease;
    pull_slider(country.tax_rate, tax_target, EconomyParams::k_ai_tax_min,
                EconomyParams::k_ai_tax_max);

    const double spend_target = EconomyParams::k_default_spending_level -
                                0.15 * tighten * w.spend_cut + 0.12 * ease * w.spend_ease;
    pull_slider(country.spending_level, spend_target, EconomyParams::k_ai_spend_min,
                EconomyParams::k_ai_spend_max);

    double military_target =
        EconomyParams::k_default_military_spending - 0.12 * tighten * w.military_cut;
    if (fighting) {
      double war_bump = 0.18 * w.military_war;
      if (tighten > 0.5 && personality != GovernmentPersonality::militarist) {
        war_bump *= 0.35;
      }
      military_target += war_bump;
    }
    pull_slider(country.military_spending, military_target, EconomyParams::k_ai_military_min,
                EconomyParams::k_ai_military_max);

    const double invest_target = 0.16 * ease * w.invest * (0.45 + 0.55 * job_need);
    pull_slider(country.infrastructure_investment, invest_target, 0.0,
                EconomyParams::k_ai_program_max);
    pull_slider(country.education_investment, invest_target * 0.90, 0.0,
                EconomyParams::k_ai_program_max);
    const double research_scale = personality == GovernmentPersonality::growth ? 1.0 : 0.70;
    pull_slider(country.research_spending, invest_target * research_scale, 0.0,
                EconomyParams::k_ai_program_max);

    const double welfare_target = 0.22 * ease * w.welfare * (0.35 + 0.65 * care_need);
    pull_slider(country.welfare_spending, welfare_target, 0.0, EconomyParams::k_ai_program_max);

    const double health_target = 0.12 * ease * w.health * (0.30 + 0.70 * care_need);
    pull_slider(country.healthcare_investment, health_target, 0.0, EconomyParams::k_ai_program_max);

    pull_slider(country.anti_corruption_spending, 0.0, 0.0, EconomyParams::k_ai_program_max);

    double police_target = 0.0;
    if (fighting && personality == GovernmentPersonality::militarist) {
      police_target = 0.16;
    }
    pull_slider(country.policing_spending, police_target, 0.0, EconomyParams::k_ai_program_max);

    double stability_target = 0.0;
    if (fighting) {
      stability_target = personality == GovernmentPersonality::militarist ? 0.14 : 0.05;
    }
    pull_slider(country.stability_spending, stability_target, 0.0, EconomyParams::k_ai_program_max);

    const double agri_target =
        0.18 * food_short * w.shortage * shortage_scale + 0.06 * ease * w.shortage;
    const double energy_target =
        0.18 * energy_short * w.shortage * shortage_scale + 0.05 * ease * growth_sector;
    const double materials_target =
        0.18 * materials_short * w.shortage * shortage_scale + 0.05 * ease * growth_sector;
    pull_slider(country.agriculture_spending, agri_target, 0.0, EconomyParams::k_ai_program_max);
    pull_slider(country.energy_spending, energy_target, 0.0, EconomyParams::k_ai_program_max);
    pull_slider(country.materials_spending, materials_target, 0.0, EconomyParams::k_ai_program_max);

    const double repay_target =
        0.25 * tighten * w.repay * (0.45 + 0.55 * larger_of(debt_pressure, deficit));
    pull_slider(country.debt_repayment, repay_target, 0.0, EconomyParams::k_ai_repay_max);
  }
}

} // namespace gsg
