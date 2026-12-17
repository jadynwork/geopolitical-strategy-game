#include "gsg/sim/world_state.hpp"

#include <cctype>
#include <string>
#include <string_view>
#include <unordered_map>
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

/// Debt/GDP above the sustainable ratio; the part that carries penalties.
[[nodiscard]] double excess_debt_ratio(double ratio) noexcept {
  const double excess = ratio - EconomyParams::k_debt_sustainable_ratio;
  return excess > 0.0 ? excess : 0.0;
}

// A country is "broke" (D-010) when its treasury is empty and it is already
// past the sustainable debt ratio. An empty treasury below that ratio means
// the day's deficit was covered by ordinary borrowing, as real states do.
[[nodiscard]] bool fiscal_crisis(double treasury, double debt_ratio) noexcept {
  return treasury == 0.0 && debt_ratio > EconomyParams::k_debt_sustainable_ratio;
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

  const double agriculture_weight = EconomyParams::k_sector_agriculture_share *
                                    agriculture_mult *
                                    stock_coverage(region.food, food_reserve);
  const double industry_weight =
      EconomyParams::k_sector_industry_share * industry_mult * industry_coverage;
  const double services_weight =
      EconomyParams::k_sector_services_share * services_mult;
  const double weight = agriculture_weight + industry_weight + services_weight;

  SectorMix mix;
  mix.spend_index = EconomyParams::k_sector_agriculture_share * agriculture_mult +
                    EconomyParams::k_sector_industry_share * industry_mult +
                    EconomyParams::k_sector_services_share * services_mult;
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
    live.baseline_gdp = live.gdp;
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
    double unemployment_gap = unemployment - EconomyParams::k_default_unemployment;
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

    const double inflation_gap =
        clamp_inflation(country.inflation) - EconomyParams::k_default_inflation;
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
    const double military_cost =
        EconomyParams::k_placeholder_military_cost_per_region * military * owned_d *
        budget_scale;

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
    adjust_army(country, military, owned_d, population, income, other_costs, budget_scale,
                ai);
    country.readiness = move_toward(clamp01(country.readiness),
                                    readiness_target(military, country.research_level),
                                    EconomyParams::k_readiness_step);

    // Army upkeep scales with strength (paid with other costs; unpaid → debt).
    const double army_upkeep =
        clamp_low_zero(country.army_strength) *
        EconomyParams::k_army_upkeep_per_strength * budget_scale;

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
        EconomyParams::k_default_military_spending * owned_d * budget_scale;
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
    const double tax_pressure =
        EconomyParams::k_placeholder_tax_unrest_pressure * (tax - EconomyParams::k_default_tax_rate);

    // Spending relief only when above default spending.
    const double above_spend = spend_level - EconomyParams::k_default_spending_level;
    const double spend_relief =
        above_spend > 0.0 ? EconomyParams::k_placeholder_spend_unrest_relief * above_spend : 0.0;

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
      region.unrest = clamp01(region.unrest + tax_pressure - spend_relief -
                              stability_reduction - police_unrest_reduction -
                              military_relief);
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
    const double debt_ratio =
        debt_ratio_of(country.debt, national_gdp_of(regions_, country.id));
    const bool broke = fiscal_crisis(country.treasury, debt_ratio);
    double debt_unrest = EconomyParams::k_debt_unrest_rate * excess_debt_ratio(debt_ratio);
    if (debt_unrest > EconomyParams::k_debt_unrest_cap) {
      debt_unrest = EconomyParams::k_debt_unrest_cap;
    }
    for (auto& region : regions_) {
      if (region.country != country.id) {
        continue;
      }
      if (broke) {
        region.unrest =
            clamp01(region.unrest + EconomyParams::k_placeholder_broke_unrest_raise);
      } else {
        const double baseline = clamp01(region.baseline_unrest);
        const double delta = baseline - region.unrest;
        // Flat step near the baseline, proportional pull far from it (D-008),
        // so a chronic pressure settles at baseline + pressure / rate instead
        // of climbing until the region rebels.
        const double proportional =
            EconomyParams::k_unrest_recover_rate * (delta < 0.0 ? -delta : delta);
        const double step =
            proportional > EconomyParams::k_placeholder_stable_unrest_recover
                ? proportional
                : EconomyParams::k_placeholder_stable_unrest_recover;
        if (delta > 0.0) {
          region.unrest = clamp01(region.unrest + (delta < step ? delta : step));
        } else if (delta < 0.0 && !region.rebelling) {
          // Rebelling regions do not drift unrest downward.
          const double down = -delta;
          region.unrest = clamp01(region.unrest - (down < step ? down : step));
        }
      }
      if (debt_unrest > 0.0) {
        region.unrest = clamp01(region.unrest + debt_unrest);
      }
    }
  }
}

void WorldState::apply_unemployment_day() noexcept {
  const std::size_t n = countries_.size();
  std::vector<char> at_war_flag(n, 0);
  std::vector<char> rebelling_flag(n, 0);
  // id -> first index with that id, matching find_country_index(). Built once
  // so the pair scan below is O(n^2) instead of O(n^3): secession grows the
  // world past 1,600 countries within a simulated year (KI-006 benchmark).
  std::unordered_map<std::string_view, std::size_t> first_index;
  first_index.reserve(n);
  for (std::size_t i = 0; i < n; ++i) {
    first_index.emplace(countries_[i].id, i);  // keeps the first occurrence
  }
  auto index_of = [&](std::string_view id) {
    const auto it = first_index.find(id);
    return it == first_index.end() ? n : it->second;
  };
  std::vector<std::size_t> canonical(n);
  for (std::size_t i = 0; i < n; ++i) {
    canonical[i] = index_of(countries_[i].id);
  }
  for (std::size_t i = 0; i < n; ++i) {
    for (std::size_t j = i + 1; j < n; ++j) {
      // Same result as at_war(countries_[i].id, countries_[j].id).
      const std::size_t a = canonical[i];
      const std::size_t b = canonical[j];
      if (a == b) {
        continue;
      }
      const std::size_t idx = pair_index(a, b, n);
      if (idx < wars_.size() && wars_[idx] != 0) {
        at_war_flag[i] = 1;
        at_war_flag[j] = 1;
      }
    }
  }
  for (const auto& region : regions_) {
    if (!region.rebelling) {
      continue;
    }
    if (const std::size_t i = index_of(region.country); i < n) {
      rebelling_flag[i] = 1;
    }
  }

  for (auto& region : regions_) {
    const double unrest = clamp01(region.unrest);
    double target = EconomyParams::k_default_unemployment +
                    EconomyParams::k_unemployment_unrest_weight * unrest;

    double gdp_pressure =
        EconomyParams::k_unemployment_gdp_drop_weight * clamp_low_zero(region.gdp_drop);
    if (gdp_pressure > EconomyParams::k_unemployment_gdp_drop_cap) {
      gdp_pressure = EconomyParams::k_unemployment_gdp_drop_cap;
    }
    target += gdp_pressure;
    target += EconomyParams::k_unemployment_shortage_weight *
              (1.0 - resource_input_coverage(region));

    const std::size_t owner_index = index_of(region.country);
    const CountryState* owner = owner_index < n ? &countries_[owner_index] : nullptr;
    if (owner_index < n && at_war_flag[owner_index] != 0) {
      target += EconomyParams::k_unemployment_war_pressure;
    }
    if (owner_index < n && rebelling_flag[owner_index] != 0) {
      target += EconomyParams::k_unemployment_rebellion_pressure;
    }
    const double education = clamp01(region.education);
    const double education_above = education - EconomyParams::k_default_education;
    if (education_above > 0.0) {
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

    const double above = unemployment - EconomyParams::k_default_unemployment;
    if (above > 0.0) {
      region.unrest =
          clamp01(unrest + EconomyParams::k_unemployment_unrest_pressure * above);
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
      region.unrest = clamp01(region.unrest + EconomyParams::k_education_low_unrest);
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
      region.unrest = clamp01(region.unrest + EconomyParams::k_healthcare_low_unrest);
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

    if (country.corruption > EconomyParams::k_corruption_high_threshold) {
      for (auto& region : regions_) {
        if (region.country != country.id) {
          continue;
        }
        region.unrest =
            clamp01(region.unrest + EconomyParams::k_corruption_high_unrest);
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
    double fiscal = fiscal_crisis(country.treasury, debt_ratio)
                        ? EconomyParams::k_approval_broke_penalty
                        : 0.0;
    double debt_penalty = EconomyParams::k_approval_debt_weight * excess_debt_ratio(debt_ratio);
    if (debt_penalty > EconomyParams::k_approval_debt_penalty_cap) {
      debt_penalty = EconomyParams::k_approval_debt_penalty_cap;
    }
    fiscal += debt_penalty;
    double excess_unemployment = 0.0;
    for (const auto& region : regions_) {
      if (region.country != country.id) {
        continue;
      }
      const double above =
          clamp01(region.unemployment) - EconomyParams::k_default_unemployment;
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
    const double inflation_gap =
        clamp_inflation(country.inflation) - EconomyParams::k_default_inflation;
    double inflation_penalty = 0.0;
    if (inflation_gap > 0.0) {
      inflation_penalty = EconomyParams::k_approval_inflation_weight * inflation_gap;
      if (inflation_penalty > EconomyParams::k_approval_inflation_cap) {
        inflation_penalty = EconomyParams::k_approval_inflation_cap;
      }
    }
    // Output per person against the reference economy. Rebelling regions are
    // already out of national GDP; leave them out of the headcount too.
    // Region gdp is output per person as an index (see
    // data/world/roster/SOURCES.md). Living standard is the population-weighted
    // gdp against the population-weighted baseline the people started from
    // (D-006). With default population and baseline everywhere this equals the
    // old (national_gdp / population) / reference form.
    double living = 0.0;
    double weighted_gdp = 0.0;
    double weighted_baseline = 0.0;
    for (const auto& region : regions_) {
      if (region.country != country.id || region.rebelling) {
        continue;
      }
      const double people = clamp_low_zero(region.population);
      weighted_gdp += clamp_low_zero(region.gdp) * people;
      weighted_baseline += clamp_low_zero(region.baseline_gdp) * people;
    }
    if (weighted_baseline > 0.0) {
      const double ratio = weighted_gdp / weighted_baseline;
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
        region.unrest =
            clamp01(region.unrest + EconomyParams::k_approval_low_unrest);
      }
    }
  }
}

void WorldState::apply_inflation_day() noexcept {
  for (auto& country : countries_) {
    const double spend = clamp01(country.spending_level);
    const double gdp = national_gdp_of(regions_, country.id);
    const double debt_denom =
        gdp > 0.0 ? gdp : EconomyParams::k_inflation_debt_scale;
    const double debt_term =
        EconomyParams::k_inflation_debt_weight *
        (country.debt > 0.0 ? country.debt / debt_denom : 0.0);
    const double spend_above = spend - EconomyParams::k_default_spending_level;
    const double spend_term =
        EconomyParams::k_inflation_spend_weight * (spend_above > 0.0 ? spend_above : 0.0);
    const double price_index = (country.domestic_food_price + country.domestic_energy_price +
                                country.domestic_materials_price) /
                               3.0;
    const double price_gap = price_index - 1.0;
    const double price_term =
        price_gap > 0.0 ? EconomyParams::k_inflation_price_weight * price_gap : 0.0;
    const double target = clamp_inflation(
        EconomyParams::k_default_inflation + debt_term + spend_term + price_term);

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
        region.unrest =
            clamp01(region.unrest + EconomyParams::k_inflation_high_unrest);
      }
    }
  }
}

void WorldState::apply_interest_rate_day() noexcept {
  for (auto& country : countries_) {
    const double debt_term =
        EconomyParams::k_interest_debt_weight *
        debt_ratio_of(country.debt, national_gdp_of(regions_, country.id));
    const double target = clamp01(EconomyParams::k_interest_rate_base +
                                  country.inflation + debt_term);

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
      region.unrest = clamp01(region.unrest + EconomyParams::k_crime_high_unrest);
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
    const double d_infra = base * EconomyParams::k_gdp_infra_rate * infra;
    const double d_edu = base * EconomyParams::k_gdp_education_rate * education;
    const double d_unemp = -base * EconomyParams::k_gdp_unemployment_rate * unemployment;
    const double d_unrest = -base * EconomyParams::k_gdp_unrest_rate * unrest;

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
    const double d_tax =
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
    const double d_debt =
        (national > 0.0 && debt > 0.0)
            ? -base * EconomyParams::k_gdp_debt_ratio_rate * excess_debt_ratio(debt / national)
            : 0.0;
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
      double debt_load = 0.0;
      if (national > 0.0) {
        fiscal = owner->period.fiscal_gap / national;
        if (debt > 0.0) {
          debt_load = excess_debt_ratio(debt / national);
        }
      }
      double trend = EconomyParams::k_gdp_trend_investment * investment +
                     EconomyParams::k_gdp_trend_fiscal * fiscal -
                     EconomyParams::k_gdp_trend_debt * debt_load;
      if (trend > EconomyParams::k_gdp_trend_cap) {
        trend = EconomyParams::k_gdp_trend_cap;
      } else if (trend < -EconomyParams::k_gdp_trend_cap) {
        trend = -EconomyParams::k_gdp_trend_cap;
      }
      d_trend = base * trend;
    }

    double next = base + d_infra + d_edu + d_edu_gap + d_unemp + d_unrest + d_unrest_gap +
                  d_infl + d_corrupt + d_health + d_crime + d_tax + d_spend + d_debt +
                  d_program + d_sector + d_trend;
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
    }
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
  // Army is only the GDP share — do not also grant the default starting army.
  brk.army_strength = move_army;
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

void WorldState::apply_rebellion_day() noexcept {
  for (auto& region : regions_) {
    const double unrest = clamp01(region.unrest);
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
    } else if (region.rebelling) {
      ++region.rebelling_days;
    }
  }

  // Same-country spread: each rebelling region raises unrest in every other
  // owned sibling (deterministic order; no cross-country effect).
  for (std::size_t i = 0; i < regions_.size(); ++i) {
    if (!regions_[i].rebelling) {
      continue;
    }
    for (std::size_t j = 0; j < regions_.size(); ++j) {
      if (i == j || regions_[j].country != regions_[i].country) {
        continue;
      }
      regions_[j].unrest =
          clamp01(regions_[j].unrest + EconomyParams::k_rebellion_spread_unrest);
    }
  }

  // Approval hit + army tied down by rebelling regions (before same-day secession).
  for (auto& country : countries_) {
    std::size_t rebelling = 0;
    for (const auto& region : regions_) {
      if (region.country == country.id && region.rebelling) {
        ++rebelling;
      }
    }
    const double tied =
        EconomyParams::k_rebellion_army_tie_down_per_region *
        static_cast<double>(rebelling);
    country.last_army_tied_down = tied;
    if (tied > 0.0) {
      country.army_strength = clamp_low_zero(country.army_strength - tied);
    }
    if (rebelling == 0) {
      continue;
    }
    country.approval = clamp01(
        country.approval -
        EconomyParams::k_rebellion_approval_penalty * static_cast<double>(rebelling));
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
  for (const std::size_t idx : seceding) {
    // Re-check: a prior secession same day cannot remove this region's flag
    // except by seceding it; still guard if unrest ended somehow.
    if (idx < regions_.size() && regions_[idx].rebelling &&
        regions_[idx].rebelling_days >=
            EconomyParams::k_secession_rebelling_days_required) {
      secede_region_at(idx);
    }
  }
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
    seller.treasury = clamp_low_zero(seller.treasury + payment);
    seller.period.trade += payment;
    buyer.last_trade_balance -= payment;
    seller.last_trade_balance += payment;
  };

  // Regions of each country, in region order. Ownership does not change
  // during trade, so this replaces the full region scans (string compares)
  // that ran for every buyer and every candidate seller (KI-006). Visiting
  // order is unchanged, so results are identical.
  std::unordered_map<std::string_view, std::vector<std::size_t>> regions_of_id;
  regions_of_id.reserve(countries_.size());
  for (std::size_t r = 0; r < regions_.size(); ++r) {
    regions_of_id[regions_[r].country].push_back(r);
  }
  const std::vector<std::size_t> no_regions;
  std::vector<const std::vector<std::size_t>*> regions_of(countries_.size(), &no_regions);
  for (std::size_t c = 0; c < countries_.size(); ++c) {
    if (const auto it = regions_of_id.find(countries_[c].id); it != regions_of_id.end()) {
      regions_of[c] = &it->second;
    }
  }

  // Goods are counted in people-scaled units (use = population x per-person
  // consumption), while treasuries are in budget units (k_default_region_gdp
  // per default region, scaled by budget_scale). A unit of goods is worth
  // (k_default_region_population / region population) x budget_scale in a
  // party's own budget units. The payment uses the smaller of the buyer's and
  // the seller's value, so neither side moves more cash than the goods are
  // worth in its own economy (D-007). Two default regions (1M people, gdp
  // 1000) trade at exactly x * price, as before.
  std::vector<double> budget_scale_of(countries_.size(), 1.0);
  for (std::size_t c = 0; c < countries_.size(); ++c) {
    const auto& owned = *regions_of[c];
    if (owned.empty()) {
      continue;
    }
    double gdp = 0.0;
    for (const std::size_t r : owned) {
      if (!regions_[r].rebelling) {
        gdp += clamp_low_zero(regions_[r].gdp);
      }
    }
    budget_scale_of[c] =
        gdp / (EconomyParams::k_default_region_gdp * static_cast<double>(owned.size()));
  }
  const auto money_per_unit = [this, &budget_scale_of](std::size_t region,
                                                       std::size_t country) {
    const double people = clamp_low_zero(regions_[region].population);
    return people > 0.0 ? (EconomyParams::k_default_region_population / people) *
                              budget_scale_of[country]
                        : 1.0;
  };

  auto trade_one = [this, &pay, &regions_of, &money_per_unit](
                       double RegionState::*stock_member, double consumption,
                       double base_price, double CountryState::*exported_member,
                       double CountryState::*imported_member) {
    const auto use_of = [consumption](const RegionState& region) {
      return region.population * consumption;
    };
    for (std::size_t bi = 0; bi < countries_.size(); ++bi) {
      for (const std::size_t ri : *regions_of[bi]) {
        if (regions_[ri].rebelling) {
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
          for (const std::size_t di : *regions_of[si]) {
            if (regions_[di].rebelling) {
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
            const double buyer_value = money_per_unit(ri, bi);
            const double seller_value = money_per_unit(di, si);
            const double payment =
                x * price * (buyer_value < seller_value ? buyer_value : seller_value);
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
    const double unit = static_cast<double>(rng.next_u32()) * (1.0 / 4294967296.0);
    const double delta = (unit - 0.5) * k_span;
    region.unrest = clamp01(region.unrest + delta);
  }
  apply_economy_day();
  apply_stability_day();
  apply_unemployment_day();
  apply_education_day();
  apply_healthcare_day();
  apply_corruption_day();
  apply_approval_day();
  apply_inflation_day();
  apply_interest_rate_day();
  apply_crime_day();
  apply_gdp_day();
  apply_rebellion_day();
  apply_population_day();
  apply_relations_day();
  apply_resources_day();
}

} // namespace gsg
