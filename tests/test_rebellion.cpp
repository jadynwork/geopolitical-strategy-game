#include "gsg/data/loader.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cstdlib>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace {

fs::path example_world_dir() {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    return fs::path(env) / "world" / "example";
  }
  return fs::path("data") / "world" / "example";
}

gsg::data::WorldData load_example_world() {
  const fs::path root = example_world_dir();
  const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(result.ok());
  return *result.world;
}

gsg::WorldState make_one_region(double unrest) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "testland";
  country.name = "Testland";
  country.iso2 = "TL";
  country.capital_region = "test_a";
  country.treasury = 100.0;

  gsg::RegionState region;
  region.id = "test_a";
  region.country = "testland";
  region.name = "A";
  region.unrest = unrest;
  region.baseline_unrest = unrest;
  region.production = 10.0;

  world.set_countries({country});
  world.set_regions({region});
  return world;
}

} // namespace

GSG_TEST(rebellion_starts_only_after_30_consecutive_high_days) {
  // Start threshold 0.75; needs 30 consecutive days.
  auto world = make_one_region(0.80);
  for (std::uint32_t i = 0; i < gsg::EconomyParams::k_rebellion_days_required - 1; ++i) {
    world.regions()[0].unrest = 0.80;
    world.apply_rebellion_day();
    GSG_EXPECT(!world.regions()[0].rebelling);
    GSG_EXPECT(world.regions()[0].high_unrest_days == i + 1);
  }

  world.regions()[0].unrest = 0.80;
  world.apply_rebellion_day();
  GSG_EXPECT(world.regions()[0].rebelling);
  GSG_EXPECT(world.regions()[0].high_unrest_days ==
             gsg::EconomyParams::k_rebellion_days_required);
}

GSG_TEST(rebellion_ends_when_unrest_below_0_40) {
  auto world = make_one_region(0.80);
  for (std::uint32_t i = 0; i < gsg::EconomyParams::k_rebellion_days_required; ++i) {
    world.regions()[0].unrest = 0.80;
    world.apply_rebellion_day();
  }
  GSG_EXPECT(world.regions()[0].rebelling);

  // Between end and start thresholds: stays rebelling, counter resets.
  world.regions()[0].unrest = 0.50;
  world.apply_rebellion_day();
  GSG_EXPECT(world.regions()[0].rebelling);
  GSG_EXPECT(world.regions()[0].high_unrest_days == 0);

  // Below 0.40: rebellion ends.
  world.regions()[0].unrest = 0.39;
  world.apply_rebellion_day();
  GSG_EXPECT(!world.regions()[0].rebelling);
  GSG_EXPECT(world.regions()[0].high_unrest_days == 0);
}

GSG_TEST(rebellion_counter_resets_below_start_threshold) {
  auto world = make_one_region(0.90);
  for (int i = 0; i < 10; ++i) {
    world.regions()[0].unrest = 0.90;
    world.apply_rebellion_day();
  }
  GSG_EXPECT(world.regions()[0].high_unrest_days == 10);
  GSG_EXPECT(!world.regions()[0].rebelling);

  world.regions()[0].unrest = 0.74;
  world.apply_rebellion_day();
  GSG_EXPECT(world.regions()[0].high_unrest_days == 0);
  GSG_EXPECT(!world.regions()[0].rebelling);

  // Need a full 30 consecutive days again after the reset.
  for (std::uint32_t i = 0; i < gsg::EconomyParams::k_rebellion_days_required; ++i) {
    world.regions()[0].unrest = 0.75;
    world.apply_rebellion_day();
  }
  GSG_EXPECT(world.regions()[0].rebelling);
  GSG_EXPECT(world.regions()[0].high_unrest_days ==
             gsg::EconomyParams::k_rebellion_days_required);
}

GSG_TEST(rebellion_same_seed_matches) {
  const auto data = load_example_world();
  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 0x4EB01ULL;

  gsg::Simulation a{cfg};
  gsg::Simulation b{cfg};
  a.load_world_data(data);
  b.load_world_data(data);

  for (auto& r : a.world().regions()) {
    r.unrest = 0.95;
    r.baseline_unrest = 0.95;
  }
  for (auto& r : b.world().regions()) {
    r.unrest = 0.95;
    r.baseline_unrest = 0.95;
  }

  for (int i = 0; i < 40; ++i) {
    a.tick_one_day();
    b.tick_one_day();
  }
  GSG_EXPECT(a == b);
  GSG_EXPECT(a.world().regions()[0].rebelling);
}

GSG_TEST(rebellion_save_load_preserves_flag) {
  const auto data = load_example_world();
  gsg::Simulation original{};
  original.load_world_data(data);
  auto& region = original.world().regions()[0];
  region.unrest = 0.91;
  region.baseline_unrest = 0.91;
  region.high_unrest_days = 17;
  region.rebelling = false;

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=33") != std::string::npos);
  GSG_EXPECT(text.find("high_unrest_days") != std::string::npos);
  GSG_EXPECT(text.find("rebelling") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(restored.world().regions()[0].high_unrest_days == 17);
  GSG_EXPECT(!restored.world().regions()[0].rebelling);

  original.world().regions()[0].rebelling = true;
  original.world().regions()[0].high_unrest_days = 30;
  const auto rebel_text = gsg::serialize_simulation(original);
  gsg::Simulation rebel_restored{};
  gsg::deserialize_simulation(rebel_restored, rebel_text);
  GSG_EXPECT(rebel_restored.world().regions()[0].rebelling);
  GSG_EXPECT(rebel_restored.world().regions()[0].high_unrest_days == 30);
}

GSG_TEST(rebellion_older_save_loads_with_no_rebellions) {
  // Handwritten v6 save has no high_unrest_days / rebelling fields.
  const std::string v6 = R"(GSGSAVE
version=6
start_year=2026
start_month=1
start_day=1
current_year=2026
current_month=1
current_day=1
day_index=0
paused=0
speed=1
rng_state=1
country_count=1
country0_id=aaa
country0_name=Alpha
country0_iso2=AA
country0_capital_region=aaa_cap
country0_treasury=0x1.9p+6
country0_spending_level=0x1p-1
country0_tax_rate=0x1p-1
region_count=1
region0_id=aaa_cap
region0_country=aaa
region0_name=Cap
region0_unrest=0x1.999999999999ap-1
region0_baseline_unrest=0x1.999999999999ap-1
region0_production=0x1.4p+3
)";
  gsg::Simulation sim{};
  gsg::deserialize_simulation(sim, v6);
  GSG_EXPECT(sim.world().regions()[0].high_unrest_days == 0);
  GSG_EXPECT(!sim.world().regions()[0].rebelling);
}

GSG_TEST(report_includes_rebelling_regions) {
  auto world = make_one_region(0.2);
  world.regions()[0].rebelling = true;
  gsg::RegionState b;
  b.id = "test_b";
  b.country = "testland";
  b.name = "B";
  b.unrest = 0.1;
  b.rebelling = false;
  auto regions = world.regions();
  regions.push_back(b);
  world.set_regions(regions);

  const auto report = gsg::make_country_report(world, gsg::CalendarDate{2026, 2, 1}, "TL");
  GSG_EXPECT(report.has_value());
  GSG_EXPECT(report->rebelling_regions == 1);
  const auto text = gsg::format_country_report(*report);
  GSG_EXPECT(text.find("rebelling_regions=1") != std::string::npos);
}
