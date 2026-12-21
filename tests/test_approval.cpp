#include "gsg/data/loader.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

namespace {

[[nodiscard]] bool nearly_equal(double a, double b, double eps = 1e-12) {
  return std::fabs(a - b) < eps;
}

gsg::WorldState make_approval_world(double approval, double spending, double unrest,
                                    bool with_regions = true) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "aaa_cap";
  country.treasury = 100.0;
  country.spending_level = spending;
  country.approval = approval;

  world.set_countries({country});
  if (!with_regions) {
    world.set_regions({});
    return world;
  }

  gsg::RegionState a;
  a.id = "aaa_cap";
  a.country = "aaa";
  a.name = "Cap";
  a.unrest = unrest;
  a.baseline_unrest = unrest;
  a.education = 0.5;
  a.healthcare = 0.5;

  gsg::RegionState b;
  b.id = "aaa_west";
  b.country = "aaa";
  b.name = "West";
  b.unrest = unrest;
  b.baseline_unrest = unrest;
  b.education = 0.5;
  b.healthcare = 0.5;

  world.set_regions({a, b});
  return world;
}

} // namespace

GSG_TEST(approval_defaults_to_0_5) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    const auto world = gsg::WorldState::from_world_data(*result.world);
    for (const auto& c : world.countries()) {
      GSG_EXPECT(nearly_equal(c.approval, gsg::EconomyParams::k_default_approval));
    }
  }
}

GSG_TEST(approval_moves_toward_target_by_at_most_step) {
  // unrest=0, S=0.5 → target = 0.5; already at 0.5 → unchanged
  auto at_target = make_approval_world(0.5, 0.5, 0.0);
  at_target.apply_approval_day();
  GSG_EXPECT(nearly_equal(at_target.countries()[0].approval, 0.5));

  // unrest=0.5, S=0.5 → target = 0.5 - 0.4*0.5 = 0.3
  // start 0.5 → move down by 0.002 → 0.498
  auto down = make_approval_world(0.5, 0.5, 0.5);
  down.apply_approval_day();
  GSG_EXPECT(nearly_equal(down.countries()[0].approval, 0.498));

  // unrest=0, S=1.0 → target = 0.5 + 0.1*0.5 = 0.55
  // start 0.5 → move up by 0.002 → 0.502
  auto up = make_approval_world(0.5, 1.0, 0.0);
  up.apply_approval_day();
  GSG_EXPECT(nearly_equal(up.countries()[0].approval, 0.502));
}

GSG_TEST(approval_clamped_to_unit_interval) {
  // Near target: unrest=1, S=0 → target = clamp(0.05) = 0.05; start 0.051 → exact delta
  auto near = make_approval_world(0.051, 0.0, 1.0);
  near.apply_approval_day();
  GSG_EXPECT(nearly_equal(near.countries()[0].approval, 0.05));

  // Approval itself stays in [0, 1] from extremes
  auto from_high = make_approval_world(1.0, 0.0, 1.0);
  from_high.apply_approval_day();
  GSG_EXPECT(nearly_equal(from_high.countries()[0].approval, 0.998));
  GSG_EXPECT(from_high.countries()[0].approval <= 1.0);

  auto from_zero = make_approval_world(0.0, 1.0, 0.0);
  from_zero.apply_approval_day();
  GSG_EXPECT(nearly_equal(from_zero.countries()[0].approval, 0.002));
  GSG_EXPECT(from_zero.countries()[0].approval >= 0.0);
}

GSG_TEST(approval_unchanged_without_owned_regions) {
  auto world = make_approval_world(0.42, 0.0, 1.0, false);
  world.apply_approval_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].approval, 0.42));
}

GSG_TEST(approval_below_default_lowers_tax_income) {
  // One region: income 10 at default drivers; costs 2+1.5+1 = 4.5
  auto make_one = [](double approval) {
    gsg::WorldState world;
    gsg::CountryState country;
    country.id = "testland";
    country.name = "Testland";
    country.iso2 = "TL";
    country.capital_region = "test_a";
    country.treasury = 100.0;
    country.approval = approval;

    gsg::RegionState region;
    region.id = "test_a";
    region.country = "testland";
    region.name = "A";
    region.unrest = 0.0;
    region.baseline_unrest = 0.0;
    region.production = 10.0;
    region.infrastructure = gsg::EconomyParams::k_default_infrastructure;
    region.population = gsg::EconomyParams::k_default_region_population;
    region.gdp = gsg::EconomyParams::k_default_region_gdp;

    world.set_countries({country});
    world.set_regions({region});
    return world;
  };

  auto baseline = make_one(gsg::EconomyParams::k_default_approval);
  auto low = make_one(0.0);
  baseline.apply_economy_day();
  low.apply_economy_day();

  // Default approval: income 10, costs 5.5 → treasury 104.5
  GSG_EXPECT(nearly_equal(baseline.countries()[0].treasury, 104.5));
  // approval 0: income 9.5, costs 5.5 → treasury 104.0
  GSG_EXPECT(nearly_equal(low.countries()[0].treasury, 104.0));
  GSG_EXPECT(low.countries()[0].treasury < baseline.countries()[0].treasury);
  // Spending levels / costs unchanged by the penalty path.
  GSG_EXPECT(nearly_equal(low.countries()[0].spending_level,
                          baseline.countries()[0].spending_level));
}

GSG_TEST(approval_default_leaves_tax_income_unchanged) {
  auto world = make_approval_world(gsg::EconomyParams::k_default_approval, 0.5, 0.0);
  // Two regions, unrest 0 → income 20; costs 9 + army upkeep 1 = 10 → treasury 110
  world.apply_economy_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 110.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].approval,
                          gsg::EconomyParams::k_default_approval));
}

GSG_TEST(approval_low_raises_unrest_on_owned_regions) {
  // Keep approval below 0.3 after the daily move:
  // start 0.29, unrest=0, S=0.5 → target=0.5 → move to 0.292 (< 0.3)
  auto world = make_approval_world(0.29, 0.5, 0.10);
  world.apply_approval_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].approval, 0.292));
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 0.101));
  GSG_EXPECT(nearly_equal(world.regions()[1].unrest, 0.101));
}

GSG_TEST(approval_optional_gsd_field) {
  const fs::path tmp = fs::temp_directory_path() / "gsg_approval_test";
  fs::create_directories(tmp);
  {
    std::ofstream((tmp / "countries.gsd").string()) << R"(
[country]
id = aaa
name = Alpha
iso2 = AA
capital_region = aaa_cap
approval = 0.62
)";
    std::ofstream((tmp / "regions.gsd").string()) << R"(
[region]
id = aaa_cap
country = aaa
name = Capital
unrest = 0.0
)";
  }
  const auto result = gsg::data::load_world((tmp / "countries.gsd").string(),
                                            (tmp / "regions.gsd").string());
  GSG_EXPECT(result.ok());
  GSG_EXPECT(result.world->countries[0].approval.has_value());
  GSG_EXPECT(*result.world->countries[0].approval == 0.62);

  const auto world = gsg::WorldState::from_world_data(*result.world);
  GSG_EXPECT(nearly_equal(world.countries()[0].approval, 0.62));

  std::error_code ec;
  fs::remove_all(tmp, ec);
}

GSG_TEST(approval_older_save_loads_with_default) {
  const std::string v18 = R"(GSGSAVE
version=18
start_year=2000
start_month=1
start_day=1
current_year=2000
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
country0_debt=0x0p+0
country0_debt_repayment=0x0p+0
country0_spending_level=0x1p-1
country0_tax_rate=0x1p-1
country0_military_spending=0x1p-2
country0_army_strength=0x1.4p+3
country0_infrastructure_investment=0x0p+0
country0_corruption=0x1.3333333333333p-2
region_count=1
region0_id=aaa_cap
region0_country=aaa
region0_name=Cap
region0_unrest=0x1.999999999999ap-4
region0_baseline_unrest=0x1.999999999999ap-4
region0_production=0x1.4p+3
region0_high_unrest_days=0
region0_rebelling=0
region0_population=0x1.e848p+19
region0_infrastructure=0x1p-1
region0_unemployment=0x1.999999999999ap-5
region0_food=0x1.9p+6
region0_energy=0x1.9p+6
region0_materials=0x1.9p+6
region0_education=0x1.999999999999ap-2
region0_healthcare=0x1.999999999999ap-2
)";

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, v18);
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].approval, 0.5));

  const auto text = gsg::serialize_simulation(restored);
  GSG_EXPECT(text.find("version=53") != std::string::npos);
  GSG_EXPECT(text.find("approval") != std::string::npos);
}

GSG_TEST(reference_living_standard_leaves_approval_unchanged) {
  auto world = make_approval_world(0.5, 0.5, 0.0);
  world.apply_approval_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].approval, 0.5));
}

GSG_TEST(higher_output_per_person_raises_approval) {
  auto reference = make_approval_world(0.5, 0.5, 0.0);
  auto richer = make_approval_world(0.5, 0.5, 0.0);
  // 1.5x GDP per person → gap 0.5 → target shift 0.10 (under the 0.15 cap).
  for (auto& region : richer.regions()) {
    region.gdp = gsg::EconomyParams::k_default_region_gdp * 1.5;
  }
  const double shift =
      gsg::EconomyParams::k_approval_living_weight * 0.5;
  auto at_shift = make_approval_world(0.5 + shift, 0.5, 0.0);
  for (auto& region : at_shift.regions()) {
    region.gdp = gsg::EconomyParams::k_default_region_gdp * 1.5;
  }

  reference.apply_approval_day();
  richer.apply_approval_day();
  at_shift.apply_approval_day();

  GSG_EXPECT(nearly_equal(reference.countries()[0].approval, 0.5));
  GSG_EXPECT(nearly_equal(richer.countries()[0].approval,
                          0.5 + gsg::EconomyParams::k_approval_adjust_step));
  GSG_EXPECT(nearly_equal(at_shift.countries()[0].approval, 0.5 + shift));
}

GSG_TEST(lower_output_per_person_lowers_approval) {
  auto poorer = make_approval_world(0.5, 0.5, 0.0);
  for (auto& region : poorer.regions()) {
    region.gdp = gsg::EconomyParams::k_default_region_gdp * 0.5;
  }
  const double shift = gsg::EconomyParams::k_approval_living_weight * 0.5;
  auto at_shift = make_approval_world(0.5 - shift, 0.5, 0.0);
  for (auto& region : at_shift.regions()) {
    region.gdp = gsg::EconomyParams::k_default_region_gdp * 0.5;
  }

  poorer.apply_approval_day();
  at_shift.apply_approval_day();

  GSG_EXPECT(nearly_equal(poorer.countries()[0].approval,
                          0.5 - gsg::EconomyParams::k_approval_adjust_step));
  GSG_EXPECT(nearly_equal(at_shift.countries()[0].approval, 0.5 - shift));
}

GSG_TEST(living_standard_shift_is_capped) {
  const double cap = gsg::EconomyParams::k_approval_living_cap;
  auto rich = make_approval_world(0.5 + cap, 0.5, 0.0);
  auto collapsed = make_approval_world(0.5 - cap, 0.5, 0.0);
  for (auto& region : rich.regions()) {
    region.gdp = gsg::EconomyParams::k_default_region_gdp * 20.0;
  }
  for (auto& region : collapsed.regions()) {
    region.gdp = 0.0;
  }

  rich.apply_approval_day();
  collapsed.apply_approval_day();

  // Uncapped, 20x output would keep pulling approval up and zero output down.
  GSG_EXPECT(nearly_equal(rich.countries()[0].approval, 0.5 + cap));
  GSG_EXPECT(nearly_equal(collapsed.countries()[0].approval, 0.5 - cap));
}

GSG_TEST(zero_population_does_not_apply_living_standard) {
  auto world = make_approval_world(0.5, 0.5, 0.0);
  for (auto& region : world.regions()) {
    region.population = 0.0;
    region.gdp = 0.0;
  }
  world.apply_approval_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].approval, 0.5));
}

GSG_TEST(rebelling_regions_are_left_out_of_living_standard) {
  auto world = make_approval_world(0.5, 0.5, 0.0);
  // A rebelling region with no output and a huge population would crush the
  // ratio if it were counted. The other region stays at the reference.
  world.regions()[1].rebelling = true;
  world.regions()[1].gdp = 0.0;
  world.regions()[1].population =
      gsg::EconomyParams::k_default_region_population * 50.0;
  world.apply_approval_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].approval, 0.5));
}

GSG_TEST(approval_save_load_preserves_value) {
  gsg::Simulation original{};
  auto world = make_approval_world(0.37, 0.5, 0.0);
  original.world() = world;

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=53") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].approval, 0.37));
}
