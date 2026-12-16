#pragma once

#include "gsg/data/types.hpp"
#include "gsg/sim/rng.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace gsg {

/// Live country entity. Fields mirror loaded content; no invented statistics.
struct CountryState {
  std::string id;
  std::string name;
  std::string iso2;
  std::string capital_region;

  [[nodiscard]] friend bool operator==(const CountryState& a, const CountryState& b) noexcept {
    return a.id == b.id && a.name == b.name && a.iso2 == b.iso2 &&
           a.capital_region == b.capital_region;
  }
};

/// Live region entity. `country` is the owning country id. `unrest` is the
/// placeholder numeric field from content data (not a researched figure).
struct RegionState {
  std::string id;
  std::string country;
  std::string name;
  double unrest{0.0}; ///< Placeholder seed in [0, 1]

  [[nodiscard]] friend bool operator==(const RegionState& a, const RegionState& b) noexcept {
    return a.id == b.id && a.country == b.country && a.name == b.name && a.unrest == b.unrest;
  }
};

/// Runtime world snapshot owned by the simulation.
class WorldState {
public:
  WorldState() = default;

  /// Copy identifiers and placeholder numeric fields from loaded content.
  static WorldState from_world_data(const data::WorldData& data);

  [[nodiscard]] const std::vector<CountryState>& countries() const noexcept { return countries_; }
  [[nodiscard]] const std::vector<RegionState>& regions() const noexcept { return regions_; }
  [[nodiscard]] std::vector<CountryState>& countries() noexcept { return countries_; }
  [[nodiscard]] std::vector<RegionState>& regions() noexcept { return regions_; }

  [[nodiscard]] std::size_t country_count() const noexcept { return countries_.size(); }
  [[nodiscard]] std::size_t region_count() const noexcept { return regions_.size(); }

  void clear() noexcept {
    countries_.clear();
    regions_.clear();
  }

  void set_countries(std::vector<CountryState> countries) { countries_ = std::move(countries); }
  void set_regions(std::vector<RegionState> regions) { regions_ = std::move(regions); }

  /// One discrete day of placeholder world evolution (deterministic given rng).
  /// Applies a tiny unrest seed churn per region in stable vector order.
  /// This is not rebellion, politics, or economy — only enough motion to prove
  /// the live world advances with the clock for a given seed.
  void advance_day(DeterministicRng& rng) noexcept;

  [[nodiscard]] friend bool operator==(const WorldState& a, const WorldState& b) noexcept {
    return a.countries_ == b.countries_ && a.regions_ == b.regions_;
  }

private:
  std::vector<CountryState> countries_;
  std::vector<RegionState> regions_;
};

} // namespace gsg
