// WorldState: building the world from data, lookups, policy setters and the
// daily order of the rules. The rules themselves live in world_*.cpp.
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
  const double basing = is_adopted(country.government, "forward_basing")
                            ? LawParams::k_forward_basing_projection
                            : 1.0;  // P2e
  return military_deterrence(country) *
         (EconomyParams::k_projection_research_base + research) * basing;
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
    // Fix log item 20: the regime from the roster's government type.
    live.politics.regime = regime_for_country(c);
    live.politics.seeded = true;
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
  seed_arsenals(world);
  seed_council(world);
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
  trade_pacts_.assign(pairs, 0);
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

namespace {

[[nodiscard]] std::size_t hash_id(std::string_view id) noexcept {
  std::uint32_t h = 2166136261u;
  for (const char c : id) {
    h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
  }
  return h ^ (h >> 15);
}

} // namespace

void CountryLookup::rebuild(const std::vector<CountryState>& countries) {
  std::size_t size = 16;
  while (size < countries.size() * 4) {
    size *= 2;
  }
  slots_.assign(size, 0);
  for (std::size_t i = 0; i < countries.size(); ++i) {
    std::size_t at = hash_id(countries[i].id) & (size - 1);
    while (slots_[at] != 0) {
      at = (at + 1) & (size - 1);
    }
    slots_[at] = static_cast<std::uint32_t>(i + 1);
  }
  count_ = countries.size();
}

std::size_t CountryLookup::find(const std::vector<CountryState>& countries,
                                std::string_view id) noexcept {
  const auto look = [&]() noexcept {
    if (!slots_.empty()) {
      const std::size_t mask = slots_.size() - 1;
      for (std::size_t at = hash_id(id) & mask; slots_[at] != 0; at = (at + 1) & mask) {
        const std::size_t i = slots_[at] - 1;
        if (i < countries.size() && countries[i].id == id) {
          return i;
        }
      }
    }
    return countries.size();
  };
  if (count_ == countries.size()) {
    if (const std::size_t i = look(); i < countries.size()) {
      return i;
    }
  }
  // Not listed: an unknown id, or the list has changed since.
  std::size_t i = 0;
  while (i < countries.size() && countries[i].id != id) {
    ++i;
  }
  if (count_ != countries.size() || i < countries.size()) {
    try {
      rebuild(countries);
    } catch (...) {
      slots_.clear();  // out of memory: keep walking the list
      count_ = 0;
    }
  }
  return i;
}

std::size_t WorldState::find_country_index(std::string_view id) const noexcept {
  return lookup_.find(countries_, id);
}

const CountryState* WorldState::find_country(std::string_view id) const noexcept {
  const std::size_t i = find_country_index(id);
  return i < countries_.size() ? &countries_[i] : nullptr;
}

CountryState* WorldState::find_country(std::string_view id) noexcept {
  const std::size_t i = find_country_index(id);
  return i < countries_.size() ? &countries_[i] : nullptr;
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
  // Inertia stocks start from the pack and the starting sliders (P2a of
  // docs/INERTIA_ARCHITECTURE.md), so the game start stays one call.
  seed_inertia(rows);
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
  double population = 0.0;
  std::size_t owned = 0;
  for (const auto& region : regions_) {
    if (region.country != country.id) {
      continue;
    }
    ++owned;
    population += clamp_low_zero(region.population);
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
  return tuned_army(country, static_cast<double>(owned), population) *
         EconomyParams::k_army_upkeep_per_strength * budget_scale;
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
      keep_fiscal_memory();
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

void WorldState::keep_fiscal_memory() noexcept {
  for (auto& c : countries_) {
    if (c.id != player_country_id_) {
      c.fiscal = {};
    } else if (c.inertia.seeded && !c.fiscal.active) {
      // Placeholder worlds without a seeded start keep the plain sliders.
      start_fiscal_memory(c);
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
  keep_fiscal_memory();
  apply_laws_day();
  apply_politics_day(*this);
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
  apply_inertia_day();
  apply_gdp_day();
  apply_rebellion_day();
  apply_population_day();
  apply_relations_day();
  apply_resources_day();
  apply_civil_war_day(*this);
  apply_forces_day(*this);
  apply_market_day(*this);
  apply_espionage_day(*this);
  apply_nuclear_day(*this);
  apply_world_bodies_day(*this);
  apply_reputation_day(*this);
  apply_offers_day(*this);
}

} // namespace gsg
