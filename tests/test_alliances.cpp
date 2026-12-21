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

void force_rebelling(gsg::RegionState& region, std::uint32_t days) {
  region.rebelling = true;
  region.rebelling_days = days;
  region.high_unrest_days = gsg::EconomyParams::k_rebellion_days_required;
}

} // namespace

GSG_TEST(alliances_default_new_game_none) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    gsg::Simulation sim{};
    sim.load_world_data(*result.world);
    for (char a : sim.world().alliances()) {
      GSG_EXPECT(a == 0);
    }
    sim.tick_one_day();
    for (char a : sim.world().alliances()) {
      GSG_EXPECT(a == 0);
    }
    const auto report =
        gsg::make_country_report(sim.world(), sim.clock().current_date(), "US");
    GSG_EXPECT(report.has_value());
    GSG_EXPECT(report->allies.empty());
  }
}

GSG_TEST(alliances_form_on_mutual_friendly_stances) {
  auto world = make_three_country_world();
  GSG_EXPECT(!world.allied("aaa", "bbb"));
  world.set_stance("aaa", "bbb", gsg::EconomyParams::k_relation_friendly_threshold);
  world.set_stance("bbb", "aaa", gsg::EconomyParams::k_relation_friendly_threshold);
  world.apply_relations_day();
  GSG_EXPECT(world.allied("aaa", "bbb"));
  GSG_EXPECT(world.allied("bbb", "aaa"));
  GSG_EXPECT(!world.allied("aaa", "ccc"));
}

GSG_TEST(alliances_one_sided_stance_does_not_form) {
  auto world = make_three_country_world();
  world.set_stance("aaa", "bbb", 1.0);
  world.set_stance("bbb", "aaa", 0.0);
  world.apply_relations_day();
  GSG_EXPECT(!world.allied("aaa", "bbb"));
}

GSG_TEST(alliances_end_when_stance_drops_or_relation_hostile) {
  auto world = make_three_country_world();
  world.set_stance("aaa", "bbb", 0.8);
  world.set_stance("bbb", "aaa", 0.8);
  world.set_relation("aaa", "bbb", 0.2);
  world.apply_relations_day();
  GSG_EXPECT(world.allied("aaa", "bbb"));

  world.set_stance("aaa", "bbb", 0.4);
  world.apply_relations_day();
  GSG_EXPECT(!world.allied("aaa", "bbb"));

  world.set_stance("aaa", "bbb", 0.8);
  world.set_relation("aaa", "bbb", 0.2);
  world.apply_relations_day();
  GSG_EXPECT(world.allied("aaa", "bbb"));
  // Becoming hostile clears the alliance immediately.
  world.set_relation("aaa", "bbb", gsg::EconomyParams::k_relation_hostile_threshold);
  GSG_EXPECT(!world.allied("aaa", "bbb"));
  // Hostile stances keep the pair from re-forming.
  world.set_stance("aaa", "bbb", -1.0);
  world.set_stance("bbb", "aaa", -1.0);
  world.apply_relations_day();
  GSG_EXPECT(!world.allied("aaa", "bbb"));
  GSG_EXPECT(world.relation_between("aaa", "bbb") <=
             gsg::EconomyParams::k_relation_hostile_threshold);
}

GSG_TEST(alliances_relation_drifts_toward_friendly) {
  auto allied = make_three_country_world();
  allied.set_stance("aaa", "bbb", gsg::EconomyParams::k_relation_friendly_threshold);
  allied.set_stance("bbb", "aaa", gsg::EconomyParams::k_relation_friendly_threshold);
  allied.set_relation("aaa", "bbb", 0.0);

  auto one_sided = make_three_country_world();
  // Same average stance target (0.5) but not mutual → no alliance.
  one_sided.set_stance("aaa", "bbb", 1.0);
  one_sided.set_stance("bbb", "aaa", 0.0);
  one_sided.set_relation("aaa", "bbb", 0.0);

  allied.apply_relations_day();
  one_sided.apply_relations_day();
  GSG_EXPECT(allied.allied("aaa", "bbb"));
  GSG_EXPECT(!one_sided.allied("aaa", "bbb"));
  const double expected_one =
      gsg::EconomyParams::k_relation_stance_step; // 0 → 0.5 by 0.002
  const double expected_allied =
      expected_one + gsg::EconomyParams::k_alliance_relation_step;
  GSG_EXPECT(nearly_equal(one_sided.relation_between("aaa", "bbb"), expected_one));
  GSG_EXPECT(nearly_equal(allied.relation_between("aaa", "bbb"), expected_allied));
  GSG_EXPECT(allied.relation_between("aaa", "bbb") >
             one_sided.relation_between("aaa", "bbb"));
}

GSG_TEST(alliances_save_load_round_trip_and_old_save) {
  auto world = make_three_country_world();
  world.set_stance("aaa", "bbb", 0.9);
  world.set_stance("bbb", "aaa", 0.9);
  world.set_relation("aaa", "bbb", 0.4);
  world.apply_relations_day();
  GSG_EXPECT(world.allied("aaa", "bbb"));

  gsg::Simulation original{};
  {
    gsg::GameClock clock{gsg::CalendarDate{2026, 1, 1}};
    gsg::DeterministicRng rng{0xA11ACEULL};
    original.replace_state(std::move(clock), std::move(rng), std::move(world));
  }
  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=52") != std::string::npos);
  GSG_EXPECT(text.find("alliance_count=1") != std::string::npos);
  GSG_EXPECT(text.find("alliance0_a=aaa") != std::string::npos);
  GSG_EXPECT(text.find("alliance0_b=bbb") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored.world().allied("aaa", "bbb"));
  GSG_EXPECT(!restored.world().allied("aaa", "ccc"));

  // Older v36 save (no alliance block) loads with no alliances.
  const std::string v36 = R"(GSGSAVE
version=36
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
country0_tax_rate=0x1.999999999999ap-3
country0_military_spending=0x1.999999999999ap-2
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
country0_interest_rate=0x1.47ae147ae147bp-6
country0_seceded_from=
country1_id=bbb
country1_name=Beta
country1_iso2=BB
country1_capital_region=bbb_cap
country1_treasury=0x1.9p+6
country1_debt=0x0p+0
country1_debt_repayment=0x0p+0
country1_spending_level=0x1p-1
country1_tax_rate=0x1.999999999999ap-3
country1_military_spending=0x1.999999999999ap-2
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
country1_interest_rate=0x1.47ae147ae147bp-6
country1_seceded_from=
relation_pair_count=1
relation0_a=aaa
relation0_b=bbb
relation0_score=0x1.999999999999ap-1
stance_count=2
stance0_from=aaa
stance0_toward=bbb
stance0_value=0x1.ccccccccccccdp-1
stance1_from=bbb
stance1_toward=aaa
stance1_value=0x1.ccccccccccccdp-1
region_count=2
region0_id=aaa_cap
region0_country=aaa
region0_name=aaa_cap
region0_unrest=0x1.999999999999ap-4
region0_baseline_unrest=0x1.999999999999ap-4
region0_population=0x1.86ap+13
region0_production=0x1.4p+3
region0_infrastructure=0x1.999999999999ap-2
region0_food=0x1.f4p+9
region0_energy=0x1.f4p+9
region0_materials=0x1.f4p+9
region0_unemployment=0x1.999999999999ap-3
region0_education=0x1.999999999999ap-2
region0_healthcare=0x1.999999999999ap-2
region0_crime=0x1.3333333333333p-2
region0_gdp=0x1.f4p+9
region0_high_unrest_days=0
region0_rebelling=0
region0_rebelling_days=0
region1_id=bbb_cap
region1_country=bbb
region1_name=bbb_cap
region1_unrest=0x1.999999999999ap-4
region1_baseline_unrest=0x1.999999999999ap-4
region1_population=0x1.86ap+13
region1_production=0x1.4p+3
region1_infrastructure=0x1.999999999999ap-2
region1_food=0x1.f4p+9
region1_energy=0x1.f4p+9
region1_materials=0x1.f4p+9
region1_unemployment=0x1.999999999999ap-3
region1_education=0x1.999999999999ap-2
region1_healthcare=0x1.999999999999ap-2
region1_crime=0x1.3333333333333p-2
region1_gdp=0x1.f4p+9
region1_high_unrest_days=0
region1_rebelling=0
region1_rebelling_days=0
)";
  gsg::Simulation old{};
  gsg::deserialize_simulation(old, v36);
  GSG_EXPECT(!old.world().allied("aaa", "bbb"));
  for (char a : old.world().alliances()) {
    GSG_EXPECT(a == 0);
  }
  const auto upgraded = gsg::serialize_simulation(old);
  GSG_EXPECT(upgraded.find("version=52") != std::string::npos);
  GSG_EXPECT(upgraded.find("alliance_count=0") != std::string::npos);
}

GSG_TEST(alliances_determinism) {
  auto run = []() {
    auto world = make_three_country_world();
    world.set_stance("aaa", "bbb", 0.7);
    world.set_stance("bbb", "aaa", 0.7);
    world.set_stance("aaa", "ccc", 0.6);
    world.set_stance("ccc", "aaa", 0.6);
    for (int i = 0; i < 20; ++i) {
      world.apply_relations_day();
    }
    return world.relation_between("aaa", "bbb") +
           world.relation_between("aaa", "ccc") +
           (world.allied("aaa", "bbb") ? 1.0 : 0.0) +
           (world.allied("aaa", "ccc") ? 2.0 : 0.0);
  };
  GSG_EXPECT(nearly_equal(run(), run()));
}

GSG_TEST(alliances_parent_breakaway_not_allied) {
  gsg::WorldState world;
  gsg::CountryState parent;
  parent.id = "parent";
  parent.name = "Parent";
  parent.iso2 = "PA";
  parent.capital_region = "keep";
  parent.treasury = 100.0;
  parent.debt = 40.0;
  parent.army_strength = 10.0;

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
  world.set_regions({mk("keep", 0.10), mk("leave", 0.80)});
  force_rebelling(world.regions()[1],
                  gsg::EconomyParams::k_secession_rebelling_days_required - 1);
  world.apply_rebellion_day();
  GSG_EXPECT(world.country_count() == 2);
  GSG_EXPECT(!world.allied("parent", world.countries()[1].id));
  world.apply_relations_day();
  GSG_EXPECT(!world.allied("parent", world.countries()[1].id));
}

GSG_TEST(alliances_report_lists_allies) {
  auto world = make_three_country_world();
  world.set_stance("aaa", "bbb", 0.9);
  world.set_stance("bbb", "aaa", 0.9);
  world.set_relation("aaa", "bbb", 0.5);
  world.apply_relations_day();
  const auto report =
      gsg::make_country_report(world, gsg::CalendarDate{2026, 1, 1}, "AA");
  GSG_EXPECT(report.has_value());
  GSG_EXPECT(report->allies.size() == 1);
  GSG_EXPECT(report->allies[0] == "bbb");
  const auto text = gsg::format_country_report(*report);
  GSG_EXPECT(text.find("allies=bbb") != std::string::npos);
}
