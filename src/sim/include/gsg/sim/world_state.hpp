#pragma once

#include "gsg/data/types.hpp"
#include "gsg/sim/rng.hpp"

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
///   2) economy + tax + public spending (see below)
///   3) stability link from treasury → unrest
///   4) rebellion tracking from final unrest
///
/// Gross regional output (unchanged base):
///   base(C) = Σ_{owned R} R.production * (1.0 - R.unrest)
///
/// Tax (tax_rate T in [0, 1], default 0.5):
///   income(C) = base(C) * (T / k_default_tax_rate)
///     so at the default T=0.5, income equals base (prior behavior).
///   tax_pressure = k_tax_unrest_pressure * (T - k_default_tax_rate)
///     applied to each owned region (higher tax → more unrest; lower → less).
///
/// Public spending (spending_level S in [0, 1], default 0.5):
///   upkeep(C)       = k_upkeep_per_region * owned
///   public_spend(C) = k_public_spend_per_region * S * owned
///   treasury        = max(0, treasury + income - upkeep - public_spend)
///   unrest_relief   = k_spend_unrest_relief * max(0, S - k_default_spending)
///
/// Stability (after economy):
///   if treasury == 0: unrest += k_broke_unrest_raise
///   if treasury  > 0: unrest drifts toward baseline_unrest by ≤ k_stable_unrest_recover
///   unrest always clamped to [0, 1]
///
/// Rebellion (after stability; placeholder — no battles / ownership change):
///   if unrest >= k_rebellion_unrest_threshold: high_unrest_days += 1
///   else: high_unrest_days = 0
///   if high_unrest_days >= k_rebellion_days_required: rebelling = true
///   once rebelling, stays rebelling (no end path yet)
struct EconomyParams {
  static constexpr double k_placeholder_initial_treasury = 100.0;
  static constexpr double k_placeholder_region_production = 10.0;
  static constexpr double k_placeholder_upkeep_per_region = 2.0;
  static constexpr double k_placeholder_broke_unrest_raise = 0.01;
  static constexpr double k_placeholder_stable_unrest_recover = 0.0005;
  static constexpr double k_default_spending_level = 0.5;
  static constexpr double k_placeholder_public_spend_per_region = 3.0;
  static constexpr double k_placeholder_spend_unrest_relief = 0.004;
  static constexpr double k_default_tax_rate = 0.5;
  static constexpr double k_placeholder_tax_unrest_pressure = 0.004;
  static constexpr double k_rebellion_unrest_threshold = 0.8;
  static constexpr std::uint32_t k_rebellion_days_required = 30;
};

/// Live country entity.
struct CountryState {
  std::string id;
  std::string name;
  std::string iso2;
  std::string capital_region;
  double treasury{EconomyParams::k_placeholder_initial_treasury};
  double spending_level{EconomyParams::k_default_spending_level};
  double tax_rate{EconomyParams::k_default_tax_rate};

  [[nodiscard]] friend bool operator==(const CountryState& a, const CountryState& b) noexcept {
    return a.id == b.id && a.name == b.name && a.iso2 == b.iso2 &&
           a.capital_region == b.capital_region && a.treasury == b.treasury &&
           a.spending_level == b.spending_level && a.tax_rate == b.tax_rate;
  }
};

struct RegionState {
  std::string id;
  std::string country;
  std::string name;
  double unrest{0.0};
  double baseline_unrest{0.0};
  double production{EconomyParams::k_placeholder_region_production};
  std::uint32_t high_unrest_days{0};
  bool rebelling{false};

  [[nodiscard]] friend bool operator==(const RegionState& a, const RegionState& b) noexcept {
    return a.id == b.id && a.country == b.country && a.name == b.name && a.unrest == b.unrest &&
           a.baseline_unrest == b.baseline_unrest && a.production == b.production &&
           a.high_unrest_days == b.high_unrest_days && a.rebelling == b.rebelling;
  }
};

class WorldState {
public:
  WorldState() = default;

  static WorldState from_world_data(const data::WorldData& data);

  [[nodiscard]] const std::vector<CountryState>& countries() const noexcept { return countries_; }
  [[nodiscard]] const std::vector<RegionState>& regions() const noexcept { return regions_; }
  [[nodiscard]] std::vector<CountryState>& countries() noexcept { return countries_; }
  [[nodiscard]] std::vector<RegionState>& regions() noexcept { return regions_; }

  [[nodiscard]] std::size_t country_count() const noexcept { return countries_.size(); }
  [[nodiscard]] std::size_t region_count() const noexcept { return regions_.size(); }

  [[nodiscard]] const CountryState* find_country(std::string_view id) const noexcept;
  [[nodiscard]] CountryState* find_country(std::string_view id) noexcept;

  bool set_spending_level(std::string_view country_id, double level) noexcept;
  bool set_tax_rate(std::string_view country_id, double rate) noexcept;

  void clear() noexcept {
    countries_.clear();
    regions_.clear();
  }

  void set_countries(std::vector<CountryState> countries) { countries_ = std::move(countries); }
  void set_regions(std::vector<RegionState> regions) { regions_ = std::move(regions); }

  void apply_economy_day() noexcept;
  void apply_stability_day() noexcept;
  void apply_rebellion_day() noexcept;
  void advance_day(DeterministicRng& rng) noexcept;

  [[nodiscard]] friend bool operator==(const WorldState& a, const WorldState& b) noexcept {
    return a.countries_ == b.countries_ && a.regions_ == b.regions_;
  }

private:
  std::vector<CountryState> countries_;
  std::vector<RegionState> regions_;
};

} // namespace gsg
