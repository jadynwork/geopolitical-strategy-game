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

[[nodiscard]] bool nearly_equal(double a, double b) {
  return std::fabs(a - b) < 1e-12;
}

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
  GSG_EXPECT(text.find("version=53") != std::string::npos);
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

gsg::WorldState make_two_gdp_regions(double gdp_a, double gdp_b, bool a_rebelling) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "testland";
  country.name = "Testland";
  country.iso2 = "TL";
  country.capital_region = "test_a";
  country.treasury = 100.0;
  country.spending_level = gsg::EconomyParams::k_default_spending_level;
  country.tax_rate = gsg::EconomyParams::k_default_tax_rate;

  gsg::RegionState a;
  a.id = "test_a";
  a.country = "testland";
  a.name = "A";
  a.unrest = 0.10;
  a.baseline_unrest = 0.10;
  a.production = 10.0;
  a.gdp = gdp_a;
  a.rebelling = a_rebelling;

  gsg::RegionState b;
  b.id = "test_b";
  b.country = "testland";
  b.name = "B";
  b.unrest = 0.20;
  b.baseline_unrest = 0.20;
  b.production = 10.0;
  b.gdp = gdp_b;
  b.rebelling = false;

  world.set_countries({country});
  world.set_regions({a, b});
  return world;
}

GSG_TEST(rebellion_excludes_region_gdp_from_national_income) {
  // Both calm at gdp 2000: national_gdp=4000, scale=2 → income=34, costs=20 → treasury=114
  auto calm = make_two_gdp_regions(2000.0, 2000.0, false);
  calm.apply_economy_day();
  GSG_EXPECT(nearly_equal(calm.countries()[0].treasury, 114.0));
  GSG_EXPECT(nearly_equal(calm.regions()[0].gdp, 2000.0));
  GSG_EXPECT(nearly_equal(calm.regions()[1].gdp, 2000.0));

  // Region A rebelling: national_gdp=2000 only → scale=1 → income=17 → treasury=108
  auto rebel = make_two_gdp_regions(2000.0, 2000.0, true);
  rebel.apply_economy_day();
  GSG_EXPECT(nearly_equal(rebel.countries()[0].treasury, 107.0));
  // Stored regional GDP is unchanged; only national contribution is excluded.
  GSG_EXPECT(nearly_equal(rebel.regions()[0].gdp, 2000.0));
  GSG_EXPECT(nearly_equal(rebel.regions()[1].gdp, 2000.0));
}

GSG_TEST(rebellion_calm_region_gdp_contribution_unchanged) {
  // Only calm region B at default gdp; A rebelling with same gdp.
  // base=17, national_gdp=1000, owned=2 → scale=0.5 → income=8.5, costs=5 → treasury=103.5
  auto world = make_two_gdp_regions(1000.0, 1000.0, true);
  world.apply_economy_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 103.5));
  GSG_EXPECT(nearly_equal(world.regions()[1].gdp, 1000.0));
  GSG_EXPECT(!world.regions()[1].rebelling);

  // Same national_gdp if the rebelling region's stored gdp were zeroed in the sum only:
  // calm-only equivalent with one owned region at 1000 would differ (owned count).
  // Calm contribution alone matches half of both-calm default (treasury 108 → 99.5).
  auto both_calm = make_two_gdp_regions(1000.0, 1000.0, false);
  both_calm.apply_economy_day();
  GSG_EXPECT(nearly_equal(both_calm.countries()[0].treasury, 107.0));
}

GSG_TEST(rebellion_unrest_does_not_drift_down_while_rebelling) {
  auto world = make_one_region(0.80);
  world.regions()[0].baseline_unrest = 0.20;
  world.regions()[0].rebelling = true;
  world.countries()[0].treasury = 100.0;
  world.apply_stability_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 0.80));

  world.regions()[0].rebelling = false;
  world.apply_stability_day();
  // Gap 0.60 to baseline: the proportional pull (balance D-008) sets the step.
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest,
                          0.80 - gsg::EconomyParams::k_unrest_recover_rate * 0.60));
}

GSG_TEST(report_includes_rebelling_gdp_lost) {
  auto world = make_two_gdp_regions(1500.0, 400.0, true);
  const auto report = gsg::make_country_report(world, gsg::CalendarDate{2026, 3, 1}, "TL");
  GSG_EXPECT(report.has_value());
  GSG_EXPECT(report->rebelling_regions == 1);
  GSG_EXPECT(nearly_equal(report->rebelling_gdp_lost, 1500.0));
  GSG_EXPECT(nearly_equal(report->gdp, 1900.0)); // full owned sum still reported
  const auto text = gsg::format_country_report(*report);
  GSG_EXPECT(text.find("rebelling_gdp_lost=1500") != std::string::npos);
}

GSG_TEST(rebellion_spreads_unrest_to_same_country_sibling) {
  auto world = make_two_gdp_regions(1000.0, 1000.0, true);
  world.regions()[0].unrest = 0.50; // stays rebelling (>= 0.40)
  world.regions()[1].unrest = 0.10;
  world.apply_rebellion_day();
  GSG_EXPECT(world.regions()[0].rebelling);
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 0.50)); // no self-spread
  // Equal populations: the rebel holds half the people.
  GSG_EXPECT(nearly_equal(world.regions()[1].unrest,
                          0.10 + 0.5 * gsg::EconomyParams::k_rebellion_spread_unrest_share));
}

GSG_TEST(rebellion_effects_scale_with_population_not_region_count) {
  // One rebel region holding 10% of the people spreads less than one
  // holding 90%, and splitting the calm part changes nothing.
  auto small = make_two_gdp_regions(1000.0, 1000.0, true);
  small.regions()[0].population = 1.0e5;
  small.regions()[1].population = 9.0e5;
  small.regions()[0].unrest = 0.50;
  small.regions()[1].unrest = 0.10;
  small.countries()[0].approval = 0.5;
  auto big = small;
  big.regions()[0].population = 9.0e6;
  small.apply_rebellion_day();
  big.apply_rebellion_day();
  GSG_EXPECT(nearly_equal(small.regions()[1].unrest,
                          0.10 + 0.1 * gsg::EconomyParams::k_rebellion_spread_unrest_share));
  GSG_EXPECT(big.regions()[1].unrest > small.regions()[1].unrest);
  GSG_EXPECT(big.countries()[0].approval < small.countries()[0].approval);
  GSG_EXPECT(big.countries()[0].last_army_tied_down >
             small.countries()[0].last_army_tied_down);
}

GSG_TEST(rebellion_does_not_spread_across_countries) {
  auto world = make_two_gdp_regions(1000.0, 1000.0, true);
  world.regions()[0].unrest = 0.50;
  world.regions()[1].unrest = 0.10;

  gsg::CountryState other;
  other.id = "otherland";
  other.name = "Otherland";
  other.iso2 = "OL";
  other.capital_region = "other_a";
  other.treasury = 100.0;
  auto countries = world.countries();
  countries.push_back(other);
  world.set_countries(countries);

  gsg::RegionState foreign;
  foreign.id = "other_a";
  foreign.country = "otherland";
  foreign.name = "Foreign";
  foreign.unrest = 0.25;
  foreign.baseline_unrest = 0.25;
  foreign.production = 10.0;
  foreign.gdp = 1000.0;
  auto regions = world.regions();
  regions.push_back(foreign);
  world.set_regions(regions);

  world.apply_rebellion_day();
  GSG_EXPECT(nearly_equal(world.regions()[1].unrest,
                          0.10 + 0.5 * gsg::EconomyParams::k_rebellion_spread_unrest_share));
  GSG_EXPECT(nearly_equal(world.regions()[2].unrest, 0.25));
}

GSG_TEST(rebellion_no_spread_when_country_has_no_rebellion) {
  auto world = make_two_gdp_regions(1000.0, 1000.0, false);
  world.regions()[0].unrest = 0.30;
  world.regions()[1].unrest = 0.40;
  world.apply_rebellion_day();
  GSG_EXPECT(!world.regions()[0].rebelling);
  GSG_EXPECT(!world.regions()[1].rebelling);
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 0.30));
  GSG_EXPECT(nearly_equal(world.regions()[1].unrest, 0.40));
}

GSG_TEST(rebellion_lowers_approval_by_rebelling_population_share) {
  auto world = make_two_gdp_regions(1000.0, 1000.0, true);
  world.regions()[0].unrest = 0.50;
  world.regions()[1].unrest = 0.50;
  world.regions()[1].rebelling = true;
  world.countries()[0].approval = 0.50;
  world.apply_rebellion_day();
  GSG_EXPECT(world.regions()[0].rebelling);
  GSG_EXPECT(world.regions()[1].rebelling);
  GSG_EXPECT(nearly_equal(world.countries()[0].approval,
                          0.50 - gsg::EconomyParams::k_rebellion_approval_penalty_share));
}

GSG_TEST(rebellion_leaves_approval_unchanged_with_no_rebelling_regions) {
  auto world = make_two_gdp_regions(1000.0, 1000.0, false);
  world.regions()[0].unrest = 0.20;
  world.regions()[1].unrest = 0.30;
  world.countries()[0].approval = 0.55;
  world.apply_rebellion_day();
  GSG_EXPECT(!world.regions()[0].rebelling);
  GSG_EXPECT(!world.regions()[1].rebelling);
  GSG_EXPECT(nearly_equal(world.countries()[0].approval, 0.55));
}

GSG_TEST(rebellion_approval_penalty_floored_at_zero) {
  auto world = make_two_gdp_regions(1000.0, 1000.0, true);
  world.regions()[0].unrest = 0.50;
  world.regions()[1].unrest = 0.50;
  world.regions()[1].rebelling = true;
  world.countries()[0].approval = 0.0015; // 2 * 0.001 would go negative
  world.apply_rebellion_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].approval, 0.0));
  GSG_EXPECT(world.countries()[0].approval >= 0.0);
}
