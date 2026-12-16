#include "gsg/sim/report.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <string>

namespace {

[[nodiscard]] bool nearly_equal(double a, double b, double eps = 1e-9) {
  return std::fabs(a - b) < eps;
}

gsg::WorldState make_two_region_player_world() {
  gsg::WorldState world;
  gsg::CountryState a;
  a.id = "aaa";
  a.name = "Alpha";
  a.iso2 = "AA";
  a.capital_region = "aaa_cap";
  a.treasury = 200.0;
  a.army_strength = 10.0;
  a.research_level = 0.0;
  gsg::CountryState b;
  b.id = "bbb";
  b.name = "Beta";
  b.iso2 = "BB";
  b.capital_region = "bbb_cap";
  b.treasury = 50.0;
  b.army_strength = 0.0;

  auto region = [](const char* id, const char* country) {
    gsg::RegionState r;
    r.id = id;
    r.country = country;
    r.name = id;
    r.population = gsg::EconomyParams::k_default_region_population;
    r.gdp = 1000.0;
    r.food = 100.0;
    r.energy = 100.0;
    r.materials = 100.0;
    return r;
  };

  world.set_countries({a, b});
  world.set_regions({region("aaa_cap", "aaa"), region("aaa_east", "aaa"),
                     region("bbb_cap", "bbb")});
  return world;
}

} // namespace

GSG_TEST(budget_readout_tracks_existing_daily_effects) {
  auto world = make_two_region_player_world();
  GSG_EXPECT(world.set_player_country("aaa"));

  gsg::WorldState::PlayerDomesticBudget budget;
  budget.agriculture = 1.0;
  budget.energy = 0.5;
  budget.materials = 0.25;
  budget.research = 1.0;
  budget.military = 1.0; // above default 0.25 → army growth
  GSG_EXPECT(world.apply_player_domestic_budget(budget));

  // Before economy day, deltas are zero.
  {
    const auto before =
        gsg::make_player_budget_readout(world, gsg::CalendarDate{2026, 1, 1}, "aaa");
    GSG_EXPECT(before.has_value());
    GSG_EXPECT(nearly_equal(before->agriculture_spending, 1.0));
    GSG_EXPECT(nearly_equal(before->food_delta, 0.0));
    GSG_EXPECT(nearly_equal(before->budget_treasury_cost, 0.0));
  }

  const double food0 = world.regions()[0].food + world.regions()[1].food;
  const double energy0 = world.regions()[0].energy + world.regions()[1].energy;
  const double materials0 = world.regions()[0].materials + world.regions()[1].materials;
  const double research0 = world.find_country("aaa")->research_level;
  const double army0 = world.find_country("aaa")->army_strength;

  world.apply_economy_day();

  const double owned = 2.0;
  const double expected_food =
      gsg::EconomyParams::k_placeholder_agriculture_food_gain * 1.0 * owned;
  const double expected_energy =
      gsg::EconomyParams::k_placeholder_energy_stock_gain * 0.5 * owned;
  const double expected_materials =
      gsg::EconomyParams::k_placeholder_materials_stock_gain * 0.25 * owned;
  const double expected_research =
      gsg::EconomyParams::k_research_level_gain * 1.0 -
      gsg::EconomyParams::k_research_level_decay;
  const double expected_army =
      gsg::EconomyParams::k_placeholder_army_growth_per_region *
      (1.0 - gsg::EconomyParams::k_default_military_spending) * owned;
  const double expected_cost =
      gsg::EconomyParams::k_placeholder_agriculture_cost_per_region * 1.0 * owned +
      gsg::EconomyParams::k_placeholder_energy_cost_per_region * 0.5 * owned +
      gsg::EconomyParams::k_placeholder_materials_cost_per_region * 0.25 * owned +
      gsg::EconomyParams::k_placeholder_research_cost_per_region * 1.0 * owned +
      gsg::EconomyParams::k_placeholder_military_cost_per_region * 1.0 * owned;

  GSG_EXPECT(nearly_equal(world.regions()[0].food + world.regions()[1].food,
                          food0 + expected_food));
  GSG_EXPECT(nearly_equal(world.regions()[0].energy + world.regions()[1].energy,
                          energy0 + expected_energy));
  GSG_EXPECT(nearly_equal(world.regions()[0].materials + world.regions()[1].materials,
                          materials0 + expected_materials));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->research_level,
                          research0 + expected_research));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->army_strength, army0 + expected_army));

  const auto date = gsg::CalendarDate{2026, 1, 2};
  const auto readout = gsg::make_player_budget_readout(world, date, "AA");
  GSG_EXPECT(readout.has_value());
  GSG_EXPECT(readout->id == "aaa");
  GSG_EXPECT(nearly_equal(readout->agriculture_spending, 1.0));
  GSG_EXPECT(nearly_equal(readout->energy_spending, 0.5));
  GSG_EXPECT(nearly_equal(readout->materials_spending, 0.25));
  GSG_EXPECT(nearly_equal(readout->research_spending, 1.0));
  GSG_EXPECT(nearly_equal(readout->military_spending, 1.0));
  GSG_EXPECT(nearly_equal(readout->food_delta, expected_food));
  GSG_EXPECT(nearly_equal(readout->energy_delta, expected_energy));
  GSG_EXPECT(nearly_equal(readout->materials_delta, expected_materials));
  GSG_EXPECT(nearly_equal(readout->research_level_delta, expected_research));
  GSG_EXPECT(nearly_equal(readout->army_strength_delta, expected_army));
  GSG_EXPECT(nearly_equal(readout->budget_treasury_cost, expected_cost));

  const auto text = gsg::format_player_budget_readout(*readout);
  GSG_EXPECT(text.find("PLACEHOLDER") != std::string::npos);
  GSG_EXPECT(text.find("agriculture_spending=") != std::string::npos);
  GSG_EXPECT(text.find("food_delta=") != std::string::npos);
  GSG_EXPECT(text.find("budget_treasury_cost=") != std::string::npos);

  // Other country unchanged / zero budget effects when spend defaults.
  const auto other = gsg::make_player_budget_readout(world, date, "bbb");
  GSG_EXPECT(other.has_value());
  GSG_EXPECT(nearly_equal(other->food_delta, 0.0));
  GSG_EXPECT(nearly_equal(other->budget_treasury_cost,
                          gsg::EconomyParams::k_placeholder_military_cost_per_region *
                              gsg::EconomyParams::k_default_military_spending * 1.0));
}

GSG_TEST(budget_readout_unknown_iso_and_old_save) {
  auto world = make_two_region_player_world();
  GSG_EXPECT(!gsg::make_player_budget_readout(world, gsg::CalendarDate{2026, 1, 1}, "ZZ"));

  world.set_player_country("aaa");
  gsg::WorldState::PlayerDomesticBudget budget;
  budget.agriculture = 0.5;
  budget.energy = 0.5;
  budget.materials = 0.5;
  budget.research = 0.5;
  budget.military = 0.5;
  GSG_EXPECT(world.apply_player_domestic_budget(budget));
  world.apply_economy_day();

  gsg::Simulation original{};
  {
    gsg::GameClock clock{gsg::CalendarDate{2026, 1, 1}};
    gsg::DeterministicRng rng{0x42554448ULL};
    original.replace_state(std::move(clock), std::move(rng), std::move(world));
  }
  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=40") != std::string::npos);
  // Ephemeral deltas are not persisted.
  GSG_EXPECT(text.find("last_agriculture_food_gain") == std::string::npos);
  GSG_EXPECT(text.find("budget_treasury_cost") == std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored.world().player_country() == "aaa");
  GSG_EXPECT(nearly_equal(restored.world().find_country("aaa")->agriculture_spending, 0.5));
  // Loaded ephemeral deltas start at zero until the next economy day.
  GSG_EXPECT(nearly_equal(restored.world().find_country("aaa")->last_agriculture_food_gain, 0.0));
  GSG_EXPECT(nearly_equal(restored.world().find_country("aaa")->last_budget_treasury_cost, 0.0));
}
