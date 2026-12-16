#include "gsg/sim/world_state.hpp"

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

} // namespace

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
    // Sample .gsd has no production field; use a clearly named placeholder.
    live.production = EconomyParams::k_placeholder_region_production;
    world.regions_.push_back(std::move(live));
  }
  return world;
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

void WorldState::apply_economy_day() noexcept {
  // Deterministic: countries in vector order; regions scanned in vector order.
  for (auto& country : countries_) {
    double income = 0.0;
    std::size_t owned = 0;
    for (const auto& region : regions_) {
      if (region.country != country.id) {
        continue;
      }
      ++owned;
      const double unrest = clamp01(region.unrest);
      income += region.production * (1.0 - unrest);
    }
    const double upkeep =
        EconomyParams::k_placeholder_upkeep_per_region * static_cast<double>(owned);
    country.treasury = clamp_low_zero(country.treasury + income - upkeep);
  }
}

void WorldState::apply_stability_day() noexcept {
  // After economy: broke → raise unrest; solvent → drift toward baseline.
  for (const auto& country : countries_) {
    const bool broke = country.treasury == 0.0;
    for (auto& region : regions_) {
      if (region.country != country.id) {
        continue;
      }
      if (broke) {
        region.unrest =
            clamp01(region.unrest + EconomyParams::k_placeholder_broke_unrest_raise);
      } else {
        const double baseline = clamp01(region.baseline_unrest);
        const double step = EconomyParams::k_placeholder_stable_unrest_recover;
        const double delta = baseline - region.unrest;
        if (delta > 0.0) {
          region.unrest = clamp01(region.unrest + (delta < step ? delta : step));
        } else if (delta < 0.0) {
          const double down = -delta;
          region.unrest = clamp01(region.unrest - (down < step ? down : step));
        }
      }
    }
  }
}

void WorldState::advance_day(DeterministicRng& rng) noexcept {
  // Placeholder daily unrest churn: ±0.001 from a uniform [0,1) draw, clamped.
  constexpr double k_span = 0.002;
  for (auto& region : regions_) {
    const double unit = static_cast<double>(rng.next_u32()) * (1.0 / 4294967296.0);
    const double delta = (unit - 0.5) * k_span;
    region.unrest = clamp01(region.unrest + delta);
  }
  apply_economy_day();
  apply_stability_day();
}

} // namespace gsg
