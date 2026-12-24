#pragma once

// Helpers shared by the WorldState rule files (world_*.cpp). Private to
// gsg_sim: not installed, not part of the public API.

#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg::detail {

/// Every country's regions, in list order, sorted out in one pass. A daily
/// step that visits each country's regions builds this once instead of
/// walking the whole region list per country (195 x 3,360 string compares).
/// Valid only while no region changes hands and neither list is resized.
class OwnedRegions {
public:
  OwnedRegions(const std::vector<CountryState>& countries, std::vector<RegionState>& regions)
      : countries_(countries.data()), regions_(regions.data()), start_(countries.size() + 1, 0) {
    std::unordered_map<std::string_view, std::size_t> place;
    place.reserve(countries.size());
    for (std::size_t c = 0; c < countries.size(); ++c) {
      place.emplace(countries[c].id, c);
    }
    constexpr std::size_t k_none = static_cast<std::size_t>(-1);
    std::vector<std::size_t> owner(regions.size(), k_none);
    for (std::size_t i = 0; i < regions.size(); ++i) {
      if (i > 0 && regions[i].country == regions[i - 1].country) {
        owner[i] = owner[i - 1];  // the roster lists a country's regions together
      } else if (const auto it = place.find(regions[i].country); it != place.end()) {
        owner[i] = it->second;
      }
      if (owner[i] != k_none) {
        ++start_[owner[i] + 1];
      }
    }
    for (std::size_t c = 0; c < countries.size(); ++c) {
      start_[c + 1] += start_[c];
    }
    list_.resize(start_.back());
    std::vector<std::size_t> next(start_.begin(), start_.end() - 1);
    for (std::size_t i = 0; i < regions.size(); ++i) {
      if (owner[i] != k_none) {
        list_[next[owner[i]]++] = i;
      }
    }
  }

  /// Places in the region list of the regions this member of the country list owns.
  [[nodiscard]] std::span<const std::size_t> indices(const CountryState& country) const noexcept {
    const auto c = static_cast<std::size_t>(&country - countries_);
    return std::span<const std::size_t>(list_).subspan(start_[c], start_[c + 1] - start_[c]);
  }

  /// The regions themselves, for a range-based for.
  [[nodiscard]] auto of(const CountryState& country) const noexcept {
    return indices(country) |
           std::views::transform([regions = regions_](std::size_t i) -> RegionState& {
             return regions[i];
           });
  }

private:
  const CountryState* countries_;
  RegionState* regions_;
  std::vector<std::size_t> start_;  // where each country's run begins in list_
  std::vector<std::size_t> list_;
};


[[nodiscard]] inline double clamp01(double value) noexcept {
  if (value < 0.0) {
    return 0.0;
  }
  if (value > 1.0) {
    return 1.0;
  }
  return value;
}

[[nodiscard]] inline double clamp_low_zero(double value) noexcept {
  return value < 0.0 ? 0.0 : value;
}

// Records the change since `before` (after clamping) under `cause`, so the
// recorded causes always sum to the day's real change in unrest.
inline void note_unrest(RegionState& region, UnrestCause cause, double before) noexcept {
  region.unrest_causes[static_cast<std::size_t>(cause)] += region.unrest - before;
}

[[nodiscard]] inline double clamp_inflation(double value) noexcept {
  if (value < EconomyParams::k_inflation_min) {
    return EconomyParams::k_inflation_min;
  }
  if (value > EconomyParams::k_inflation_max) {
    return EconomyParams::k_inflation_max;
  }
  return value;
}

[[nodiscard]] inline double resource_input_coverage(const RegionState& region) noexcept {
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

inline void note_gdp_drop(RegionState& region) noexcept {
  const double before = region.gdp_at_day_start;
  if (!(before > 0.0) || !(region.gdp < before)) {
    region.gdp_drop = 0.0;
    return;
  }
  region.gdp_drop = (before - region.gdp) / before;
}

[[nodiscard]] inline double clamp11(double value) noexcept {
  if (value < -1.0) {
    return -1.0;
  }
  if (value > 1.0) {
    return 1.0;
  }
  return value;
}

[[nodiscard]] inline double debt_ratio_of(double debt, double national_gdp) noexcept {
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
[[nodiscard]] inline double resource_spend_gain(double population, double production,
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

[[nodiscard]] inline double stock_coverage(double stock, double reserve) noexcept {
  if (reserve <= 0.0) {
    return 1.0;
  }
  const double ratio = clamp_low_zero(stock) / reserve;
  return ratio > 1.0 ? 1.0 : ratio;
}

/// The sector spend index of sector_mix for given program sliders (no stock
/// coverage): 1 when all of them are 0.
[[nodiscard]] inline double sector_spend_index(const CountryState* owner, double agriculture,
                                               double energy, double materials, double education,
                                               double healthcare, double research) noexcept {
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
  return agriculture_share * (1.0 + EconomyParams::k_sector_spend_weight * agriculture) +
         industry_share * (1.0 + EconomyParams::k_sector_spend_weight * 0.5 * (energy + materials)) +
         services_share *
             (1.0 + EconomyParams::k_sector_spend_weight * ((education + healthcare + research) / 3.0));
}

[[nodiscard]] inline SectorMix sector_mix(const RegionState& region,
                                   const CountryState* owner) noexcept {
  const double agriculture = owner != nullptr ? service_running(*owner, Service::Agriculture) : 0.0;
  const double energy = owner != nullptr ? service_running(*owner, Service::Energy) : 0.0;
  const double materials = owner != nullptr ? service_running(*owner, Service::Materials) : 0.0;
  const double education = owner != nullptr ? service_running(*owner, Service::Education) : 0.0;
  const double healthcare = owner != nullptr ? service_running(*owner, Service::Healthcare) : 0.0;
  const double research = owner != nullptr ? service_running(*owner, Service::Research) : 0.0;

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

inline void write_sector_output(RegionState& region, const CountryState* owner) noexcept {
  const SectorMix mix = sector_mix(region, owner);
  const double gdp = clamp_low_zero(region.gdp);
  region.agriculture_output = gdp * mix.agriculture;
  region.industry_output = gdp * mix.industry;
  region.services_output = gdp * mix.services;
}

/// 0 on a one-day reserve, in (0, 1) for a surplus, in [-1, 0) for a shortage.
[[nodiscard]] inline double stock_position(double stock, double reserve) noexcept {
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

[[nodiscard]] inline GoodsTrade compute_goods_trade(const RegionState& region,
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

/// `regions` is the whole list, or just the country's own (OwnedRegions::of).
template <typename Regions>
[[nodiscard]] double national_gdp_of(const Regions& regions,
                                     std::string_view country_id) noexcept {
  double gdp = 0.0;
  for (const auto& region : regions) {
    if (region.country == country_id && !region.rebelling) {
      gdp += clamp_low_zero(region.gdp);
    }
  }
  return gdp;
}

/// Books one international payment for goods.
inline void settle_goods_payment(CountryState& buyer, CountryState& seller,
                                 double payment) noexcept {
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
}

[[nodiscard]] inline double move_toward(double value, double target, double step) noexcept {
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

[[nodiscard]] inline double readiness_target(double military, double research_level) noexcept {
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

/// The army (in points) a country started from, for the people it has now, or 0
/// when unknown (placeholder worlds and breakaways, which use region counts).
[[nodiscard]] inline double starting_army(const CountryState& c, double population) noexcept {
  if (!c.inertia.seeded || c.inertia.army_start < 0.0 || !(population > 0.0)) {
    return 0.0;
  }
  return std::max(InertiaParams::k_army_share_min, c.inertia.army_start) * population /
         EconomyParams::k_personnel_per_strength;
}

/// The army strength that army costs are tuned for. The budget lines assume k_army_supported_per_region points per region at a full
/// budget; a real army counts as that many times its share of the starting one,
/// so the starting army costs what the starting budget pays for (D-058).
[[nodiscard]] inline double tuned_army(const CountryState& c, double owned_d,
                                       double population) noexcept {
  const double army = clamp_low_zero(c.army_strength);
  const double start = starting_army(c, population);
  if (start <= 0.0) {
    return army;
  }
  const double budget = std::max(InertiaParams::k_army_budget_min, c.inertia.army_start_budget);
  const double tuned = std::min(EconomyParams::k_army_supported_per_region * budget * owned_d,
                                population * EconomyParams::k_max_mobilization /
                                    EconomyParams::k_personnel_per_strength);
  return army * tuned / start;
}

/// Positive manpower changes stop at the population cap and at what today's
/// cash can upkeep. Shrinking is not limited by cash.
inline void adjust_army(CountryState& country, double military, double owned_d,
                 double population, double income, double other_costs,
                 double budget_scale, bool ai) noexcept {
  const double army = clamp_low_zero(country.army_strength);
  double cap =
      population > 0.0 ? population * EconomyParams::k_max_mobilization /
                             EconomyParams::k_personnel_per_strength
                       : 0.0;
  if (is_adopted(country.government, "conscription")) {
    cap *= LawParams::k_conscription_ceiling;  // P2e
  }
  double delta = 0.0;
  const double start = starting_army(country, population);
  if (start > 0.0) {
    // A budget held still keeps the real army it started with; twice the
    // budget supports twice the army. Players and AIs alike (D-058).
    const double budget =
        std::max(InertiaParams::k_army_budget_min, country.inertia.army_start_budget);
    const double target = std::min(cap, start * clamp01(military) / budget);
    delta = move_toward(army, target, InertiaParams::k_army_build_rate * start) - army;
  } else if (ai) {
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
    } else if (delta < 0.0) {
      // Spending below the default shrinks the army only down to what that
      // spending supports, the same floor the AI moves toward. Without it a
      // country whose real military share seeds the slider under the default
      // (China, 1.7% of GDP) lost its whole army within two years while the
      // player did nothing.
      double floor_level =
          EconomyParams::k_army_supported_per_region * clamp01(military) * owned_d;
      if (floor_level > cap) {
        floor_level = cap;
      }
      const double room = army - floor_level;
      if (room <= 0.0) {
        delta = 0.0;
      } else if (-delta > room) {
        delta = -room;
      }
    }
  }
  if (delta > 0.0) {
    const double rate = EconomyParams::k_army_upkeep_per_strength * budget_scale *
                        (army > 0.0 ? tuned_army(country, owned_d, population) / army : 1.0);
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



/// National totals the macro core reads. Output is in "average people":
/// population times the per-person GDP index over the reference index.
struct MacroTotals {
  double population{0.0};
  double output{0.0};
  double unemployed{0.0};
};

template <typename Regions>
[[nodiscard]] MacroTotals macro_totals(const Regions& regions,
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
[[nodiscard]] inline double corruption_unrest(double corruption) noexcept {
  const double above = corruption - EconomyParams::k_corruption_high_threshold;
  if (!(above > 0.0)) {
    return 0.0;
  }
  const double share = above / EconomyParams::k_corruption_unrest_ramp;
  return EconomyParams::k_corruption_high_unrest * (share < 1.0 ? share : 1.0);
}

[[nodiscard]] inline double chronic_pressure(const RegionState& region,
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
[[nodiscard]] inline double country_premium(const CountryState& country, double debt_ratio) noexcept {
  double safe = MacroParams::k_safe_debt_ratio;
  if (country.macro.calibrated() && country.macro.start_debt_ratio > safe) {
    safe = country.macro.start_debt_ratio;
  }
  double slope = MacroParams::k_risk_premium_slope;
  // P2e: lenders trust a trusted borrower (ratchet) and a fiscal rule.
  const bool trusted = country.inertia.seeded &&
                       country.inertia.ratchet_tier[static_cast<std::size_t>(
                           Ratchet::TrustedBorrower)] > 0;
  if (trusted) {
    safe += InertiaParams::k_trusted_safe_ratio;
    slope *= InertiaParams::k_trusted_slope_factor;
  }
  double premium = risk_premium(debt_ratio, safe, slope, MacroParams::k_risk_premium_cap);
  if (is_adopted(country.government, "fiscal_rule")) {
    premium = premium > LawParams::k_fiscal_rule_premium ? premium - LawParams::k_fiscal_rule_premium
                                                         : 0.0;
  }
  return premium;
}

/// Population-weighted war damage of a country's regions, in [0, 1] (P2d).
/// How hard war presses on jobs and streets, 1 at the calibrated trust with no
/// stability spending: (1 − trust) against its start, eased by the stability
/// slider (INERTIA_ARCHITECTURE.md 2.9).
[[nodiscard]] inline double wartime_strain(const CountryState& c) noexcept {
  if (!c.inertia.seeded) {
    return 1.0;
  }
  const double start = std::max(0.05, 1.0 - clamp01(c.inertia.anchor[1]));
  const double strain = (1.0 - clamp01(c.inertia.institutional_trust)) / start;
  return std::clamp(strain, 0.0, 2.0) *
         (1.0 - InertiaParams::k_wartime_stability * clamp01(c.stability_spending));
}

template <typename Regions>
[[nodiscard]] double war_damage_index(const Regions& regions,
                                             std::string_view country) noexcept {
  double pop = 0.0;
  double damaged = 0.0;
  for (const auto& r : regions) {
    if (r.country != country) {
      continue;
    }
    const double p = r.population > 0.0 ? r.population : 0.0;
    pop += p;
    damaged += p * clamp01(r.war_damage);
  }
  return pop > 0.0 ? damaged / pop : 0.0;
}

[[nodiscard]] inline double potential_of(const MacroState& m, double population,
                                  double supply_factor = 1.0) noexcept {
  const double labor = population * (1.0 - clamp01(m.natural_unemployment));
  // Stage 6a: missing imported inputs scale potential down (industry.hpp).
  return supply_factor * cobb_douglas(m.tfp, m.capital, labor, MacroParams::k_capital_share);
}


/// Seeded roll in [0, 1) from names and a day: the same on every platform and
/// after a load.
[[nodiscard]] inline double seeded_roll(std::initializer_list<std::string_view> names,
                                        std::uint64_t day) noexcept {
  std::uint64_t h = 1469598103934665603ULL ^ (day * 0x9E3779B97F4A7C15ULL);
  for (const auto s : names) {
    for (const char ch : s) {
      h ^= static_cast<unsigned char>(ch);
      h *= 1099511628211ULL;
    }
    h ^= 0xFF;
    h *= 1099511628211ULL;
  }
  h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ULL;
  h = (h ^ (h >> 27)) * 0x94D049BB133111EBULL;
  h ^= h >> 31;
  return static_cast<double>(h >> 11) * (1.0 / 9007199254740992.0);
}

} // namespace gsg::detail
