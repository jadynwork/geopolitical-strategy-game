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
  a.army_strength = 0.0;
  gsg::CountryState b;
  b.id = "bbb";
  b.name = "Beta";
  b.iso2 = "BB";
  b.capital_region = "bbb_cap";
  b.army_strength = 0.0;
  gsg::CountryState c;
  c.id = "ccc";
  c.name = "Gamma";
  c.iso2 = "CC";
  c.capital_region = "ccc_cap";
  c.army_strength = 0.0;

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

  world.set_countries({a, b, c});
  world.set_regions(
      {region("aaa_cap", "aaa"), region("bbb_cap", "bbb"), region("ccc_cap", "ccc")});
  return world;
}

} // namespace

GSG_TEST(relations_default_neutral) {
  auto world = make_three_country_world();
  GSG_EXPECT(nearly_equal(world.relation_between("aaa", "bbb"), 0.0));
  GSG_EXPECT(nearly_equal(world.relation_between("bbb", "aaa"), 0.0));
  GSG_EXPECT(nearly_equal(world.stance_toward("aaa", "bbb"), 0.0));
  GSG_EXPECT(world.relations().size() == 3);
  for (double r : world.relations()) {
    GSG_EXPECT(nearly_equal(r, 0.0));
  }
  for (double s : world.stances()) {
    GSG_EXPECT(nearly_equal(s, 0.0));
  }
}

GSG_TEST(relations_stance_moves_toward_and_clamps) {
  auto world = make_three_country_world();
  GSG_EXPECT(world.set_stance("aaa", "bbb", 1.0));
  // Other side stays 0 → target 0.5
  for (int i = 0; i < 10; ++i) {
    world.apply_relations_day();
  }
  const double after_10 = world.relation_between("aaa", "bbb");
  GSG_EXPECT(after_10 > 0.0);
  GSG_EXPECT(nearly_equal(after_10, 10.0 * gsg::EconomyParams::k_relation_stance_step));

  // Drive to clamp at 1.0 with mutual max stance.
  world.set_stance("bbb", "aaa", 1.0);
  for (int i = 0; i < 1000; ++i) {
    world.apply_relations_day();
  }
  GSG_EXPECT(nearly_equal(world.relation_between("aaa", "bbb"), 1.0));

  world.set_stance("aaa", "bbb", -1.0);
  world.set_stance("bbb", "aaa", -1.0);
  for (int i = 0; i < 1000; ++i) {
    world.apply_relations_day();
  }
  GSG_EXPECT(nearly_equal(world.relation_between("aaa", "bbb"), -1.0));
}

GSG_TEST(relations_decay_toward_zero_without_stance) {
  auto world = make_three_country_world();
  world.set_relation("aaa", "bbb", 0.01);
  world.apply_relations_day();
  GSG_EXPECT(nearly_equal(world.relation_between("aaa", "bbb"),
                          0.01 - gsg::EconomyParams::k_relation_decay_step));
}

GSG_TEST(relations_hostile_blocks_trade_neutral_still_trades) {
  gsg::WorldState world;
  gsg::CountryState buyer;
  buyer.id = "buy";
  buyer.name = "Buyer";
  buyer.iso2 = "BY";
  buyer.capital_region = "buy_cap";
  buyer.treasury = 50.0;
  buyer.army_strength = 0.0;
  gsg::CountryState hostile;
  hostile.id = "hos";
  hostile.name = "Hostile";
  hostile.iso2 = "HO";
  hostile.capital_region = "hos_cap";
  hostile.treasury = 20.0;
  hostile.army_strength = 0.0;
  gsg::CountryState friend_c;
  friend_c.id = "fri";
  friend_c.name = "Friend";
  friend_c.iso2 = "FR";
  friend_c.capital_region = "fri_cap";
  friend_c.treasury = 20.0;
  friend_c.army_strength = 0.0;

  auto mk = [](const char* id, const char* country, double food) {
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

  world.set_countries({buyer, hostile, friend_c});
  world.set_regions({mk("buy_cap", "buy", 0.0), mk("hos_cap", "hos", 500.0),
                     mk("fri_cap", "fri", 500.0)});
  world.set_relation("buy", "hos", gsg::EconomyParams::k_relation_hostile_threshold);
  // Neutral with friend (default 0).

  world.apply_international_trade_day();

  // Hostile seller skipped; buy from neutral friend instead.
  GSG_EXPECT(nearly_equal(world.regions()[0].food, 100.0));
  GSG_EXPECT(nearly_equal(world.regions()[1].food, 500.0)); // untouched
  GSG_EXPECT(nearly_equal(world.regions()[2].food, 400.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].last_food_exported, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[2].last_food_exported, 100.0));
}

GSG_TEST(relations_default_new_game_stays_neutral) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    gsg::Simulation sim{};
    sim.load_world_data(*result.world);
    for (double r : sim.world().relations()) {
      GSG_EXPECT(nearly_equal(r, 0.0));
    }
    sim.tick_one_day();
    for (double r : sim.world().relations()) {
      GSG_EXPECT(nearly_equal(r, 0.0));
    }
    for (const auto& c : sim.world().countries()) {
      GSG_EXPECT(nearly_equal(c.last_trade_balance, 0.0));
    }
    const auto report =
        gsg::make_country_report(sim.world(), sim.clock().current_date(), "US");
    GSG_EXPECT(report.has_value());
    GSG_EXPECT(report->hostile_partners.empty());
    GSG_EXPECT(report->friendly_partners.empty());
    const auto text = gsg::format_country_report(*report);
    GSG_EXPECT(text.find("hostile_partners=") != std::string::npos);
    GSG_EXPECT(text.find("friendly_partners=") != std::string::npos);
  }
}

GSG_TEST(relations_save_load_round_trip_and_old_save) {
  auto world = make_three_country_world();
  world.set_stance("aaa", "bbb", 0.8);
  world.set_stance("bbb", "aaa", 0.4);
  world.set_relation("aaa", "bbb", 0.25);
  world.set_relation("aaa", "ccc", -0.6);

  gsg::Simulation original{};
  {
    gsg::GameClock clock{gsg::CalendarDate{2026, 1, 1}};
    gsg::DeterministicRng rng{0x5E14710ULL};
    original.replace_state(std::move(clock), std::move(rng), std::move(world));
  }

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=50") != std::string::npos);
  GSG_EXPECT(text.find("relation_pair_count=") != std::string::npos);
  GSG_EXPECT(text.find("stance_count=") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(nearly_equal(restored.world().relation_between("aaa", "bbb"), 0.25));
  GSG_EXPECT(nearly_equal(restored.world().relation_between("aaa", "ccc"), -0.6));
  GSG_EXPECT(nearly_equal(restored.world().stance_toward("aaa", "bbb"), 0.8));
  GSG_EXPECT(nearly_equal(restored.world().stance_toward("bbb", "aaa"), 0.4));

  // Older v34 save (no relations block) loads neutral defaults.
  const std::string v34 = R"(GSGSAVE
version=34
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
country_count=2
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
country1_id=bbb
country1_name=Beta
country1_iso2=BB
country1_capital_region=bbb_cap
country1_treasury=0x1.9p+6
country1_debt=0x0p+0
country1_debt_repayment=0x0p+0
country1_spending_level=0x1p-1
country1_tax_rate=0x1p-1
country1_military_spending=0x1p-2
country1_army_strength=0x1.4p+3
country1_infrastructure_investment=0x0p+0
country1_education_investment=0x0p+0
country1_healthcare_investment=0x0p+0
country1_anti_corruption_spending=0x0p+0
country1_policing_spending=0x0p+0
country1_welfare_spending=0x0p+0
country1_research_spending=0x0p+0
country1_research_level=0x0p+0
country1_stability_spending=0x0p+0
country1_agriculture_spending=0x0p+0
country1_energy_spending=0x0p+0
country1_materials_spending=0x0p+0
country1_corruption=0x1.3333333333333p-2
country1_approval=0x1p-1
country1_inflation=0x1.47ae147ae147bp-6
country1_interest_rate=0x1.47ae147ae147bp-5
region_count=2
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
region1_id=bbb_cap
region1_country=bbb
region1_name=Cap
region1_unrest=0x0p+0
region1_baseline_unrest=0x0p+0
region1_production=0x1.4p+3
region1_high_unrest_days=0
region1_rebelling=0
region1_population=0x1.e848p+19
region1_infrastructure=0x1p-1
region1_unemployment=0x1.999999999999ap-5
region1_food=0x1.9p+6
region1_energy=0x1.9p+6
region1_materials=0x1.9p+6
region1_education=0x1.999999999999ap-2
region1_healthcare=0x1.999999999999ap-2
region1_crime=0x1.3333333333333p-2
region1_gdp=0x1.f4p+9
)";
  gsg::Simulation old{};
  gsg::deserialize_simulation(old, v34);
  GSG_EXPECT(nearly_equal(old.world().relation_between("aaa", "bbb"), 0.0));
  GSG_EXPECT(nearly_equal(old.world().stance_toward("aaa", "bbb"), 0.0));
  const auto upgraded = gsg::serialize_simulation(old);
  GSG_EXPECT(upgraded.find("version=50") != std::string::npos);
}

GSG_TEST(relations_determinism) {
  auto run = []() {
    auto world = make_three_country_world();
    world.set_stance("ccc", "aaa", -1.0);
    world.set_stance("aaa", "ccc", -0.5);
    for (int i = 0; i < 50; ++i) {
      world.apply_relations_day();
    }
    return world.relation_between("aaa", "ccc");
  };
  GSG_EXPECT(nearly_equal(run(), run()));
}

GSG_TEST(relations_report_lists_hostile_and_friendly) {
  auto world = make_three_country_world();
  world.set_relation("aaa", "bbb", -0.75);
  world.set_relation("aaa", "ccc", 0.8);
  const auto report =
      gsg::make_country_report(world, gsg::CalendarDate{2026, 1, 1}, "AA");
  GSG_EXPECT(report.has_value());
  GSG_EXPECT(report->hostile_partners.size() == 1);
  GSG_EXPECT(report->hostile_partners[0].id == "bbb");
  GSG_EXPECT(nearly_equal(report->hostile_partners[0].relation, -0.75));
  GSG_EXPECT(report->friendly_partners.size() == 1);
  GSG_EXPECT(report->friendly_partners[0].id == "ccc");
  GSG_EXPECT(nearly_equal(report->friendly_partners[0].relation, 0.8));
}
