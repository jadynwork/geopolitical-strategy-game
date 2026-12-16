#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <string>
#include <utility>

namespace {

[[nodiscard]] bool within_step(double before, double after) {
  return std::fabs(after - before) <= gsg::EconomyParams::k_ai_slider_step + 1e-12;
}

gsg::RegionState make_region(const char* id, const char* country, double unemployment) {
  gsg::RegionState region;
  region.id = id;
  region.country = country;
  region.name = "Cap";
  region.unrest = 0.0;
  region.baseline_unrest = 0.0;
  region.production = 10.0;
  region.infrastructure = gsg::EconomyParams::k_default_infrastructure;
  region.population = gsg::EconomyParams::k_default_region_population;
  region.gdp = gsg::EconomyParams::k_default_region_gdp;
  region.unemployment = unemployment;
  region.education = 0.5;
  region.healthcare = 0.5;
  region.crime = gsg::EconomyParams::k_default_crime;
  const double reserve =
      region.population * gsg::EconomyParams::k_food_consumption_per_population *
      gsg::EconomyParams::k_resource_shortage_coverage_days;
  region.food = reserve;
  region.energy = reserve;
  region.materials = reserve;
  return region;
}

gsg::CountryState make_country(const char* id, const char* iso) {
  gsg::CountryState country;
  country.id = id;
  country.name = id;
  country.iso2 = iso;
  country.capital_region = std::string(id) + "_cap";
  country.treasury = 20.0;
  country.debt = 0.0;
  country.army_strength = 10.0;
  country.approval = 0.60;
  country.inflation = gsg::EconomyParams::k_default_inflation;
  country.interest_rate = gsg::EconomyParams::k_default_interest_rate;
  return country;
}

/// Low tax and high spending so one economy day posts a deficit.
gsg::WorldState deficit_world() {
  auto country = make_country("aaa", "AA");
  country.tax_rate = 0.30;
  country.spending_level = 0.75;
  country.military_spending = 0.55;

  gsg::WorldState world;
  world.set_countries({country});
  world.set_regions({make_region("aaa_cap", "aaa", gsg::EconomyParams::k_default_unemployment)});
  return world;
}

gsg::WorldState unemployment_world() {
  auto country = make_country("bbb", "BB");
  country.tax_rate = gsg::EconomyParams::k_default_tax_rate;
  country.spending_level = gsg::EconomyParams::k_default_spending_level;
  country.military_spending = gsg::EconomyParams::k_default_military_spending;
  country.treasury = 500.0;

  gsg::WorldState world;
  world.set_countries({country});
  world.set_regions({make_region("bbb_cap", "bbb", 0.40)});
  return world;
}

struct Sliders {
  double tax;
  double spend;
  double military;
  double infra;
  double educate;
  double health;
  double anti;
  double police;
  double welfare;
  double research;
  double stability;
  double agriculture;
  double energy;
  double materials;
  double repay;
};

[[nodiscard]] Sliders sliders_of(const gsg::CountryState& country) {
  return {country.tax_rate,
          country.spending_level,
          country.military_spending,
          country.infrastructure_investment,
          country.education_investment,
          country.healthcare_investment,
          country.anti_corruption_spending,
          country.policing_spending,
          country.welfare_spending,
          country.research_spending,
          country.stability_spending,
          country.agriculture_spending,
          country.energy_spending,
          country.materials_spending,
          country.debt_repayment};
}

void expect_within_step(const Sliders& before, const Sliders& after) {
  GSG_EXPECT(within_step(before.tax, after.tax));
  GSG_EXPECT(within_step(before.spend, after.spend));
  GSG_EXPECT(within_step(before.military, after.military));
  GSG_EXPECT(within_step(before.infra, after.infra));
  GSG_EXPECT(within_step(before.educate, after.educate));
  GSG_EXPECT(within_step(before.health, after.health));
  GSG_EXPECT(within_step(before.anti, after.anti));
  GSG_EXPECT(within_step(before.police, after.police));
  GSG_EXPECT(within_step(before.welfare, after.welfare));
  GSG_EXPECT(within_step(before.research, after.research));
  GSG_EXPECT(within_step(before.stability, after.stability));
  GSG_EXPECT(within_step(before.agriculture, after.agriculture));
  GSG_EXPECT(within_step(before.energy, after.energy));
  GSG_EXPECT(within_step(before.materials, after.materials));
  GSG_EXPECT(within_step(before.repay, after.repay));
}

} // namespace

GSG_TEST(ai_deficit_raises_taxes_or_cuts_spending) {
  auto world = deficit_world();
  world.apply_economy_day();
  GSG_EXPECT(world.countries()[0].period.budget_balance < 0.0);

  const auto before = sliders_of(world.countries()[0]);
  world.apply_ai_governments();
  const auto mid = sliders_of(world.countries()[0]);
  expect_within_step(before, mid);

  const bool tightened = mid.tax > before.tax || mid.spend < before.spend ||
                         mid.military < before.military || mid.welfare < before.welfare ||
                         mid.infra < before.infra;
  GSG_EXPECT(tightened);

  world.apply_ai_governments();
  const auto after = sliders_of(world.countries()[0]);
  expect_within_step(mid, after);
  GSG_EXPECT(after.tax + 1e-12 >= mid.tax);
  GSG_EXPECT(after.spend <= mid.spend + 1e-12);
  GSG_EXPECT(after.military <= mid.military + 1e-12);
}

GSG_TEST(ai_high_unemployment_stimulates) {
  auto world = unemployment_world();
  GSG_EXPECT(world.countries()[0].period.budget_balance == 0.0);
  GSG_EXPECT(world.regions()[0].unemployment > 0.20);

  const auto before = sliders_of(world.countries()[0]);
  world.apply_ai_governments();
  const auto mid = sliders_of(world.countries()[0]);
  expect_within_step(before, mid);

  const bool stimulated = mid.tax < before.tax || mid.spend > before.spend ||
                          mid.welfare > before.welfare || mid.infra > before.infra ||
                          mid.educate > before.educate || mid.research > before.research;
  GSG_EXPECT(stimulated);

  world.apply_ai_governments();
  const auto after = sliders_of(world.countries()[0]);
  expect_within_step(mid, after);
  GSG_EXPECT(after.tax <= mid.tax + 1e-12);
  GSG_EXPECT(after.spend + 1e-12 >= mid.spend);
  GSG_EXPECT(after.welfare + 1e-12 >= mid.welfare);
  GSG_EXPECT(after.infra + 1e-12 >= mid.infra);
}

GSG_TEST(ai_player_country_is_unchanged) {
  auto player = make_country("player", "PL");
  player.tax_rate = 0.30;
  player.spending_level = 0.75;
  player.military_spending = 0.55;
  player.welfare_spending = 0.20;
  auto other = make_country("other", "OT");
  other.tax_rate = 0.30;
  other.spending_level = 0.75;
  other.military_spending = 0.55;

  gsg::WorldState world;
  world.set_countries({player, other});
  world.set_regions({make_region("player_cap", "player", 0.40),
                     make_region("other_cap", "other", 0.40)});
  world.apply_economy_day();
  GSG_EXPECT(world.set_player_country("player"));

  const gsg::CountryState player_before = world.countries()[0];
  const auto other_before = sliders_of(world.countries()[1]);
  world.apply_ai_governments();

  GSG_EXPECT(world.countries()[0] == player_before);
  GSG_EXPECT(world.player_country() == "player");
  const auto other_after = sliders_of(world.countries()[1]);
  const bool other_moved = other_after.tax != other_before.tax ||
                           other_after.spend != other_before.spend ||
                           other_after.welfare != other_before.welfare ||
                           other_after.military != other_before.military;
  GSG_EXPECT(other_moved);
}

GSG_TEST(ai_government_is_deterministic) {
  GSG_EXPECT(gsg::government_personality("qa") == gsg::government_personality("QA"));
  GSG_EXPECT(gsg::government_personality("us") == gsg::government_personality("us"));

  auto first = deficit_world();
  auto second = deficit_world();
  first.apply_economy_day();
  second.apply_economy_day();
  first.apply_ai_governments();
  second.apply_ai_governments();
  first.apply_ai_governments();
  second.apply_ai_governments();
  GSG_EXPECT(first == second);

  auto jobless_a = unemployment_world();
  auto jobless_b = unemployment_world();
  jobless_a.apply_ai_governments();
  jobless_b.apply_ai_governments();
  GSG_EXPECT(jobless_a == jobless_b);

  gsg::SimulationConfig cfg{};
  cfg.start_date = {2026, 1, 20};
  cfg.rng_seed = 0xA17A1ULL;

  auto month = deficit_world();
  auto bystander = make_country("player", "PL");
  bystander.tax_rate = 0.44;
  bystander.spending_level = 0.41;
  auto countries = month.countries();
  countries.push_back(bystander);
  auto regions = month.regions();
  regions.push_back(make_region("player_cap", "player", 0.05));
  month.set_countries(std::move(countries));
  month.set_regions(std::move(regions));
  GSG_EXPECT(month.set_player_country("player"));

  gsg::Simulation sim_a{cfg};
  gsg::Simulation sim_b{cfg};
  sim_a.world() = month;
  sim_b.world() = month;

  const double player_tax = sim_a.world().find_country("player")->tax_rate;
  const double player_spend = sim_a.world().find_country("player")->spending_level;
  const double ai_tax = sim_a.world().find_country("aaa")->tax_rate;

  for (int day = 0; day < 12; ++day) {
    sim_a.tick_one_day();
    sim_b.tick_one_day();
  }

  GSG_EXPECT(sim_a == sim_b);
  GSG_EXPECT(sim_a.clock().current_date().month == 2);
  const auto* player_after = sim_a.world().find_country("player");
  const auto* ai_after = sim_a.world().find_country("aaa");
  GSG_EXPECT(player_after->tax_rate == player_tax);
  GSG_EXPECT(player_after->spending_level == player_spend);
  GSG_EXPECT(ai_after->tax_rate > ai_tax);
}
