#include "gsg/data/loader.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace {

[[nodiscard]] bool nearly_equal(double a, double b, double eps = 1e-9) {
  return std::fabs(a - b) < eps;
}

gsg::WorldState make_three_country_world() {
  gsg::WorldState world;
  gsg::CountryState a;
  a.id = "aaa";
  a.name = "Alpha";
  a.iso2 = "AA";
  a.capital_region = "aaa_cap";
  a.treasury = 100.0;
  a.army_strength = 0.0;
  gsg::CountryState b;
  b.id = "bbb";
  b.name = "Beta";
  b.iso2 = "BB";
  b.capital_region = "bbb_cap";
  b.treasury = 40.0;
  b.army_strength = 0.0;
  gsg::CountryState c;
  c.id = "ccc";
  c.name = "Gamma";
  c.iso2 = "CC";
  c.capital_region = "ccc_cap";
  c.treasury = 40.0;
  c.army_strength = 0.0;

  auto region = [](const char* id, const char* country) {
    gsg::RegionState r;
    r.id = id;
    r.country = country;
    r.name = id;
    r.population = gsg::EconomyParams::k_default_region_population;
    r.gdp = 1000.0;
    r.food = 1000.0;
    r.energy = 1000.0;
    r.materials = 1000.0;
    return r;
  };

  world.set_countries({a, b, c});
  world.set_regions({region("aaa_cap", "aaa"), region("bbb_cap", "bbb"),
                     region("ccc_cap", "ccc")});
  return world;
}

} // namespace

GSG_TEST(player_actions_from_player_country) {
  auto world = make_three_country_world();
  GSG_EXPECT(world.set_player_country("aaa"));

  GSG_EXPECT(world.apply_player_action(gsg::WorldState::PlayerAction::ImposeSanction, "bbb"));
  GSG_EXPECT(world.sanctioning("aaa", "bbb"));
  GSG_EXPECT(!world.sanctioning("bbb", "aaa"));

  GSG_EXPECT(world.apply_player_action(gsg::WorldState::PlayerAction::LiftSanction, "BB"));
  GSG_EXPECT(!world.sanctioning("aaa", "bbb"));

  const double aaa_before = world.find_country("aaa")->treasury;
  const double bbb_before = world.find_country("bbb")->treasury;
  GSG_EXPECT(world.apply_player_action(gsg::WorldState::PlayerAction::SendAid, "bbb", 10.0));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->treasury, aaa_before - 10.0));
  GSG_EXPECT(nearly_equal(world.find_country("bbb")->treasury, bbb_before + 10.0));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->last_aid_sent, 10.0));
  GSG_EXPECT(nearly_equal(world.find_country("bbb")->last_aid_received, 10.0));

  GSG_EXPECT(world.apply_player_action(gsg::WorldState::PlayerAction::DeclareWar, "ccc"));
  GSG_EXPECT(world.at_war("aaa", "ccc"));
  GSG_EXPECT(world.relation_between("aaa", "ccc") <=
             gsg::EconomyParams::k_relation_hostile_threshold);

  GSG_EXPECT(world.apply_player_action(gsg::WorldState::PlayerAction::MakePeace, "CC"));
  GSG_EXPECT(!world.at_war("aaa", "ccc"));
}

GSG_TEST(player_actions_reject_no_player_and_self_and_missing) {
  auto world = make_three_country_world();
  GSG_EXPECT(world.player_country().empty());

  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::ImposeSanction, "bbb"));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::LiftSanction, "bbb"));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::SendAid, "bbb", 1.0));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::DeclareWar, "bbb"));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::MakePeace, "bbb"));
  GSG_EXPECT(!world.sanctioning("aaa", "bbb"));
  GSG_EXPECT(!world.at_war("aaa", "bbb"));

  GSG_EXPECT(world.set_player_country("bbb"));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::ImposeSanction, "bbb"));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::ImposeSanction, "BB"));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::SendAid, "bbb", 1.0));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::DeclareWar, "bbb"));
  GSG_EXPECT(!world.sanctioning("bbb", "bbb"));
  GSG_EXPECT(!world.at_war("bbb", "bbb"));

  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::ImposeSanction, "zzz"));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::ImposeSanction, ""));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::SendAid, "aaa", -1.0));
}

GSG_TEST(player_actions_save_load_keeps_player_country) {
  auto world = make_three_country_world();
  GSG_EXPECT(world.set_player_country("ccc"));
  GSG_EXPECT(world.apply_player_action(gsg::WorldState::PlayerAction::ImposeSanction, "aaa"));
  GSG_EXPECT(world.apply_player_action(gsg::WorldState::PlayerAction::DeclareWar, "bbb"));

  gsg::Simulation original{};
  {
    gsg::GameClock clock{gsg::CalendarDate{2026, 1, 1}};
    gsg::DeterministicRng rng{0x514A4E41ULL};
    original.replace_state(std::move(clock), std::move(rng), std::move(world));
  }
  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("player_country=ccc") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored.world().player_country() == "ccc");
  GSG_EXPECT(restored.world().sanctioning("ccc", "aaa"));
  GSG_EXPECT(restored.world().at_war("ccc", "bbb"));

  // New game can set player country; default remains none.
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    gsg::Simulation sim{};
    sim.load_world_data(*result.world);
    GSG_EXPECT(sim.world().player_country().empty());
    GSG_EXPECT(sim.world().set_player_country(result.world->countries.front().id));
    GSG_EXPECT(!sim.world().player_country().empty());
  }
}
