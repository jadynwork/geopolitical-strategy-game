#include "gsg/data/loader.hpp"
#include "gsg/sim/report.hpp"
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
  a.treasury = 50.0;
  a.army_strength = 0.0;
  gsg::CountryState b;
  b.id = "bbb";
  b.name = "Beta";
  b.iso2 = "BB";
  b.capital_region = "bbb_cap";
  b.treasury = 20.0;
  b.army_strength = 0.0;
  gsg::CountryState c;
  c.id = "ccc";
  c.name = "Gamma";
  c.iso2 = "CC";
  c.capital_region = "ccc_cap";
  c.treasury = 20.0;
  c.army_strength = 0.0;

  auto region = [](const char* id, const char* country, double food) {
    gsg::RegionState r;
    r.id = id;
    r.country = country;
    r.name = id;
    r.population = gsg::EconomyParams::k_default_region_population;
    r.production = 0.0;
    r.food = food;
    r.energy = 1000.0;
    r.materials = 1000.0;
    return r;
  };

  world.set_countries({a, b, c});
  world.set_regions({region("aaa_cap", "aaa", 0.0), region("bbb_cap", "bbb", 500.0),
                     region("ccc_cap", "ccc", 500.0)});
  return world;
}

} // namespace

GSG_TEST(war_default_new_game_none) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    gsg::Simulation sim{};
    sim.load_world_data(*result.world);
    for (char w : sim.world().wars()) {
      GSG_EXPECT(w == 0);
    }
    sim.tick_one_day();
    for (char w : sim.world().wars()) {
      GSG_EXPECT(w == 0);
    }
  }
}

GSG_TEST(war_declare_mutual_blocks_trade) {
  auto world = make_three_country_world();
  GSG_EXPECT(world.set_war("aaa", "bbb", true));
  GSG_EXPECT(world.at_war("aaa", "bbb"));
  GSG_EXPECT(world.at_war("bbb", "aaa"));
  GSG_EXPECT(nearly_equal(world.relation_between("aaa", "bbb"),
                          gsg::EconomyParams::k_relation_hostile_threshold));

  world.apply_international_trade_day();
  GSG_EXPECT(nearly_equal(world.regions()[1].food, 500.0)); // bbb untouched
  GSG_EXPECT(nearly_equal(world.regions()[0].food, 100.0)); // bought from ccc
  GSG_EXPECT(nearly_equal(world.countries()[1].last_food_exported, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[2].last_food_exported, 100.0));
}

GSG_TEST(war_rejects_self) {
  auto world = make_three_country_world();
  GSG_EXPECT(!world.set_war("aaa", "aaa", true));
  GSG_EXPECT(!world.at_war("aaa", "aaa"));
}

GSG_TEST(war_ends_alliance_sets_hostility) {
  auto world = make_three_country_world();
  world.set_stance("aaa", "bbb", 0.9);
  world.set_stance("bbb", "aaa", 0.9);
  world.set_relation("aaa", "bbb", 0.4);
  world.apply_relations_day();
  GSG_EXPECT(world.allied("aaa", "bbb"));

  world.set_sanction("aaa", "bbb", true); // left unchanged on war declare
  GSG_EXPECT(world.set_war("aaa", "bbb", true));
  GSG_EXPECT(!world.allied("aaa", "bbb"));
  GSG_EXPECT(world.relation_between("aaa", "bbb") <=
             gsg::EconomyParams::k_relation_hostile_threshold);
  GSG_EXPECT(world.sanctioning("aaa", "bbb")); // sanctions left as-is
}

GSG_TEST(war_peace_ends_war_not_alliance) {
  auto world = make_three_country_world();
  world.set_stance("aaa", "bbb", 0.9);
  world.set_stance("bbb", "aaa", 0.9);
  world.set_relation("aaa", "bbb", 0.6);
  world.apply_relations_day();
  GSG_EXPECT(world.allied("aaa", "bbb"));
  world.set_war("aaa", "bbb", true);
  GSG_EXPECT(world.at_war("aaa", "bbb"));
  GSG_EXPECT(!world.allied("aaa", "bbb"));

  GSG_EXPECT(world.set_war("aaa", "bbb", false));
  GSG_EXPECT(!world.at_war("aaa", "bbb"));
  GSG_EXPECT(!world.allied("aaa", "bbb"));
  // Relation remains hostile → trade still blocked by hostility.
  GSG_EXPECT(world.relation_between("aaa", "bbb") <=
             gsg::EconomyParams::k_relation_hostile_threshold);
  world.regions()[0].food = 0.0;
  world.regions()[1].food = 500.0;
  world.regions()[2].food = 1000.0;
  world.apply_international_trade_day();
  GSG_EXPECT(nearly_equal(world.regions()[1].food, 500.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].last_food_exported, 0.0));
}

GSG_TEST(war_relation_does_not_drift_above_hostile) {
  auto world = make_three_country_world();
  world.set_war("aaa", "bbb", true);
  world.set_stance("aaa", "bbb", 1.0);
  world.set_stance("bbb", "aaa", 1.0);
  for (int i = 0; i < 50; ++i) {
    world.apply_relations_day();
  }
  GSG_EXPECT(world.relation_between("aaa", "bbb") <=
             gsg::EconomyParams::k_relation_hostile_threshold);
  GSG_EXPECT(nearly_equal(world.relation_between("aaa", "bbb"),
                          gsg::EconomyParams::k_relation_hostile_threshold));
}

GSG_TEST(war_save_load_round_trip_and_old_save) {
  auto world = make_three_country_world();
  world.set_war("aaa", "bbb", true);

  gsg::Simulation original{};
  {
    gsg::GameClock clock{gsg::CalendarDate{2026, 1, 1}};
    gsg::DeterministicRng rng{0xA4FACEULL};
    original.replace_state(std::move(clock), std::move(rng), std::move(world));
  }
  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=53") != std::string::npos);
  GSG_EXPECT(text.find("war_count=1") != std::string::npos);
  GSG_EXPECT(text.find("war0_a=aaa") != std::string::npos);
  GSG_EXPECT(text.find("war0_b=bbb") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored.world().at_war("aaa", "bbb"));
  GSG_EXPECT(!restored.world().at_war("aaa", "ccc"));

  auto base = make_three_country_world();
  gsg::Simulation v38_sim{};
  {
    gsg::GameClock clock{gsg::CalendarDate{2026, 1, 1}};
    gsg::DeterministicRng rng{1};
    v38_sim.replace_state(std::move(clock), std::move(rng), std::move(base));
  }
  auto v38_text = gsg::serialize_simulation(v38_sim);
  const auto pos = v38_text.find("war_count=");
  GSG_EXPECT(pos != std::string::npos);
  const auto region_pos = v38_text.find("region_count=", pos);
  GSG_EXPECT(region_pos != std::string::npos);
  v38_text.erase(pos, region_pos - pos);
  const auto ver = v38_text.find("version=53");
  GSG_EXPECT(ver != std::string::npos);
  v38_text.replace(ver, std::string("version=53").size(), "version=38");

  gsg::Simulation old{};
  gsg::deserialize_simulation(old, v38_text);
  for (char w : old.world().wars()) {
    GSG_EXPECT(w == 0);
  }
  const auto upgraded = gsg::serialize_simulation(old);
  GSG_EXPECT(upgraded.find("version=53") != std::string::npos);
  GSG_EXPECT(upgraded.find("war_count=0") != std::string::npos);
}

GSG_TEST(war_determinism) {
  auto run = []() {
    auto world = make_three_country_world();
    world.set_war("aaa", "ccc", true);
    world.set_stance("aaa", "ccc", 1.0);
    world.set_stance("ccc", "aaa", 1.0);
    for (int i = 0; i < 20; ++i) {
      world.apply_relations_day();
    }
    return world.relation_between("aaa", "ccc") +
           (world.at_war("aaa", "ccc") ? 1.0 : 0.0);
  };
  GSG_EXPECT(nearly_equal(run(), run()));
}

GSG_TEST(war_report_lists) {
  auto world = make_three_country_world();
  world.set_war("aaa", "bbb", true);
  const auto report =
      gsg::make_country_report(world, gsg::CalendarDate{2026, 1, 1}, "AA");
  GSG_EXPECT(report.has_value());
  GSG_EXPECT(report->wars.size() == 1);
  GSG_EXPECT(report->wars[0] == "bbb");
  const auto text = gsg::format_country_report(*report);
  GSG_EXPECT(text.find("wars=bbb") != std::string::npos);
}
