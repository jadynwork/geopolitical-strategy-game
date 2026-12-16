#include "gsg/sim/report.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <string>

namespace {

[[nodiscard]] bool nearly_equal(double a, double b, double eps = 1e-9) {
  return std::fabs(a - b) < eps;
}

gsg::WorldState make_player_world() {
  gsg::WorldState world;
  gsg::CountryState a;
  a.id = "aaa";
  a.name = "Alpha";
  a.iso2 = "AA";
  a.capital_region = "aaa_cap";
  a.treasury = 200.0;
  a.army_strength = 0.0;
  gsg::CountryState b;
  b.id = "bbb";
  b.name = "Beta";
  b.iso2 = "BB";
  b.capital_region = "bbb_cap";
  b.treasury = 50.0;
  b.army_strength = 0.0;
  gsg::CountryState c;
  c.id = "ccc";
  c.name = "Gamma";
  c.iso2 = "CC";
  c.capital_region = "ccc_cap";
  c.treasury = 50.0;
  c.army_strength = 0.0;

  auto region = [](const char* id, const char* country) {
    gsg::RegionState r;
    r.id = id;
    r.country = country;
    r.name = id;
    r.unrest = 0.2;
    r.baseline_unrest = 0.2;
    r.population = gsg::EconomyParams::k_default_region_population;
    r.gdp = 1000.0;
    r.production = 10.0;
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

GSG_TEST(player_stance_set_and_reject) {
  auto world = make_player_world();
  GSG_EXPECT(!world.apply_player_stance("bbb", 0.75));
  GSG_EXPECT(nearly_equal(world.stance_toward("aaa", "bbb"),
                          gsg::EconomyParams::k_default_stance));

  GSG_EXPECT(world.set_player_country("aaa"));
  GSG_EXPECT(world.apply_player_stance("bbb", 0.75));
  GSG_EXPECT(nearly_equal(world.stance_toward("aaa", "bbb"), 0.75));
  GSG_EXPECT(nearly_equal(world.stance_toward("bbb", "aaa"),
                          gsg::EconomyParams::k_default_stance));

  // iso2 target
  GSG_EXPECT(world.apply_player_stance("CC", -0.25));
  GSG_EXPECT(nearly_equal(world.stance_toward("aaa", "ccc"), -0.25));

  const double prior_bbb = world.stance_toward("aaa", "bbb");
  const double prior_ccc = world.stance_toward("aaa", "ccc");
  const auto snapshot = world;

  GSG_EXPECT(!world.apply_player_stance("bbb", 1.5));
  GSG_EXPECT(!world.apply_player_stance("bbb", -1.01));
  GSG_EXPECT(!world.apply_player_stance("zzz", 0.5));
  GSG_EXPECT(!world.apply_player_stance("aaa", 0.5));
  GSG_EXPECT(!world.apply_player_stance("AA", 0.5));
  GSG_EXPECT(nearly_equal(world.stance_toward("aaa", "bbb"), prior_bbb));
  GSG_EXPECT(nearly_equal(world.stance_toward("aaa", "ccc"), prior_ccc));
  GSG_EXPECT(world == snapshot);

  GSG_EXPECT(world.apply_player_stance("bbb", -1.0));
  GSG_EXPECT(world.apply_player_stance("bbb", 1.0));
  GSG_EXPECT(nearly_equal(world.stance_toward("aaa", "bbb"), 1.0));
}

GSG_TEST(player_stance_mutual_friendly_forms_alliance) {
  auto world = make_player_world();
  GSG_EXPECT(world.set_player_country("aaa"));
  GSG_EXPECT(world.apply_player_stance(
      "bbb", gsg::EconomyParams::k_relation_friendly_threshold));
  world.set_stance("bbb", "aaa", gsg::EconomyParams::k_relation_friendly_threshold);
  world.apply_relations_day();
  GSG_EXPECT(world.allied("aaa", "bbb"));
  GSG_EXPECT(!world.allied("aaa", "ccc"));
}

GSG_TEST(player_stance_hostile_moves_relation_down) {
  auto world = make_player_world();
  GSG_EXPECT(world.set_player_country("aaa"));
  GSG_EXPECT(world.apply_player_stance("bbb", -1.0));
  world.set_relation("aaa", "bbb", 0.0);
  world.apply_relations_day();
  const double expected = -gsg::EconomyParams::k_relation_stance_step; // 0 → -0.5 by 0.002
  GSG_EXPECT(nearly_equal(world.relation_between("aaa", "bbb"), expected));
  GSG_EXPECT(world.relation_between("aaa", "bbb") < 0.0);
}

GSG_TEST(player_stance_summary_and_save) {
  auto world = make_player_world();
  GSG_EXPECT(world.set_player_country("aaa"));
  GSG_EXPECT(world.apply_player_stance("bbb", 0.8));
  GSG_EXPECT(world.apply_player_stance("ccc", -0.4));

  const auto date = gsg::CalendarDate{2026, 2, 1};
  const auto summary = gsg::make_country_summary(world, date, "aaa");
  GSG_EXPECT(summary.has_value());
  GSG_EXPECT(summary->stances.size() == 2);
  GSG_EXPECT(summary->stances[0] == "bbb:0.8" || summary->stances[0].find("bbb:") == 0);
  GSG_EXPECT(summary->stances[1] == "ccc:-0.4" || summary->stances[1].find("ccc:") == 0);
  const auto text = gsg::format_country_summary(*summary);
  GSG_EXPECT(text.find("stances=") != std::string::npos);
  GSG_EXPECT(text.find("bbb:") != std::string::npos);
  GSG_EXPECT(text.find("ccc:") != std::string::npos);

  gsg::Simulation original{};
  {
    gsg::GameClock clock{gsg::CalendarDate{2026, 1, 1}};
    gsg::DeterministicRng rng{0x5354414EULL};
    original.replace_state(std::move(clock), std::move(rng), std::move(world));
  }
  const auto save = gsg::serialize_simulation(original);
  GSG_EXPECT(save.find("version=40") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, save);
  GSG_EXPECT(restored.world().player_country() == "aaa");
  GSG_EXPECT(nearly_equal(restored.world().stance_toward("aaa", "bbb"), 0.8));
  GSG_EXPECT(nearly_equal(restored.world().stance_toward("aaa", "ccc"), -0.4));
  GSG_EXPECT(nearly_equal(restored.world().stance_toward("bbb", "aaa"),
                          gsg::EconomyParams::k_default_stance));
}
