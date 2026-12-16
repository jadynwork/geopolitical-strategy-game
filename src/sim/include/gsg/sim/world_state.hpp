#pragma once

#include "gsg/data/types.hpp"
#include "gsg/sim/rng.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

/// PLACEHOLDER economy + stability constants — not real statistics.
///
/// Daily order in advance_day:
///   1) tiny RNG unrest churn
///   2) economy (see below)
///   3) stability link from treasury → unrest (see below)
///
/// Economy:
///   income(C)  = Σ_{regions R owned by C}  R.production * (1.0 - R.unrest)
///   upkeep(C)  = k_placeholder_upkeep_per_region * (owned region count)
///   treasury   = max(0, treasury + income - upkeep)   // clamp at zero
///
/// Stability (after economy; not rebellion):
///   if treasury == 0: each owned region unrest += k_placeholder_broke_unrest_raise
///   if treasury  > 0: each owned region unrest moves toward baseline_unrest
///                     by at most k_placeholder_stable_unrest_recover
///   unrest is always clamped to [0, 1]
struct EconomyParams {
  static constexpr double k_placeholder_initial_treasury = 100.0;
  static constexpr double k_placeholder_region_production = 10.0;
  static constexpr double k_placeholder_upkeep_per_region = 2.0;
  static constexpr double k_placeholder_broke_unrest_raise = 0.01;
  /// Smaller than the ±0.001 RNG churn so solvent regions drift back slowly.
  static constexpr double k_placeholder_stable_unrest_recover = 0.0005;
};

/// Live country entity. Fields mirror loaded content plus placeholder treasury.
struct CountryState {
  std::string id;
  std::string name;
  std::string iso2;
  std::string capital_region;
  double treasury{EconomyParams::k_placeholder_initial_treasury}; ///< PLACEHOLDER budget units

  [[nodiscard]] friend bool operator==(const CountryState& a, const CountryState& b) noexcept {
    return a.id == b.id && a.name == b.name && a.iso2 == b.iso2 &&
           a.capital_region == b.capital_region && a.treasury == b.treasury;
  }
};

/// Live region entity. `unrest` / `production` / `baseline_unrest` are
/// placeholder gameplay seeds — not researched statistics.
struct RegionState {
  std::string id;
  std::string country;
  std::string name;
  double unrest{0.0}; ///< Live unrest in [0, 1]
  double baseline_unrest{0.0}; ///< Starting placeholder; recovery target
  double production{EconomyParams::k_placeholder_region_production}; ///< PLACEHOLDER daily output

  [[nodiscard]] friend bool operator==(const RegionState& a, const RegionState& b) noexcept {
    return a.id == b.id && a.country == b.country && a.name == b.name && a.unrest == b.unrest &&
           a.baseline_unrest == b.baseline_unrest && a.production == b.production;
  }
};

/// Runtime world snapshot owned by the simulation.
class WorldState {
public:
  WorldState() = default;

  /// Copy identifiers and placeholder numeric fields from loaded content.
  /// Sets placeholder treasury/production (loader has no economy fields yet).
  static WorldState from_world_data(const data::WorldData& data);

  [[nodiscard]] const std::vector<CountryState>& countries() const noexcept { return countries_; }
  [[nodiscard]] const std::vector<RegionState>& regions() const noexcept { return regions_; }
  [[nodiscard]] std::vector<CountryState>& countries() noexcept { return countries_; }
  [[nodiscard]] std::vector<RegionState>& regions() noexcept { return regions_; }

  [[nodiscard]] std::size_t country_count() const noexcept { return countries_.size(); }
  [[nodiscard]] std::size_t region_count() const noexcept { return regions_.size(); }

  [[nodiscard]] const CountryState* find_country(std::string_view id) const noexcept;
  [[nodiscard]] CountryState* find_country(std::string_view id) noexcept;

  void clear() noexcept {
    countries_.clear();
    regions_.clear();
  }

  void set_countries(std::vector<CountryState> countries) { countries_ = std::move(countries); }
  void set_regions(std::vector<RegionState> regions) { regions_ = std::move(regions); }

  /// Daily economy only (no RNG). See EconomyParams.
  void apply_economy_day() noexcept;

  /// Treasury → unrest stability only (no RNG). See EconomyParams.
  void apply_stability_day() noexcept;

  /// One discrete day: RNG unrest churn, economy, then stability.
  void advance_day(DeterministicRng& rng) noexcept;

  [[nodiscard]] friend bool operator==(const WorldState& a, const WorldState& b) noexcept {
    return a.countries_ == b.countries_ && a.regions_ == b.regions_;
  }

private:
  std::vector<CountryState> countries_;
  std::vector<RegionState> regions_;
};

} // namespace gsg
