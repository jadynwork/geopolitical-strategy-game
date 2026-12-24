// Missiles fired from the depots (missiles.hpp, D-070).
#include "gsg/sim/missiles.hpp"

#include "forces_detail.hpp"
#include "gsg/sim/equipment.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <cmath>

namespace gsg {

namespace {

using MP = MissileParams;

[[nodiscard]] double share01(double v) noexcept { return std::clamp(v, 0.0, 1.0); }

[[nodiscard]] const RegionState* region_of(const WorldState& w, std::string_view id) noexcept {
  for (const auto& r : w.regions()) {
    if (r.id == id) return &r;
  }
  return nullptr;
}

/// Whether `from` holds a region, or has a company standing, close enough.
[[nodiscard]] bool in_reach(const WorldState& w, std::string_view from, std::string_view region,
                            double range_km) {
  const auto& map = w.forces().map();
  const auto* goal = map ? map->find(region) : nullptr;
  if (!goal) return false;
  const auto near = [&](std::string_view id) {
    const auto at = map->index(id);
    if (at == k_no_region) return false;
    return id == region ||
           std::find(goal->neighbors.begin(), goal->neighbors.end(), at) != goal->neighbors.end() ||
           region_distance_km(map->regions[at], *goal) <= range_km;
  };
  const auto& regions = w.regions();
  const auto& companies = w.forces().companies();
  return std::any_of(regions.begin(), regions.end(),
                     [&](const RegionState& r) { return r.country == from && near(r.id); }) ||
         std::any_of(companies.begin(), companies.end(),
                     [&](const Company& c) { return c.owner == from && near(c.region); });
}

} // namespace

bool is_missile(std::string_view item) noexcept {
  return std::find(k_missile_items.begin(), k_missile_items.end(), item) != k_missile_items.end();
}

MissileBlock missile_blocked(const WorldState& world, std::string_view from, std::string_view item,
                             std::string_view region) {
  if (!is_missile(item)) return MissileBlock::NotAMissile;
  const auto* goal = region_of(world, region);
  if (!goal || goal->country.empty() || !world.find_country(from)) return MissileBlock::NoTarget;
  if (goal->country == from) return MissileBlock::OwnRegion;
  if (!world.at_war(from, goal->country)) return MissileBlock::NotAtWar;
  if (arsenal_sets(world, from, item) < 1) return MissileBlock::NoneSpare;
  const double range = item == k_missile_items[0] ? MP::k_smart_range_km : MP::k_rocket_range_km;
  return in_reach(world, from, region, range) ? MissileBlock::None : MissileBlock::OutOfReach;
}

MissileResult launch_missiles(WorldState& world, std::string_view from, std::string_view item,
                              std::string_view region) {
  MissileResult res;
  res.block = missile_blocked(world, from, item, region);
  if (res.block != MissileBlock::None) return res;
  const bool smart = item == k_missile_items[0];
  const std::string where(region);
  (void)take_from_arsenal(world, from, item, 1);
  const auto* goal = region_of(world, where);
  res.holder = goal->country;

  Company* mark = nullptr;
  for (auto& c : world.forces().companies()) {
    if (c.region != where || c.troops <= 0 || !world.at_war(from, c.owner)) continue;
    if (!mark || c.troops > mark->troops) mark = &c;
  }
  const double losses = share01(smart ? MP::k_smart_losses : MP::k_rocket_losses);
  int men = 0;
  if (mark) {
    // Enough men stay for the company to go on: missiles alone finish nobody.
    const int stay = static_cast<int>(
        std::ceil(ForcesParams::k_disband_strength * mark->full_troops()));
    men = std::clamp(static_cast<int>(std::lround(losses * mark->troops)), 0,
                     std::max(0, mark->troops - stay));
    res.company = mark->name;
    res.vehicles = static_cast<int>(std::ceil(losses * std::max(0, mark->vehicles)));
  } else {
    men = static_cast<int>(std::lround(losses * detail::garrison_troops(world, *goal)));
  }
  res.killed = static_cast<int>(std::lround(share01(MP::k_killed_share) * men));
  res.wounded = men - res.killed;
  detail::strike_troops(world, mark ? mark->owner : res.holder, mark, res.killed, res.wounded,
                        res.vehicles);
  // Ruins can't be wrecked again.
  res.damage01 = share01(smart ? MP::k_smart_damage : MP::k_rocket_damage) *
                 (1.0 - share01(goal->war_damage));
  detail::strike_region(world, where, res.damage01);
  return res;
}

} // namespace gsg
