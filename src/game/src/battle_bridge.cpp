#include "gsg/game/battle_bridge.hpp"

#include "gsg/game/play_pages.hpp"
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/equipment.hpp"
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/laws.hpp"
#include "gsg/sim/macro.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/text/utf8.hpp"
#include "gsg/ui/cause_list.hpp"
#include "gsg/ui/stat_label.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <numeric>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg::game {

gsg::tactical::ForceDesc to_force_desc(const gsg::ForceSide& side) {
  gsg::tactical::ForceDesc f;
  f.company_id = side.company != 0 ? std::to_string(side.company) : std::string{};
  f.country_id = side.country;
  f.display_name = side.name;
  f.troops = std::max(1, side.troops);
  f.vehicles = std::max(0, side.vehicles);
  // Training times equipment: better gear aims and protects better (D-055).
  f.quality01 = static_cast<float>(std::clamp(side.quality01 * side.gear_quality, 0.0, 1.0));
  f.morale01 = static_cast<float>(std::clamp(side.morale01, 0.0, 1.0));
  // The company's named lead squad, wounds and experience carried over from
  // its last battle (fix log item 7).
  for (const auto& m : side.lead_squad) {
    gsg::tactical::SquadMember t;
    t.name = m.name;
    t.role = static_cast<gsg::tactical::UnitRole>(
        std::min<int>(m.role, static_cast<int>(gsg::tactical::UnitRole::Vehicle)));
    t.health01 = static_cast<float>(std::clamp(m.health01, 0.0, 1.0));
    t.experience01 = static_cast<float>(std::clamp(m.experience01, 0.0, 1.0));
    f.lead_squad.push_back(std::move(t));
  }
  // The company's own units and veterans (fix log item 6). A garrison has
  // no unit list, so its mix stays unknown.
  auto n = [&](gsg::UnitKind k) { return static_cast<int>(side.units[static_cast<std::size_t>(k)]); };
  f.mix.rifle = n(gsg::UnitKind::Rifle);
  f.mix.mechanized = n(gsg::UnitKind::Mechanized);
  f.mix.tank = n(gsg::UnitKind::Tank);
  f.mix.recon = n(gsg::UnitKind::Recon);
  f.mix.artillery = n(gsg::UnitKind::Artillery);
  f.mix.antitank = n(gsg::UnitKind::AntiTank);
  f.experience01 = static_cast<float>(std::clamp(side.experience01, 0.0, 1.0));
  return f;
}

gsg::tactical::EngagementSetup to_battle_setup(const gsg::EngagementInput& in,
                                               const gsg::RegionGeo* geo) {
  gsg::tactical::EngagementSetup s;
  s.engagement_id = std::to_string(in.id);
  s.region_id = in.region;
  // The title names the state or province the fight is in.
  s.sector_name = in.region_name.empty() ? in.region : in.region_name;
  // In a civil war it is fought in one of its towns.
  // "Kumo, Gombe", but "Gombe rail yards" says the region already.
  if (!in.place.empty()) {
    const bool named = !in.region_name.empty() && in.place.rfind(in.region_name, 0) == 0;
    s.sector_name = named ? in.place : in.place + ", " + s.sector_name;
  }
  switch (in.terrain) {
  case gsg::Terrain::Urban: s.terrain = gsg::tactical::Terrain::Urban; break;
  case gsg::Terrain::Desert: s.terrain = gsg::tactical::Terrain::Desert; break;
  case gsg::Terrain::Forest: s.terrain = gsg::tactical::Terrain::Forest; break;
  case gsg::Terrain::Mountain: s.terrain = gsg::tactical::Terrain::Mountain; break;
  default: s.terrain = gsg::tactical::Terrain::Plains; break;
  }
  // Pick the battlefield biome (arctic, jungle, industrial...) from geography.
  if (geo != nullptr) {
    s.terrain = gsg::tactical::refine_biome(
        s.terrain, geo->lat,
        geo->deposits[static_cast<std::size_t>(gsg::ResourceKind::Minerals)],
        geo->deposits[static_cast<std::size_t>(gsg::ResourceKind::Timber)]);
  }
  // Rail yards are warehouses and sidings whatever the climate.
  if (in.place.find("rail yards") != std::string::npos) {
    s.terrain = gsg::tactical::Terrain::Industrial;
  }
  s.seed = in.seed != 0 ? in.seed : 1;
  s.attacker = to_force_desc(in.attacker);
  s.defender = to_force_desc(in.defender);
  s.player_is_attacker = in.player_is_attacker;
  return s;
}

// A free tactical view of `region` with no engagement: the player's company
// there (or a patrol of the player's army) on the region's ground, no enemy.
gsg::tactical::EngagementSetup patrol_setup(const gsg::WorldState& world,
                                            const std::string& region,
                                            const gsg::RegionGeo* geo,
                                            std::uint64_t seed) {
  gsg::tactical::EngagementSetup s = gsg::tactical::make_sample_setup(seed);
  s.patrol = true;
  s.engagement_id.clear();
  s.region_id = region;
  s.player_is_attacker = true;
  std::string name = region;
  for (const auto& r : world.regions()) {
    if (r.id == region) {
      name = r.name.empty() ? r.id : r.name;
      break;
    }
  }
  s.sector_name = name;
  gsg::tactical::Terrain base = gsg::tactical::Terrain::Plains;
  if (geo != nullptr) {
    switch (geo->terrain) {
    case gsg::Terrain::Urban: base = gsg::tactical::Terrain::Urban; break;
    case gsg::Terrain::Desert: base = gsg::tactical::Terrain::Desert; break;
    case gsg::Terrain::Forest: base = gsg::tactical::Terrain::Forest; break;
    case gsg::Terrain::Mountain: base = gsg::tactical::Terrain::Mountain; break;
    default: break;
    }
    base = gsg::tactical::refine_biome(
        base, geo->lat, geo->deposits[static_cast<std::size_t>(gsg::ResourceKind::Minerals)],
        geo->deposits[static_cast<std::size_t>(gsg::ResourceKind::Timber)]);
  }
  s.terrain = base;
  const std::string& player = world.player_country();
  s.attacker.country_id = player;
  s.attacker.company_id.clear();
  if (const auto* c = world.find_country(player)) {
    s.attacker.display_name = c->name + " Patrol";
  }
  // Prefer the strongest of the player's companies standing in the region.
  const gsg::Company* best = nullptr;
  for (const auto& c : world.forces().companies()) {
    if (c.owner == player && c.region == region && (best == nullptr || c.troops > best->troops)) {
      best = &c;
    }
  }
  if (best != nullptr) {
    s.attacker.company_id = std::to_string(best->id);
    s.attacker.display_name = best->name;
    s.attacker.troops = std::max(1, best->troops);
    s.attacker.vehicles = std::max(0, best->vehicles);
    s.attacker.quality01 = static_cast<float>(
        std::clamp(best->experience * gsg::company_gear_quality(world, *best), 0.0, 1.0));
    s.attacker.morale01 = static_cast<float>(std::clamp(best->morale, 0.0, 1.0));
  }
  s.defender.troops = 0;
  s.defender.vehicles = 0;
  return s;
}

gsg::EngagementOutcome to_outcome(const gsg::tactical::EngagementResult& r) {
  gsg::EngagementOutcome o;
  switch (r.outcome) {
  case gsg::tactical::Outcome::AttackerWon: o.winner = gsg::EngagementWinner::Attacker; break;
  case gsg::tactical::Outcome::DefenderWon: o.winner = gsg::EngagementWinner::Defender; break;
  default: o.winner = gsg::EngagementWinner::Inconclusive; break;
  }
  o.attacker_killed = r.attacker_killed;
  o.attacker_wounded = r.attacker_wounded;
  o.defender_killed = r.defender_killed;
  o.defender_wounded = r.defender_wounded;
  o.attacker_vehicles_lost = r.attacker_vehicles_lost;
  o.defender_vehicles_lost = r.defender_vehicles_lost;
  o.territory_secured01 = static_cast<double>(r.territory_secured01);
  o.played_manually = true;
  // Fix log item 7: experience, damage and the lead squad go back too.
  o.attacker_experience_gain = static_cast<double>(r.attacker_experience_gain);
  o.defender_experience_gain = static_cast<double>(r.defender_experience_gain);
  o.damage01 = static_cast<double>(r.damage01);
  std::vector<gsg::SquadMember> squad;
  for (const auto& m : r.lead_squad) {
    squad.push_back({m.name, static_cast<std::uint8_t>(m.role),
                     static_cast<double>(m.health01), static_cast<double>(m.experience01)});
  }
  if (r.lead_squad_is_attacker) {
    o.attacker_squad_known = true;
    o.attacker_squad = std::move(squad);
  } else {
    o.defender_squad_known = true;
    o.defender_squad = std::move(squad);
  }
  return o;
}

} // namespace gsg::game
