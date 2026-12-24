// Missiles launched from the depots (missiles.hpp, D-070).
#include "gsg/sim/equipment.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/missiles.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <string>

namespace {

using gsg::MissileBlock;

/// aaa and bbb share a border at aaa_2 and bbb_2. bbb_mid is about 900 km from
/// aaa_2, and bbb_far is on the other side of the world.
gsg::WorldState make_world() {
  gsg::WorldState world;
  const auto country = [](const char* id) {
    gsg::CountryState c;
    c.id = id;
    c.name = id;
    c.capital_region = std::string(id) + "_2";
    c.treasury = 100.0;
    c.army_strength = 10.0;
    c.readiness = 0.6;
    c.inertia.seeded = true;
    return c;
  };
  const auto region = [](const char* id, const char* owner) {
    gsg::RegionState r;
    r.id = id;
    r.country = owner;
    r.name = id;
    r.population = 1.0e6;
    r.infrastructure = 0.5;
    r.gdp = 100.0;
    return r;
  };
  world.set_countries({country("aaa"), country("bbb")});
  world.set_regions({region("aaa_2", "aaa"), region("bbb_2", "bbb"), region("bbb_mid", "bbb"),
                     region("bbb_far", "bbb")});
  world.forces().set_map(gsg::parse_region_map(
      "region_id,lat,lon,area_km2,terrain,neighbors,oil,gas,minerals,farmland,timber\n"
      "aaa_2,0,0,20000,plains,bbb_2,0,0,0,0,0\n"
      "bbb_2,0,5,20000,plains,aaa_2;bbb_mid,0,0,0,0,0\n"
      "bbb_mid,0,8,20000,plains,bbb_2,0,0,0,0,0\n"
      "bbb_far,0,120,20000,plains,,0,0,0,0,0\n"));
  gsg::Company c;
  c.id = 7;
  c.owner = "bbb";
  c.name = "1st Tank Company";
  c.region = "bbb_2";
  c.units[static_cast<std::size_t>(gsg::UnitKind::Tank)] = 5;
  c.troops = c.full_troops();
  c.vehicles = c.full_vehicles();
  world.forces().companies().push_back(c);
  return world;
}

const gsg::RegionState& region(const gsg::WorldState& w, std::string_view id) {
  for (const auto& r : w.regions()) {
    if (r.id == id) return r;
  }
  return w.regions().front();
}

} // namespace

GSG_TEST(missiles_need_stock_war_and_reach) {
  auto w = make_world();
  const auto why = [&](const char* item, const char* at) {
    return gsg::missile_blocked(w, "aaa", item, at);
  };
  GSG_EXPECT(why("smart_missiles", "bbb_2") == MissileBlock::NotAtWar);
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  GSG_EXPECT(why("smart_missiles", "bbb_2") == MissileBlock::NoneSpare);
  GSG_EXPECT(gsg::add_to_arsenal(w, "aaa", "smart_missiles", 1, true));
  GSG_EXPECT(gsg::add_to_arsenal(w, "aaa", "guided_rockets", 1, true));
  // The neighbour is in reach though its centre is 550 km away.
  GSG_EXPECT(why("smart_missiles", "bbb_2") == MissileBlock::None);
  GSG_EXPECT(why("smart_missiles", "bbb_mid") == MissileBlock::OutOfReach);
  GSG_EXPECT(why("guided_rockets", "bbb_mid") == MissileBlock::None);
  GSG_EXPECT(why("guided_rockets", "bbb_far") == MissileBlock::OutOfReach);
  GSG_EXPECT(why("guided_rockets", "aaa_2") == MissileBlock::OwnRegion);
  GSG_EXPECT(why("guided_rockets", "nowhere") == MissileBlock::NoTarget);
  GSG_EXPECT(why("modern_tanks", "bbb_2") == MissileBlock::NotAMissile);
  // A blocked launch costs nothing.
  const auto before = w;
  GSG_EXPECT(gsg::launch_missiles(w, "aaa", "guided_rockets", "bbb_far").block ==
             MissileBlock::OutOfReach);
  GSG_EXPECT(w == before);
  // A company brings the target into reach.
  auto scout = w.forces().companies().front();
  scout.id = 8;
  scout.owner = "aaa";
  scout.region = "bbb_far";
  w.forces().companies().push_back(scout);
  GSG_EXPECT(why("smart_missiles", "bbb_far") == MissileBlock::None);
}

GSG_TEST(missiles_use_a_set_and_hurt_the_company) {
  auto w = make_world();
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  GSG_EXPECT(gsg::add_to_arsenal(w, "aaa", "smart_missiles", 20, true));
  const auto was = w.forces().companies().front();
  const auto hit = gsg::launch_missiles(w, "aaa", "smart_missiles", "bbb_2");
  const auto& now = w.forces().companies().front();
  GSG_EXPECT(hit.block == MissileBlock::None && hit.company == "1st Tank Company");
  GSG_EXPECT(gsg::arsenal_sets(w, "aaa", "smart_missiles") == 19);
  GSG_EXPECT(hit.killed > 0 && hit.wounded > 0 && hit.vehicles > 0);
  GSG_EXPECT(now.troops == was.troops - hit.killed - hit.wounded);
  GSG_EXPECT(now.wounded == hit.wounded && now.vehicles == was.vehicles - hit.vehicles);
  GSG_EXPECT(w.find_country("bbb")->army_strength < 10.0);
  GSG_EXPECT(w.find_country("bbb")->inertia.war_exhaustion > 0.0);
  // However many follow, troops have to finish it.
  for (int i = 0; i < 19; ++i) (void)gsg::launch_missiles(w, "aaa", "smart_missiles", "bbb_2");
  GSG_EXPECT(gsg::arsenal_sets(w, "aaa", "smart_missiles") == 0);
  GSG_EXPECT(now.strength01() >= gsg::ForcesParams::k_disband_strength);
  GSG_EXPECT(gsg::launch_missiles(w, "aaa", "smart_missiles", "bbb_2").block ==
             MissileBlock::NoneSpare);
}

GSG_TEST(missiles_wreck_the_region_and_hit_the_garrison) {
  auto w = make_world();
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  GSG_EXPECT(gsg::add_to_arsenal(w, "aaa", "guided_rockets", 2, true));
  const auto first = gsg::launch_missiles(w, "aaa", "guided_rockets", "bbb_mid");
  GSG_EXPECT(first.company.empty() && first.killed > 0 && first.vehicles == 0);
  GSG_EXPECT(region(w, "bbb_mid").war_damage > 0.0 && region(w, "bbb_mid").gdp < 100.0);
  GSG_EXPECT(region(w, "bbb_mid").infrastructure < 0.5);
  GSG_EXPECT(region(w, "bbb_2").war_damage == 0.0);
  // The second finds less left to wreck.
  const auto second = gsg::launch_missiles(w, "aaa", "guided_rockets", "bbb_mid");
  GSG_EXPECT(second.damage01 > 0.0 && second.damage01 < first.damage01);
}
