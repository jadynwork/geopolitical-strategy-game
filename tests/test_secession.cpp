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

gsg::WorldState make_two_region_parent() {
  gsg::WorldState world;
  gsg::CountryState parent;
  parent.id = "parent";
  parent.name = "Parent";
  parent.iso2 = "PA";
  parent.capital_region = "keep";
  parent.treasury = 100.0;
  parent.debt = 40.0;
  parent.army_strength = 10.0;

  gsg::RegionState keep;
  keep.id = "keep";
  keep.country = "parent";
  keep.name = "Keep";
  keep.unrest = 0.10;
  keep.baseline_unrest = 0.10;
  keep.gdp = 1000.0;
  keep.population = gsg::EconomyParams::k_default_region_population;
  keep.food = 9000.0;
  keep.energy = 9000.0;
  keep.materials = 9000.0;

  gsg::RegionState leave;
  leave.id = "leave";
  leave.country = "parent";
  leave.name = "Leave";
  leave.unrest = 0.80;
  leave.baseline_unrest = 0.80;
  leave.gdp = 1000.0;
  leave.population = gsg::EconomyParams::k_default_region_population;
  leave.food = 500.0;
  leave.energy = 600.0;
  leave.materials = 700.0;

  world.set_countries({parent});
  world.set_regions({keep, leave});
  return world;
}

void force_rebelling(gsg::RegionState& region, std::uint32_t days) {
  region.unrest = 0.80;
  region.rebelling = true;
  region.rebelling_days = days;
  region.high_unrest_days = gsg::EconomyParams::k_rebellion_days_required;
}

} // namespace

GSG_TEST(secession_default_new_game_unchanged) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    gsg::Simulation sim{};
    sim.load_world_data(*result.world);
    const std::size_t countries_before = sim.world().country_count();
    const std::size_t regions_before = sim.world().region_count();
    sim.tick_one_day();
    GSG_EXPECT(sim.world().country_count() == countries_before);
    GSG_EXPECT(sim.world().region_count() == regions_before);
    for (const auto& r : sim.world().regions()) {
      GSG_EXPECT(!r.rebelling);
      GSG_EXPECT(r.rebelling_days == 0);
    }
    for (const auto& c : sim.world().countries()) {
      GSG_EXPECT(c.seceded_from.empty());
    }
  }
}

GSG_TEST(a_country_does_not_secede_from_itself) {
  // D-012: both regions ready to secede on the same day → no breakaway.
  auto world = make_two_region_parent();
  const auto ready = gsg::EconomyParams::k_secession_rebelling_days_required;
  force_rebelling(world.regions()[0], ready);
  force_rebelling(world.regions()[1], ready);
  world.apply_rebellion_day();
  GSG_EXPECT(world.country_count() == 1);
  GSG_EXPECT(world.regions()[0].country == "parent");
  GSG_EXPECT(world.regions()[1].country == "parent");

  // A breakaway that rebels in turn does not spawn another country from its
  // only region.
  auto split = make_two_region_parent();
  force_rebelling(split.regions()[1], ready);
  split.apply_rebellion_day();
  GSG_EXPECT(split.country_count() == 2);
  force_rebelling(split.regions()[1], ready);
  split.apply_rebellion_day();
  GSG_EXPECT(split.country_count() == 2);
  GSG_EXPECT(split.regions()[1].country == "s_leave");
}

GSG_TEST(secession_on_documented_day_not_before) {
  // Start two days before the threshold: first day must not secede.
  auto world = make_two_region_parent();
  force_rebelling(world.regions()[1],
                  gsg::EconomyParams::k_secession_rebelling_days_required - 2);
  world.regions()[1].unrest = 0.80;
  world.apply_rebellion_day();
  GSG_EXPECT(world.country_count() == 1);
  GSG_EXPECT(world.regions()[1].country == "parent");
  GSG_EXPECT(world.regions()[1].rebelling);
  GSG_EXPECT(world.regions()[1].rebelling_days ==
             gsg::EconomyParams::k_secession_rebelling_days_required - 1);

  world.regions()[1].unrest = 0.80;
  world.apply_rebellion_day();
  GSG_EXPECT(world.country_count() == 2);
  GSG_EXPECT(world.regions()[1].country == "s_leave");
  GSG_EXPECT(!world.regions()[1].rebelling);
  GSG_EXPECT(world.regions()[1].rebelling_days == 0);
  GSG_EXPECT(world.countries()[1].seceded_from == "parent");
  GSG_EXPECT(world.countries()[1].id == "s_leave");
  GSG_EXPECT(world.countries()[1].iso2 == "X0");
  GSG_EXPECT(world.countries()[1].capital_region == "leave");
}

GSG_TEST(secession_conserves_treasury_debt_and_army) {
  auto world = make_two_region_parent();
  world.countries()[0].army_strength = 20.0;
  const double cash_before =
      world.countries()[0].treasury - world.countries()[0].debt;
  force_rebelling(world.regions()[1],
                  gsg::EconomyParams::k_secession_rebelling_days_required - 1);
  world.regions()[1].unrest = 0.80;
  // Same-day tie-down happens before the split. A region this far into its
  // rebellion is in civil war, which ties down extra army on top.
  const double army_after_tie =
      20.0 - 0.5 * (gsg::EconomyParams::k_rebellion_army_tie_down_share +
                    gsg::EconomyParams::k_civil_war_army_tie_down_share);
  world.apply_rebellion_day();

  GSG_EXPECT(world.country_count() == 2);
  // Equal GDP → half treasury/debt/army each (army after tie-down).
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 50.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, 20.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].treasury, 50.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].debt, 20.0));
  const double cash_after = (world.countries()[0].treasury - world.countries()[0].debt) +
                            (world.countries()[1].treasury - world.countries()[1].debt);
  GSG_EXPECT(nearly_equal(cash_after, cash_before));
  GSG_EXPECT(nearly_equal(world.countries()[0].army_strength, army_after_tie * 0.5));
  GSG_EXPECT(nearly_equal(world.countries()[1].army_strength, army_after_tie * 0.5));
  GSG_EXPECT(nearly_equal(world.countries()[0].army_strength +
                              world.countries()[1].army_strength,
                          army_after_tie));
  // Breakaway does not also receive the default starting army.
  GSG_EXPECT(!nearly_equal(world.countries()[1].army_strength,
                           gsg::EconomyParams::k_placeholder_initial_army_strength));
  GSG_EXPECT(nearly_equal(world.countries()[1].spending_level,
                          gsg::EconomyParams::k_default_spending_level));
  GSG_EXPECT(nearly_equal(world.countries()[1].tax_rate,
                          gsg::EconomyParams::k_default_tax_rate));

  // Stocks inherited.
  GSG_EXPECT(nearly_equal(world.regions()[1].food, 500.0));
  GSG_EXPECT(nearly_equal(world.regions()[1].energy, 600.0));
  GSG_EXPECT(nearly_equal(world.regions()[1].materials, 700.0));
  GSG_EXPECT(nearly_equal(world.regions()[1].gdp, 1000.0));
}

GSG_TEST(secession_two_same_day_conserves_army) {
  gsg::WorldState world;
  gsg::CountryState parent;
  parent.id = "parent";
  parent.name = "Parent";
  parent.iso2 = "PA";
  parent.capital_region = "keep";
  parent.treasury = 90.0;
  parent.debt = 30.0;
  parent.army_strength = 30.0;

  auto mk = [](const char* id, double unrest) {
    gsg::RegionState r;
    r.id = id;
    r.country = "parent";
    r.name = id;
    r.unrest = unrest;
    r.baseline_unrest = unrest;
    r.gdp = 1000.0;
    r.population = gsg::EconomyParams::k_default_region_population;
    r.food = 1000.0;
    r.energy = 1000.0;
    r.materials = 1000.0;
    return r;
  };
  world.set_countries({parent});
  world.set_regions({mk("keep", 0.10), mk("leave_a", 0.80), mk("leave_b", 0.80)});
  force_rebelling(world.regions()[1],
                  gsg::EconomyParams::k_secession_rebelling_days_required - 1);
  force_rebelling(world.regions()[2],
                  gsg::EconomyParams::k_secession_rebelling_days_required - 1);

  // Both regions are in civil war by now: insurgency plus civil-war tie-down.
  const double army_after_tie =
      30.0 - (2.0 / 3.0) * (gsg::EconomyParams::k_rebellion_army_tie_down_share +
                            gsg::EconomyParams::k_civil_war_army_tie_down_share);
  world.apply_rebellion_day();
  // Same parent, same day: one breakaway state holds both regions.
  GSG_EXPECT(world.country_count() == 2);
  GSG_EXPECT(world.regions()[1].country == world.regions()[2].country);
  GSG_EXPECT(world.regions()[1].country != "parent");
  double treasury_sum = 0.0;
  double debt_sum = 0.0;
  for (const auto& c : world.countries()) {
    treasury_sum += c.treasury;
    debt_sum += c.debt;
  }
  GSG_EXPECT(nearly_equal(treasury_sum, 90.0));
  GSG_EXPECT(nearly_equal(debt_sum, 30.0));
  double army_sum = 0.0;
  for (const auto& c : world.countries()) {
    army_sum += c.army_strength;
  }
  GSG_EXPECT(nearly_equal(army_sum, army_after_tie));
}

GSG_TEST(rebellion_ties_down_army_calm_unchanged) {
  auto calm = make_two_region_parent();
  calm.countries()[0].army_strength = 10.0;
  calm.regions()[0].unrest = 0.10;
  calm.regions()[1].unrest = 0.10;
  calm.apply_rebellion_day();
  GSG_EXPECT(nearly_equal(calm.countries()[0].army_strength, 10.0));
  GSG_EXPECT(nearly_equal(calm.countries()[0].last_army_tied_down, 0.0));

  auto rebel = make_two_region_parent();
  rebel.countries()[0].army_strength = 10.0;
  force_rebelling(rebel.regions()[1], 1);
  rebel.regions()[1].unrest = 0.80;
  rebel.apply_rebellion_day();
  GSG_EXPECT(nearly_equal(rebel.countries()[0].last_army_tied_down,
                          0.5 * gsg::EconomyParams::k_rebellion_army_tie_down_share));
  GSG_EXPECT(nearly_equal(rebel.countries()[0].army_strength,
                          10.0 - 0.5 * gsg::EconomyParams::k_rebellion_army_tie_down_share));
  // Floored at zero.
  auto tiny = make_two_region_parent();
  tiny.countries()[0].army_strength = 0.01;
  force_rebelling(tiny.regions()[1], 1);
  tiny.regions()[1].unrest = 0.80;
  tiny.apply_rebellion_day();
  GSG_EXPECT(nearly_equal(tiny.countries()[0].army_strength, 0.0));
}

GSG_TEST(secession_hostile_blocks_trade) {
  auto world = make_two_region_parent();
  force_rebelling(world.regions()[1],
                  gsg::EconomyParams::k_secession_rebelling_days_required - 1);
  world.regions()[1].unrest = 0.80;
  world.apply_rebellion_day();
  GSG_EXPECT(nearly_equal(world.relation_between("parent", "s_leave"),
                          gsg::EconomyParams::k_relation_hostile_threshold));

  // Parent short on food; breakaway has surplus — trade must not move stock.
  world.regions()[0].food = 0.0;
  world.regions()[0].production = 0.0;
  world.regions()[1].food = 500.0;
  world.regions()[1].production = 0.0;
  const double parent_treasury = world.countries()[0].treasury;
  const double brk_treasury = world.countries()[1].treasury;
  world.apply_international_trade_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].food, 0.0));
  GSG_EXPECT(nearly_equal(world.regions()[1].food, 500.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, parent_treasury));
  GSG_EXPECT(nearly_equal(world.countries()[1].treasury, brk_treasury));
  GSG_EXPECT(nearly_equal(world.countries()[0].last_trade_balance, 0.0));
}

GSG_TEST(secession_not_reversed_when_unrest_falls) {
  auto world = make_two_region_parent();
  force_rebelling(world.regions()[1],
                  gsg::EconomyParams::k_secession_rebelling_days_required - 1);
  world.regions()[1].unrest = 0.80;
  world.apply_rebellion_day();
  GSG_EXPECT(world.regions()[1].country == "s_leave");

  world.regions()[1].unrest = 0.10;
  world.apply_rebellion_day();
  GSG_EXPECT(world.regions()[1].country == "s_leave");
  GSG_EXPECT(world.countries()[1].seceded_from == "parent");
}

GSG_TEST(secession_save_load_and_old_save) {
  auto world = make_two_region_parent();
  force_rebelling(world.regions()[1],
                  gsg::EconomyParams::k_secession_rebelling_days_required - 1);
  world.regions()[1].unrest = 0.80;
  world.apply_rebellion_day();

  gsg::Simulation original{};
  {
    gsg::GameClock clock{gsg::CalendarDate{2026, 1, 1}};
    gsg::DeterministicRng rng{0x5ECED01ULL};
    original.replace_state(std::move(clock), std::move(rng), std::move(world));
  }
  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=46") != std::string::npos);
  GSG_EXPECT(text.find("rebelling_days=") != std::string::npos);
  GSG_EXPECT(text.find("seceded_from=") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored.world().country_count() == 2);
  GSG_EXPECT(restored.world().regions()[1].country == "s_leave");
  GSG_EXPECT(restored.world().countries()[1].seceded_from == "parent");
  GSG_EXPECT(nearly_equal(restored.world().relation_between("parent", "s_leave"),
                          gsg::EconomyParams::k_relation_hostile_threshold));

  // Older v35 save: no secessions / rebelling_days.
  const std::string v35 = R"(GSGSAVE
version=35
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
country0_education_investment=0x0p+0
country0_healthcare_investment=0x0p+0
country0_anti_corruption_spending=0x0p+0
country0_policing_spending=0x0p+0
country0_welfare_spending=0x0p+0
country0_research_spending=0x0p+0
country0_research_level=0x0p+0
country0_stability_spending=0x0p+0
country0_agriculture_spending=0x0p+0
country0_energy_spending=0x0p+0
country0_materials_spending=0x0p+0
country0_corruption=0x1.3333333333333p-2
country0_approval=0x1p-1
country0_inflation=0x1.47ae147ae147bp-6
country0_interest_rate=0x1.47ae147ae147bp-5
relation_pair_count=0
stance_count=0
region_count=1
region0_id=aaa_cap
region0_country=aaa
region0_name=Cap
region0_unrest=0x0p+0
region0_baseline_unrest=0x0p+0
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
region0_crime=0x1.3333333333333p-2
region0_gdp=0x1.f4p+9
)";
  gsg::Simulation old{};
  gsg::deserialize_simulation(old, v35);
  GSG_EXPECT(old.world().countries()[0].seceded_from.empty());
  GSG_EXPECT(old.world().regions()[0].rebelling_days == 0);
  GSG_EXPECT(old.world().regions()[0].country == "aaa");
  const auto upgraded = gsg::serialize_simulation(old);
  GSG_EXPECT(upgraded.find("version=46") != std::string::npos);
}

GSG_TEST(secession_determinism) {
  auto run = []() {
    auto world = make_two_region_parent();
    force_rebelling(world.regions()[1],
                    gsg::EconomyParams::k_secession_rebelling_days_required - 1);
    world.regions()[1].unrest = 0.80;
    world.apply_rebellion_day();
    return world;
  };
  const auto a = run();
  const auto b = run();
  GSG_EXPECT(a.countries()[1].id == b.countries()[1].id);
  GSG_EXPECT(a.countries()[1].iso2 == b.countries()[1].iso2);
  GSG_EXPECT(nearly_equal(a.countries()[0].treasury, b.countries()[0].treasury));
  GSG_EXPECT(nearly_equal(a.relation_between("parent", "s_leave"),
                          b.relation_between("parent", "s_leave")));
}

GSG_TEST(secession_report_fields) {
  auto world = make_two_region_parent();
  force_rebelling(world.regions()[1],
                  gsg::EconomyParams::k_secession_rebelling_days_required - 1);
  world.regions()[1].unrest = 0.80;
  world.apply_rebellion_day();

  const auto parent_report =
      gsg::make_country_report(world, gsg::CalendarDate{2026, 2, 1}, "PA");
  GSG_EXPECT(parent_report.has_value());
  GSG_EXPECT(parent_report->seceded_from.empty());
  GSG_EXPECT(parent_report->breakaway_countries.size() == 1);
  GSG_EXPECT(parent_report->breakaway_countries[0] == "s_leave");

  const auto brk_report =
      gsg::make_country_report(world, gsg::CalendarDate{2026, 2, 1}, "X0");
  GSG_EXPECT(brk_report.has_value());
  GSG_EXPECT(brk_report->seceded_from == "parent");
  GSG_EXPECT(brk_report->breakaway_countries.empty());

  const auto text = gsg::format_country_report(*parent_report);
  GSG_EXPECT(text.find("seceded_from=") != std::string::npos);
  GSG_EXPECT(text.find("breakaway_countries=s_leave") != std::string::npos);
  GSG_EXPECT(text.find("army_tied_down=") != std::string::npos);
}

GSG_TEST(secession_keeps_a_countrys_last_region) {
  // A country's only region cannot secede from its own country. That would
  // found a new state, leave the old one empty, and the new state, still in
  // revolt, would secede again 90 days later: the roster grew without end.
  gsg::WorldState world;
  gsg::CountryState solo;
  solo.id = "solo";
  solo.name = "Solo";
  solo.iso2 = "SO";
  solo.capital_region = "only";
  solo.treasury = 100.0;
  solo.debt = 40.0;
  solo.army_strength = 10.0;

  gsg::RegionState only;
  only.id = "only";
  only.country = "solo";
  only.name = "Only";
  only.unrest = 0.80;
  only.baseline_unrest = 0.80;
  only.gdp = 1000.0;
  only.population = gsg::EconomyParams::k_default_region_population;
  only.food = 9000.0;
  only.energy = 9000.0;
  only.materials = 9000.0;

  world.set_countries({solo});
  world.set_regions({only});
  force_rebelling(world.regions()[0], 0);

  // Well past the secession day: the region keeps its country. Its revolt
  // ends in a change of government (flags reset, approval back to default)
  // and may restart, but it never founds a state of its own.
  for (std::uint32_t day = 0;
       day < 3 * gsg::EconomyParams::k_secession_rebelling_days_required; ++day) {
    world.regions()[0].unrest = 0.80;
    world.apply_rebellion_day();
  }
  GSG_EXPECT(world.country_count() == 1);
  GSG_EXPECT(world.regions()[0].country == "solo");
}

GSG_TEST(full_rebellion_changes_government_instead_of_dissolving) {
  // Every region of the country is ready to secede: there is no parent left to
  // break away from, so the country keeps its regions and changes government
  // (gameplay call, stage 3.1). Approval resets and the revolt ends.
  auto world = make_two_region_parent();
  world.countries()[0].approval = 0.10;
  for (auto& region : world.regions()) {
    force_rebelling(region, gsg::EconomyParams::k_secession_rebelling_days_required - 1);
  }
  world.apply_rebellion_day();
  GSG_EXPECT(world.country_count() == 1);
  GSG_EXPECT(world.regions()[0].country == "parent");
  GSG_EXPECT(world.regions()[1].country == "parent");
  GSG_EXPECT(!world.regions()[0].rebelling);
  GSG_EXPECT(!world.regions()[1].rebelling);
  GSG_EXPECT(nearly_equal(world.countries()[0].approval, gsg::EconomyParams::k_default_approval));
}
