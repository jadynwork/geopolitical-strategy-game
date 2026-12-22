#include "gsg/sim/war_support.hpp"

#include "world_state_detail.hpp"

#include "gsg/sim/forces.hpp"
#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <vector>

namespace gsg {

namespace {

double clamp01(double v) noexcept { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

bool at_war_any(const WorldState& world, std::string_view country) {
  for (const auto& other : world.countries()) {
    if (other.id != country && world.at_war(country, other.id)) return true;
  }
  return false;
}

} // namespace

bool defending_war(const WorldState& world, std::string_view country) {
  for (const auto& g : world.forces().war_goals()) {
    if (g.target == country && world.at_war(g.aggressor, g.target)) return true;
  }
  return false;
}

double war_support(const WorldState& world, std::string_view country) {
  const auto* c = world.find_country(country);
  if (!c) return 0.0;
  const double trust = c->inertia.seeded ? c->inertia.institutional_trust : 0.5;
  const double rally = defending_war(world, country) ? WarSupportParams::k_rally : 0.0;
  return clamp01(WarSupportParams::k_base + WarSupportParams::k_trust * trust + rally -
                 WarSupportParams::k_exhaustion * c->inertia.war_exhaustion);
}

void apply_war_support_day(WorldState& world) {
  std::vector<std::pair<std::string_view, double>> pressure;
  for (const auto& c : world.countries()) {
    if (!at_war_any(world, c.id)) continue;
    const double s = war_support(world, c.id);
    if (s >= WarSupportParams::k_low) continue;
    pressure.emplace_back(c.id, WarSupportParams::k_unrest_per_day *
                                    (1.0 - s / WarSupportParams::k_low) * detail::wartime_strain(c));
  }
  if (pressure.empty()) return;
  for (auto& r : world.regions()) {
    for (const auto& [id, add] : pressure) {
      if (r.country == id) {
        r.unrest = clamp01(r.unrest + add);
        break;
      }
    }
  }
}

} // namespace gsg
