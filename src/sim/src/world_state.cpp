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
    world.countries_.push_back(std::move(live));
  }

  world.regions_.reserve(data.regions.size());
  for (const auto& r : data.regions) {
    RegionState live;
    live.id = r.id;
    live.country = r.country;
    live.name = r.name;
    live.unrest = clamp01(r.unrest);
    world.regions_.push_back(std::move(live));
  }
  return world;
}

void WorldState::advance_day(DeterministicRng& rng) noexcept {
  // Placeholder daily churn: ±0.001 unrest from a uniform [0,1) draw, clamped.
  constexpr double k_span = 0.002;
  for (auto& region : regions_) {
    const double unit = static_cast<double>(rng.next_u32()) * (1.0 / 4294967296.0);
    const double delta = (unit - 0.5) * k_span;
    region.unrest = clamp01(region.unrest + delta);
  }
}

} // namespace gsg
