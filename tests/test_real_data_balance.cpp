// Guards for the real-data balance decisions D-005 (sustainable debt ratio),
// D-006 (living standards judged against each region's own baseline) and
// D-007 (trade payments in each party's budget units).

#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <string>

namespace {

[[nodiscard]] bool nearly_equal(double a, double b, double eps = 1e-9) {
  return std::fabs(a - b) <= eps * (1.0 + std::fabs(a) + std::fabs(b));
}

gsg::CountryState make_country(const char* id) {
  gsg::CountryState c;
  c.id = id;
  c.name = id;
  c.iso2 = "AA";
  c.capital_region = std::string(id) + "_cap";
  c.treasury = 100.0;
  c.debt = 0.0;
  c.army_strength = 0.0;
  return c;
}

gsg::RegionState make_region(const char* country, double population, double gdp) {
  gsg::RegionState r;
  r.id = std::string(country) + "_cap";
  r.country = country;
  r.name = "Cap";
  r.unrest = 0.1;
  r.baseline_unrest = 0.1;
  r.population = population;
  r.gdp = gdp;
  r.baseline_gdp = gdp;
  r.unemployment = gsg::EconomyParams::k_default_unemployment;
  return r;
}

gsg::WorldState one_country(double debt_ratio, double population = 1.0e6,
                            double gdp = gsg::EconomyParams::k_default_region_gdp) {
  gsg::WorldState world;
  auto c = make_country("aaa");
  c.debt = debt_ratio * gdp;
  world.set_countries({c});
  world.set_regions({make_region("aaa", population, gdp)});
  return world;
}

}  // namespace

GSG_TEST(debt_at_the_sustainable_ratio_carries_no_penalty) {
  const double ratio = gsg::EconomyParams::k_debt_sustainable_ratio;
  auto none = one_country(0.0);
  auto at = one_country(ratio);
  none.apply_stability_day();
  at.apply_stability_day();
  GSG_EXPECT(nearly_equal(none.regions()[0].unrest, at.regions()[0].unrest));
  none.apply_approval_day();
  at.apply_approval_day();
  GSG_EXPECT(nearly_equal(none.countries()[0].approval, at.countries()[0].approval));
  none.apply_gdp_day();
  at.apply_gdp_day();
  GSG_EXPECT(nearly_equal(none.regions()[0].gdp, at.regions()[0].gdp));
}

GSG_TEST(debt_above_the_sustainable_ratio_raises_unrest_and_lowers_gdp) {
  const double ratio = gsg::EconomyParams::k_debt_sustainable_ratio;
  auto at = one_country(ratio);
  auto above = one_country(ratio + 0.5);
  at.apply_stability_day();
  above.apply_stability_day();
  const double expected =
      gsg::EconomyParams::k_debt_unrest_rate * 0.5;  // below the daily cap
  GSG_EXPECT(nearly_equal(above.regions()[0].unrest - at.regions()[0].unrest, expected));
  at.apply_gdp_day();
  above.apply_gdp_day();
  GSG_EXPECT(above.regions()[0].gdp < at.regions()[0].gdp);
}

GSG_TEST(a_poor_region_at_its_own_baseline_is_not_penalised_for_being_poor) {
  // A region at 3% of the reference output per person, 40M people, sitting at
  // its own starting level, gets the same approval as a reference region.
  // Approval moves at most one step a day, so let both settle on the target.
  auto reference = one_country(0.0);
  auto poor = one_country(0.0, 4.0e7, 30.0);
  auto fallen = one_country(0.0, 4.0e7, 30.0);
  fallen.regions()[0].gdp = 15.0;  // half its own baseline
  for (int day = 0; day < 200; ++day) {
    reference.apply_approval_day();
    poor.apply_approval_day();
    fallen.apply_approval_day();
  }
  GSG_EXPECT(nearly_equal(reference.countries()[0].approval, poor.countries()[0].approval));
  // Falling below its own baseline still costs approval.
  GSG_EXPECT(fallen.countries()[0].approval < poor.countries()[0].approval);
}

GSG_TEST(baseline_gdp_round_trips_and_old_saves_use_the_fixed_reference) {
  gsg::Simulation sim{};
  auto world = one_country(0.0, 4.0e7, 30.0);
  sim.world().set_countries(world.countries());
  sim.world().set_regions(world.regions());
  auto text = gsg::serialize_simulation(sim);
  GSG_EXPECT(text.find("version=42") != std::string::npos);
  GSG_EXPECT(text.find("region0_baseline_gdp=") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored.world().regions()[0].baseline_gdp == 30.0);

  const auto ver = text.find("version=42");
  text.replace(ver, std::string("version=42").size(), "version=41");
  gsg::Simulation old{};
  gsg::deserialize_simulation(old, text);
  GSG_EXPECT(old.world().regions()[0].baseline_gdp ==
             gsg::EconomyParams::k_default_region_gdp);
}

GSG_TEST(trade_bill_does_not_depend_on_how_many_people_one_region_holds) {
  // Same per-person shortage, one buyer region with 1M people and one with
  // 10M (stocks scaled to match). The buyer's bill in its own budget units is
  // the same (D-007).
  auto make = [](double buyer_people) {
    gsg::WorldState world;
    world.set_countries({make_country("buy"), make_country("sel")});
    auto buy = make_region("buy", buyer_people, gsg::EconomyParams::k_default_region_gdp);
    buy.production = 0.0;
    buy.food = 0.0;
    buy.energy = 1000.0 * buyer_people / 1.0e6;
    buy.materials = 1000.0 * buyer_people / 1.0e6;
    auto sel = make_region("sel", 1.0e6, gsg::EconomyParams::k_default_region_gdp);
    sel.production = 0.0;
    sel.food = 1.0e6;
    sel.energy = 10000.0;
    sel.materials = 10000.0;
    world.set_regions({buy, sel});
    return world;
  };
  auto small = make(1.0e6);
  auto large = make(1.0e7);
  small.apply_international_trade_day();
  large.apply_international_trade_day();
  const double small_bill = 100.0 - small.countries()[0].treasury;
  const double large_bill = 100.0 - large.countries()[0].treasury;
  GSG_EXPECT(small_bill > 0.0);
  GSG_EXPECT(nearly_equal(small_bill, large_bill, 1e-6));
}

GSG_TEST(an_empty_treasury_below_the_sustainable_ratio_is_ordinary_borrowing) {
  // D-010: a deficit covered by borrowing at low debt is not a crisis.
  auto solvent = one_country(0.0);
  auto borrowing = one_country(0.3);
  borrowing.countries()[0].treasury = 0.0;
  solvent.apply_stability_day();
  borrowing.apply_stability_day();
  GSG_EXPECT(nearly_equal(solvent.regions()[0].unrest, borrowing.regions()[0].unrest));
  solvent.apply_approval_day();
  borrowing.apply_approval_day();
  GSG_EXPECT(nearly_equal(solvent.countries()[0].approval, borrowing.countries()[0].approval));

  // Past the ratio an empty treasury is still a crisis.
  auto crisis = one_country(0.7);
  crisis.countries()[0].treasury = 0.0;
  crisis.apply_stability_day();
  GSG_EXPECT(crisis.regions()[0].unrest >
             solvent.regions()[0].unrest +
                 0.5 * gsg::EconomyParams::k_placeholder_broke_unrest_raise);
}

GSG_TEST(heavy_debt_alone_settles_below_the_rebellion_line) {
  // D-008 + D-009: debt at three times GDP, treasury positive, nothing else
  // wrong. Unrest settles well short of the rebellion threshold.
  auto world = one_country(3.0);
  for (int day = 0; day < 2000; ++day) {
    world.apply_stability_day();
  }
  const double unrest = world.regions()[0].unrest;
  GSG_EXPECT(unrest > 0.1 + 0.1);  // a lasting strain above baseline 0.1
  GSG_EXPECT(unrest < gsg::EconomyParams::k_rebellion_unrest_threshold - 0.2);
}
