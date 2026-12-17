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

GSG_TEST(sanctions_default_new_game_none) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    gsg::Simulation sim{};
    sim.load_world_data(*result.world);
    for (char s : sim.world().sanctions()) {
      GSG_EXPECT(s == 0);
    }
    sim.tick_one_day();
    for (char s : sim.world().sanctions()) {
      GSG_EXPECT(s == 0);
    }
  }
}

GSG_TEST(sanctions_block_trade_either_direction_and_lift) {
  auto world = make_three_country_world();
  // aaa short on food; bbb and ccc have surplus. Sanction aaa→bbb.
  GSG_EXPECT(world.set_sanction("aaa", "bbb", true));
  GSG_EXPECT(world.sanctioning("aaa", "bbb"));
  GSG_EXPECT(!world.sanctioning("bbb", "aaa"));

  world.apply_international_trade_day();
  GSG_EXPECT(nearly_equal(world.regions()[1].food, 500.0)); // bbb untouched
  GSG_EXPECT(nearly_equal(world.regions()[0].food, 100.0)); // bought from ccc
  GSG_EXPECT(nearly_equal(world.regions()[2].food, 400.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].last_food_exported, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[2].last_food_exported, 100.0));

  // Reverse direction also blocks: clear and set bbb→aaa.
  world.set_sanction("aaa", "bbb", false);
  world.regions()[0].food = 0.0;
  world.regions()[1].food = 500.0;
  world.regions()[2].food = 500.0;
  world.set_sanction("bbb", "aaa", true);
  world.apply_international_trade_day();
  GSG_EXPECT(nearly_equal(world.regions()[1].food, 500.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].last_food_exported, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[2].last_food_exported, 100.0));

  // Lift restores trade unless hostile.
  world.set_sanction("bbb", "aaa", false);
  world.regions()[0].food = 0.0;
  world.regions()[1].food = 500.0;
  world.regions()[2].food = 1000.0; // ccc not short; only bbb sells to aaa
  world.apply_international_trade_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].food, 100.0));
  GSG_EXPECT(nearly_equal(world.regions()[1].food, 400.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].last_food_exported, 100.0));

  // Hostile still blocks after lift.
  world.set_relation("aaa", "bbb", gsg::EconomyParams::k_relation_hostile_threshold);
  world.regions()[0].food = 0.0;
  world.regions()[1].food = 500.0;
  world.regions()[2].food = 500.0;
  world.apply_international_trade_day();
  GSG_EXPECT(nearly_equal(world.regions()[1].food, 500.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].last_food_exported, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[2].last_food_exported, 100.0));
}

GSG_TEST(sanctions_worsen_relation_over_days) {
  auto sanctioned = make_three_country_world();
  auto calm = make_three_country_world();
  sanctioned.set_relation("aaa", "bbb", 0.2);
  calm.set_relation("aaa", "bbb", 0.2);
  sanctioned.set_sanction("aaa", "bbb", true);
  for (int i = 0; i < 5; ++i) {
    sanctioned.apply_relations_day();
    calm.apply_relations_day();
  }
  GSG_EXPECT(sanctioned.relation_between("aaa", "bbb") <
             calm.relation_between("aaa", "bbb"));
  // Five sanction steps beyond identical stance/decay movement.
  GSG_EXPECT(nearly_equal(
      calm.relation_between("aaa", "bbb") - sanctioned.relation_between("aaa", "bbb"),
      5.0 * gsg::EconomyParams::k_sanction_relation_step));

  sanctioned.set_sanction("aaa", "bbb", false);
  const double at_lift = sanctioned.relation_between("aaa", "bbb");
  const double calm_before = calm.relation_between("aaa", "bbb");
  sanctioned.apply_relations_day();
  calm.apply_relations_day();
  // After lift, both follow the same decay (no extra sanction step).
  GSG_EXPECT(nearly_equal(sanctioned.relation_between("aaa", "bbb") - at_lift,
                          calm.relation_between("aaa", "bbb") - calm_before));
}

GSG_TEST(sanctions_break_alliance) {
  auto world = make_three_country_world();
  world.set_stance("aaa", "bbb", 0.9);
  world.set_stance("bbb", "aaa", 0.9);
  world.set_relation("aaa", "bbb", 0.4);
  world.apply_relations_day();
  GSG_EXPECT(world.allied("aaa", "bbb"));
  GSG_EXPECT(world.set_sanction("aaa", "bbb", true));
  GSG_EXPECT(!world.allied("aaa", "bbb"));
  world.apply_relations_day();
  GSG_EXPECT(!world.allied("aaa", "bbb"));
  world.set_sanction("aaa", "bbb", false);
  // Alliance does not auto-return until formation rules apply again.
  GSG_EXPECT(!world.allied("aaa", "bbb"));
  world.apply_relations_day();
  GSG_EXPECT(world.allied("aaa", "bbb"));
}

GSG_TEST(sanctions_reject_self) {
  auto world = make_three_country_world();
  GSG_EXPECT(!world.set_sanction("aaa", "aaa", true));
  GSG_EXPECT(!world.sanctioning("aaa", "aaa"));
}

GSG_TEST(sanctions_save_load_round_trip_and_old_save) {
  auto world = make_three_country_world();
  world.set_sanction("aaa", "bbb", true);
  world.set_sanction("ccc", "aaa", true);

  gsg::Simulation original{};
  {
    gsg::GameClock clock{gsg::CalendarDate{2026, 1, 1}};
    gsg::DeterministicRng rng{0x5A1C710FULL};
    original.replace_state(std::move(clock), std::move(rng), std::move(world));
  }
  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=47") != std::string::npos);
  GSG_EXPECT(text.find("sanction_count=2") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored.world().sanctioning("aaa", "bbb"));
  GSG_EXPECT(restored.world().sanctioning("ccc", "aaa"));
  GSG_EXPECT(!restored.world().sanctioning("bbb", "aaa"));

  // Older v37 save (no sanction block) loads with no sanctions.
  auto base = make_three_country_world();
  gsg::Simulation v37_sim{};
  {
    gsg::GameClock clock{gsg::CalendarDate{2026, 1, 1}};
    gsg::DeterministicRng rng{1};
    v37_sim.replace_state(std::move(clock), std::move(rng), std::move(base));
  }
  auto v37_text = gsg::serialize_simulation(v37_sim);
  // Downgrade header for older-save path: strip sanction block and set version 37.
  const auto pos = v37_text.find("sanction_count=");
  GSG_EXPECT(pos != std::string::npos);
  const auto region_pos = v37_text.find("region_count=", pos);
  GSG_EXPECT(region_pos != std::string::npos);
  v37_text.erase(pos, region_pos - pos);
  const auto ver = v37_text.find("version=47");
  GSG_EXPECT(ver != std::string::npos);
  v37_text.replace(ver, std::string("version=47").size(), "version=37");

  gsg::Simulation old{};
  gsg::deserialize_simulation(old, v37_text);
  for (char s : old.world().sanctions()) {
    GSG_EXPECT(s == 0);
  }
  const auto upgraded = gsg::serialize_simulation(old);
  GSG_EXPECT(upgraded.find("version=47") != std::string::npos);
  GSG_EXPECT(upgraded.find("sanction_count=0") != std::string::npos);
}

GSG_TEST(sanctions_determinism) {
  auto run = []() {
    auto world = make_three_country_world();
    world.set_sanction("aaa", "bbb", true);
    world.set_relation("aaa", "bbb", 0.2);
    for (int i = 0; i < 10; ++i) {
      world.apply_relations_day();
    }
    return world.relation_between("aaa", "bbb") +
           (world.sanctioning("aaa", "bbb") ? 1.0 : 0.0);
  };
  GSG_EXPECT(nearly_equal(run(), run()));
}

GSG_TEST(sanctions_report_lists) {
  auto world = make_three_country_world();
  world.set_sanction("aaa", "bbb", true);
  world.set_sanction("ccc", "aaa", true);
  const auto report =
      gsg::make_country_report(world, gsg::CalendarDate{2026, 1, 1}, "AA");
  GSG_EXPECT(report.has_value());
  GSG_EXPECT(report->sanctioning.size() == 1);
  GSG_EXPECT(report->sanctioning[0] == "bbb");
  GSG_EXPECT(report->sanctioned_by.size() == 1);
  GSG_EXPECT(report->sanctioned_by[0] == "ccc");
  const auto text = gsg::format_country_report(*report);
  GSG_EXPECT(text.find("sanctioning=bbb") != std::string::npos);
  GSG_EXPECT(text.find("sanctioned_by=ccc") != std::string::npos);
}
