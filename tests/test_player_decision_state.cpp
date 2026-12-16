#include "gsg/sim/report.hpp"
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
  a.treasury = 175.0;
  a.debt = 12.5;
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
  c.treasury = 40.0;
  c.army_strength = 0.0;

  auto region = [](const char* id, const char* country, double unrest) {
    gsg::RegionState r;
    r.id = id;
    r.country = country;
    r.name = id;
    r.unrest = unrest;
    r.baseline_unrest = unrest;
    r.population = gsg::EconomyParams::k_default_region_population;
    r.gdp = 1000.0;
    r.production = 10.0;
    r.food = 1000.0;
    r.energy = 1000.0;
    r.materials = 1000.0;
    return r;
  };

  world.set_countries({a, b, c});
  world.set_regions({region("aaa_cap", "aaa", 0.2), region("aaa_east", "aaa", 0.4),
                     region("bbb_cap", "bbb", 0.1), region("ccc_cap", "ccc", 0.1)});
  return world;
}

} // namespace

GSG_TEST(player_decision_state_empty_without_player) {
  auto world = make_player_world();
  GSG_EXPECT(!gsg::make_player_decision_state(world, gsg::CalendarDate{2026, 1, 1}));
}

GSG_TEST(player_decision_state_matches_applied_controls) {
  auto world = make_player_world();
  GSG_EXPECT(world.set_player_country("aaa"));

  gsg::WorldState::PlayerDomesticBudget budget;
  budget.agriculture = 0.7;
  budget.energy = 0.6;
  budget.materials = 0.5;
  budget.research = 0.4;
  budget.military = 0.3;
  GSG_EXPECT(world.apply_player_domestic_budget(budget));
  GSG_EXPECT(world.apply_player_tax_rate(0.55));
  GSG_EXPECT(world.apply_player_stability_spending(0.35));
  GSG_EXPECT(world.apply_player_education_investment(0.45));
  GSG_EXPECT(world.apply_player_healthcare_investment(0.65));
  GSG_EXPECT(world.apply_player_stance("bbb", 0.8));
  GSG_EXPECT(world.apply_player_stance("ccc", -0.25));

  const auto date = gsg::CalendarDate{2026, 4, 2};
  const auto state = gsg::make_player_decision_state(world, date);
  GSG_EXPECT(state.has_value());
  GSG_EXPECT(state->id == "aaa");
  GSG_EXPECT(state->iso2 == "AA");
  GSG_EXPECT(state->name == "Alpha");
  GSG_EXPECT(state->date.to_string() == "2026-04-02");
  GSG_EXPECT(nearly_equal(state->agriculture_spending, 0.7));
  GSG_EXPECT(nearly_equal(state->energy_spending, 0.6));
  GSG_EXPECT(nearly_equal(state->materials_spending, 0.5));
  GSG_EXPECT(nearly_equal(state->research_spending, 0.4));
  GSG_EXPECT(nearly_equal(state->military_spending, 0.3));
  GSG_EXPECT(nearly_equal(state->tax_rate, 0.55));
  GSG_EXPECT(nearly_equal(state->stability_spending, 0.35));
  GSG_EXPECT(nearly_equal(state->education_investment, 0.45));
  GSG_EXPECT(nearly_equal(state->healthcare_investment, 0.65));
  GSG_EXPECT(nearly_equal(state->treasury, 175.0));
  GSG_EXPECT(nearly_equal(state->debt, 12.5));
  GSG_EXPECT(nearly_equal(state->gdp, 2000.0));
  GSG_EXPECT(nearly_equal(state->unrest, 0.3)); // (0.2 + 0.4) / 2
  GSG_EXPECT(state->stances.size() == 2);
  GSG_EXPECT(state->stances[0].find("bbb:") == 0);
  GSG_EXPECT(state->stances[1].find("ccc:") == 0);

  const auto* country = world.find_country("aaa");
  GSG_EXPECT(country != nullptr);
  GSG_EXPECT(nearly_equal(state->agriculture_spending, country->agriculture_spending));
  GSG_EXPECT(nearly_equal(state->energy_spending, country->energy_spending));
  GSG_EXPECT(nearly_equal(state->materials_spending, country->materials_spending));
  GSG_EXPECT(nearly_equal(state->research_spending, country->research_spending));
  GSG_EXPECT(nearly_equal(state->military_spending, country->military_spending));
  GSG_EXPECT(nearly_equal(state->tax_rate, country->tax_rate));
  GSG_EXPECT(nearly_equal(state->stability_spending, country->stability_spending));
  GSG_EXPECT(nearly_equal(state->education_investment, country->education_investment));
  GSG_EXPECT(nearly_equal(state->healthcare_investment, country->healthcare_investment));
  GSG_EXPECT(nearly_equal(state->treasury, country->treasury));
  GSG_EXPECT(nearly_equal(state->debt, country->debt));
  GSG_EXPECT(nearly_equal(world.stance_toward("aaa", "bbb"), 0.8));
  GSG_EXPECT(nearly_equal(world.stance_toward("aaa", "ccc"), -0.25));
}
