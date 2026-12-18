#include "gsg/tactical/engagement.hpp"

#include "gsg/tactical/battle.hpp"

namespace gsg::tactical {

const char* role_name(UnitRole role) noexcept {
  switch (role) {
    case UnitRole::Lead: return "LEAD";
    case UnitRole::Rifleman: return "RIFLEMAN";
    case UnitRole::Heavy: return "HEAVY";
    case UnitRole::Medic: return "MEDIC";
    case UnitRole::Marksman: return "MARKSMAN";
    case UnitRole::Assault: return "ASSAULT";
    case UnitRole::AntiTank: return "AT";
    case UnitRole::Vehicle: return "MOBILE FIRE";
  }
  return "";
}

const char* terrain_name(Terrain terrain) noexcept {
  switch (terrain) {
    case Terrain::Urban: return "URBAN";
    case Terrain::Desert: return "DESERT";
    case Terrain::Forest: return "FOREST";
    case Terrain::Plains: return "FARMLAND";
    case Terrain::Mountain: return "MOUNTAIN";
    case Terrain::Industrial: return "INDUSTRIAL";
    case Terrain::Jungle: return "JUNGLE";
    case Terrain::Arctic: return "ARCTIC";
    case Terrain::Coast: return "COAST";
  }
  return "";
}

Terrain refine_biome(Terrain base, double lat, double minerals01, double timber01,
                     bool coastal) noexcept {
  const double a = lat < 0.0 ? -lat : lat;
  if (a >= 63.0 || (base == Terrain::Mountain && a >= 55.0)) {
    return Terrain::Arctic;
  }
  switch (base) {
    case Terrain::Forest:
      return a < 18.0 ? Terrain::Jungle : Terrain::Forest;
    case Terrain::Plains:
      if (a < 15.0 && timber01 > 0.25) {
        return Terrain::Jungle;
      }
      if (a >= 35.0 && minerals01 > 0.55) {
        return Terrain::Industrial;
      }
      return coastal ? Terrain::Coast : Terrain::Plains;
    case Terrain::Urban:
      // Temperate cities are brick and concrete; hot-climate towns mud-brick.
      return a >= 38.0 ? Terrain::Industrial : Terrain::Urban;
    case Terrain::Desert:
      return coastal ? Terrain::Coast : Terrain::Desert;
    default:
      return base;
  }
}

EngagementResult auto_resolve(const EngagementSetup& setup) {
  Battle battle{setup};
  battle.auto_resolve_remaining();
  return battle.result(false);
}

EngagementSetup make_sample_setup(std::uint64_t seed) {
  EngagementSetup s;
  s.engagement_id = "sample-gao-b4";
  s.region_id = "MLI-GAO";
  s.sector_name = "BATTLE OF GAO // SECTOR B-4";
  s.terrain = Terrain::Urban;
  s.seed = seed;
  s.attacker.company_id = "AFG-3";
  s.attacker.country_id = "AFG";
  s.attacker.display_name = "3rd Infantry Company";
  s.attacker.troops = 120;
  s.attacker.vehicles = 8;
  s.attacker.quality01 = 0.6f;
  s.attacker.morale01 = 0.75f;
  s.defender.company_id = "";
  s.defender.country_id = "REB";
  s.defender.display_name = "Rebel Insurgent Militia";
  s.defender.troops = 150;
  s.defender.vehicles = 1;
  s.defender.quality01 = 0.35f;
  s.defender.morale01 = 0.5f;
  s.player_is_attacker = true;
  return s;
}

}  // namespace gsg::tactical
