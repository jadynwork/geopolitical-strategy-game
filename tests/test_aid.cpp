#include "gsg/data/loader.hpp"
#include "gsg/sim/report.hpp"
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

gsg::WorldState make_two_country_world() {
  gsg::WorldState world;
  gsg::CountryState a;
  a.id = "aaa";
  a.name = "Alpha";
  a.iso2 = "AA";
  a.capital_region = "aaa_cap";
  a.treasury = 100.0;
  a.debt = 10.0;
  a.army_strength = 0.0;
  gsg::CountryState b;
  b.id = "bbb";
  b.name = "Beta";
  b.iso2 = "BB";
  b.capital_region = "bbb_cap";
  b.treasury = 20.0;
  b.debt = 5.0;
  b.army_strength = 0.0;

  auto region = [](const char* id, const char* country) {
    gsg::RegionState r;
    r.id = id;
    r.country = country;
    r.name = id;
    r.population = gsg::EconomyParams::k_default_region_population;
    r.production = 0.0;
    r.food = 1000.0;
    r.energy = 1000.0;
    r.materials = 1000.0;
    return r;
  };

  world.set_countries({a, b});
  world.set_regions({region("aaa_cap", "aaa"), region("bbb_cap", "bbb")});
  return world;
}

} // namespace

GSG_TEST(aid_moves_treasury_and_conserves) {
  auto world = make_two_country_world();
  const double total_before =
      world.countries()[0].treasury + world.countries()[1].treasury;
  GSG_EXPECT(world.send_aid("aaa", "bbb", 30.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 70.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].treasury, 50.0));
  GSG_EXPECT(nearly_equal(
      world.countries()[0].treasury + world.countries()[1].treasury, total_before));
  GSG_EXPECT(nearly_equal(world.countries()[0].last_aid_sent, 30.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].last_aid_received, 30.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, 10.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].debt, 5.0));
}

GSG_TEST(aid_insufficient_treasury_caps_without_debt) {
  auto world = make_two_country_world();
  world.countries()[0].treasury = 12.0;
  world.countries()[0].debt = 7.0;
  world.countries()[1].debt = 3.0;
  const double debt_before_a = world.countries()[0].debt;
  const double debt_before_b = world.countries()[1].debt;
  const double total_before =
      world.countries()[0].treasury + world.countries()[1].treasury;
  GSG_EXPECT(world.send_aid("aaa", "bbb", 50.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].treasury, 32.0));
  GSG_EXPECT(nearly_equal(
      world.countries()[0].treasury + world.countries()[1].treasury, total_before));
  GSG_EXPECT(nearly_equal(world.countries()[0].last_aid_sent, 12.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].last_aid_received, 12.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, debt_before_a));
  GSG_EXPECT(nearly_equal(world.countries()[1].debt, debt_before_b));
}

GSG_TEST(aid_rejects_self_and_negative) {
  auto world = make_two_country_world();
  GSG_EXPECT(!world.send_aid("aaa", "aaa", 5.0));
  GSG_EXPECT(!world.send_aid("aaa", "bbb", -1.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 100.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].treasury, 20.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].last_aid_sent, 0.0));
  GSG_EXPECT(!world.send_aid("zzz", "bbb", 5.0));
}

GSG_TEST(aid_improves_relation_and_clamps) {
  auto world = make_two_country_world();
  GSG_EXPECT(nearly_equal(world.relation_between("aaa", "bbb"), 0.0));
  GSG_EXPECT(world.send_aid("aaa", "bbb", 10.0));
  GSG_EXPECT(nearly_equal(world.relation_between("aaa", "bbb"),
                          10.0 * gsg::EconomyParams::k_aid_relation_per_treasury_unit));
  GSG_EXPECT(!world.allied("aaa", "bbb"));

  // Hostile pair may still receive aid; relation can leave hostility.
  world.set_relation("aaa", "bbb", gsg::EconomyParams::k_relation_hostile_threshold);
  GSG_EXPECT(world.send_aid("aaa", "bbb", 100.0));
  const double after_hostile = world.relation_between("aaa", "bbb");
  GSG_EXPECT(after_hostile > gsg::EconomyParams::k_relation_hostile_threshold);
  GSG_EXPECT(!world.allied("aaa", "bbb"));

  // Clamp at 1.0.
  world.set_relation("aaa", "bbb", 0.999);
  world.countries()[0].treasury = 1000.0;
  GSG_EXPECT(world.send_aid("aaa", "bbb", 1000.0));
  GSG_EXPECT(nearly_equal(world.relation_between("aaa", "bbb"), 1.0));
}

GSG_TEST(aid_default_new_game_unchanged) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    gsg::Simulation sim{};
    sim.load_world_data(*result.world);
    for (const auto& c : sim.world().countries()) {
      GSG_EXPECT(nearly_equal(c.last_aid_sent, 0.0));
      GSG_EXPECT(nearly_equal(c.last_aid_received, 0.0));
    }
    sim.tick_one_day();
    for (const auto& c : sim.world().countries()) {
      GSG_EXPECT(nearly_equal(c.last_aid_sent, 0.0));
      GSG_EXPECT(nearly_equal(c.last_aid_received, 0.0));
    }
    const auto report =
        gsg::make_country_report(sim.world(), sim.clock().current_date(), "US");
    GSG_EXPECT(report.has_value());
    GSG_EXPECT(nearly_equal(report->aid_sent, 0.0));
    GSG_EXPECT(nearly_equal(report->aid_received, 0.0));
    const auto text = gsg::format_country_report(*report);
    GSG_EXPECT(text.find("aid_sent=") != std::string::npos);
    GSG_EXPECT(text.find("aid_received=") != std::string::npos);
  }
}

GSG_TEST(aid_determinism) {
  auto run = []() {
    auto world = make_two_country_world();
    world.set_relation("aaa", "bbb", -0.4);
    world.send_aid("aaa", "bbb", 15.0);
    world.send_aid("bbb", "aaa", 5.0);
    return world.countries()[0].treasury + world.countries()[1].treasury +
           world.relation_between("aaa", "bbb") + world.countries()[0].last_aid_sent +
           world.countries()[1].last_aid_received;
  };
  GSG_EXPECT(nearly_equal(run(), run()));
}

GSG_TEST(aid_report_fields) {
  auto world = make_two_country_world();
  world.send_aid("aaa", "bbb", 8.0);
  const auto donor =
      gsg::make_country_report(world, gsg::CalendarDate{2026, 1, 1}, "AA");
  const auto recipient =
      gsg::make_country_report(world, gsg::CalendarDate{2026, 1, 1}, "BB");
  GSG_EXPECT(donor.has_value());
  GSG_EXPECT(recipient.has_value());
  GSG_EXPECT(nearly_equal(donor->aid_sent, 8.0));
  GSG_EXPECT(nearly_equal(donor->aid_received, 0.0));
  GSG_EXPECT(nearly_equal(recipient->aid_sent, 0.0));
  GSG_EXPECT(nearly_equal(recipient->aid_received, 8.0));
}
