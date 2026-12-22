#include "gsg/warroom/demo.hpp"

#include "gsg/sim/forces.hpp"

#include <algorithm>
#include <vector>

namespace gsg::warroom {

std::size_t pick_site(std::uint32_t key, std::size_t count) noexcept {
  if (count == 0) return 0;
  std::uint64_t z = static_cast<std::uint64_t>(key) + 0x9E3779B97F4A7C15ull;
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
  z ^= z >> 31;
  return static_cast<std::size_t>(z % count);
}

namespace {

void place(Company& c, const std::string& region) {
  c.region = region;
  c.path.clear();
  c.progress_km = 0.0;
  c.training_days = 0;
  c.order = CompanyOrder::Hold;
}

} // namespace

DemoScene stage_demo_scene(Simulation& sim, const std::string& player, const std::string& enemy,
                           const std::string& region) {
  DemoScene out;
  auto& world = sim.world();
  auto& f = world.forces();
  const auto& map = f.map();
  if (!map || !map->find(region)) {
    out.error = "region not in the region map: " + region;
    return out;
  }
  if (!world.set_player_country(player)) {
    out.error = "unknown player country " + player;
    return out;
  }
  world.set_war(player, enemy, true);

  // Gather up to four of the player's companies in the region; buy more if
  // the country starts with fewer.
  const UnitCounts rifles{3, 1, 0, 1, 0, 0};
  const UnitCounts armour{1, 1, 2, 0, 0, 1};
  for (int tries = 0; tries < 4; ++tries) {
    int mine = 0;
    for (const auto& c : f.companies()) mine += c.owner == player ? 1 : 0;
    if (mine >= 4) break;
    (void)purchase_company(world, player, region, tries % 2 == 0 ? armour : rifles);
  }
  std::vector<std::uint32_t> own;
  for (auto& c : f.companies()) {
    if (c.owner != player || own.size() >= 4) continue;
    place(c, region);
    own.push_back(c.id);
  }
  if (own.empty()) {
    out.error = "player has no companies";
    return out;
  }
  // One enemy company walks into the region.
  Company* foe = nullptr;
  for (auto& c : f.companies()) {
    if (c.owner == enemy) {
      foe = &c;
      break;
    }
  }
  if (!foe) {
    std::string where;
    for (const auto& r : world.regions()) {
      if (r.country == enemy) {
        where = r.id;
        break;
      }
    }
    const auto r = purchase_company(world, enemy, where, rifles);
    foe = f.find_company(r.company);
  }
  if (foe) place(*foe, region);
  sim.tick_one_day();
  for (const auto& e : f.engagements()) {
    if (e.awaiting_player) {
      out.engagement = e.id;
      break;
    }
  }
  // A free company gets a move order to the player's southernmost
  // neighbouring region, so its route crosses the view.
  const auto* g = map->find(region);
  std::vector<std::string> targets;
  for (const auto n : g->neighbors) {
    const auto& to = map->regions[n];
    const auto it = std::find_if(world.regions().begin(), world.regions().end(),
                                 [&](const RegionState& r) { return r.id == to.id; });
    if (it != world.regions().end() && it->country == player) targets.push_back(to.id);
  }
  std::sort(targets.begin(), targets.end(), [&](const std::string& a, const std::string& b) {
    return map->find(a)->lat < map->find(b)->lat;
  });
  std::uint32_t mover = 0;
  for (const auto id : own) {
    auto* c = f.find_company(id);
    if (!c || c->engagement != 0) continue;
    for (const auto& to : targets) {
      if (order_move(world, id, to) == ForcesError::None) {
        mover = id;
        break;
      }
    }
    if (mover != 0) break;
  }
  // The player's company in the fight is the one selected (its attack
  // order and the engagement card), else the one on the move.
  out.selected = mover;
  if (const auto* e = f.find_engagement(out.engagement)) {
    const auto* c = f.find_company(e->attacker);
    out.selected = c && c->owner == player ? e->attacker : e->defender != 0 ? e->defender : mover;
  }
  out.ok = true;
  return out;
}

std::uint32_t stage_sector_attack(WorldState& world, WarRoom& room, const DemoScene& scene,
                                  const std::string& region) {
  MapSite contact;
  if (scene.engagement == 0 || !room.engagement_site(scene.engagement, contact)) return 0;
  auto& f = world.forces();
  // Prefer a line company standing idle (armour, mechanised, infantry);
  // the one already marching off keeps its route.
  auto score = [](const Company& c) {
    const auto role = company_role(c.units);
    const int line = role == CompanyRole::Recon || role == CompanyRole::Artillery ? 0 : 2;
    return line + (c.order == CompanyOrder::Move ? 0 : 1);
  };
  Company* pick = nullptr;
  for (auto& c : f.companies()) {
    if (c.owner != world.player_country() || c.region != region || c.engagement != 0 || c.training_days > 0) {
      continue;
    }
    if (!pick || score(c) > score(*pick)) pick = &c;
  }
  if (!pick) return 0;
  const auto id = pick->id;
  if (room.move_to_site(world, id, contact.lat, contact.lon) != ForcesError::None) return 0;
  if (auto* c = f.find_company(id); c && c->site_moving) c->site_progress_km = 0.4 * c->site_leg_km();
  room.select_company(id);
  return id;
}

} // namespace gsg::warroom
