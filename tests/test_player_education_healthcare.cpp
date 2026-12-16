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

[[nodiscard]] double mean_education(const gsg::WorldState& world,
                                    std::string_view country_id) {
  double sum = 0.0;
  std::size_t n = 0;
  for (const auto& region : world.regions()) {
    if (region.country == country_id) {
      sum += region.education;
      ++n;
    }
  }
  return n == 0 ? 0.0 : sum / static_cast<double>(n);
}

[[nodiscard]] double mean_healthcare(const gsg::WorldState& world,
                                     std::string_view country_id) {
  double sum = 0.0;
  std::size_t n = 0;
  for (const auto& region : world.regions()) {
    if (region.country == country_id) {
      sum += region.healthcare;
      ++n;
    }
  }
  return n == 0 ? 0.0 : sum / static_cast<double>(n);
}

gsg::WorldState make_player_world() {
  gsg::WorldState world;
  gsg::CountryState a;
  a.id = "aaa";
  a.name = "Alpha";
  a.iso2 = "AA";
  a.capital_region = "aaa_cap";
  a.treasury = 200.0;
  a.army_strength = 0.0;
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
    r.unrest = 0.2;
    r.baseline_unrest = 0.2;
    r.population = gsg::EconomyParams::k_default_region_population;
    r.gdp = 1000.0;
    r.production = 10.0;
    r.education = gsg::EconomyParams::k_default_education;
    r.healthcare = gsg::EconomyParams::k_default_healthcare;
    r.food = 1000.0;
    r.energy = 1000.0;
    r.materials = 1000.0;
    return r;
  };

  world.set_countries({a, b});
  world.set_regions({region("aaa_cap", "aaa"), region("aaa_east", "aaa"),
                     region("bbb_cap", "bbb")});
  return world;
}

} // namespace

GSG_TEST(player_education_healthcare_set_and_reject) {
  auto world = make_player_world();
  GSG_EXPECT(!world.apply_player_education_investment(0.5));
  GSG_EXPECT(!world.apply_player_healthcare_investment(0.5));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->education_investment,
                          gsg::EconomyParams::k_default_education_investment));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->healthcare_investment,
                          gsg::EconomyParams::k_default_healthcare_investment));

  GSG_EXPECT(world.set_player_country("aaa"));
  GSG_EXPECT(world.apply_player_education_investment(0.5));
  GSG_EXPECT(world.apply_player_healthcare_investment(0.6));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->education_investment, 0.5));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->healthcare_investment, 0.6));

  const double prior_edu = world.find_country("aaa")->education_investment;
  const double prior_health = world.find_country("aaa")->healthcare_investment;
  GSG_EXPECT(!world.apply_player_education_investment(1.5));
  GSG_EXPECT(!world.apply_player_education_investment(-0.1));
  GSG_EXPECT(!world.apply_player_healthcare_investment(1.1));
  GSG_EXPECT(!world.apply_player_healthcare_investment(-0.01));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->education_investment, prior_edu));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->healthcare_investment, prior_health));

  GSG_EXPECT(world.apply_player_education_investment(0.0));
  GSG_EXPECT(world.apply_player_education_investment(1.0));
  GSG_EXPECT(world.apply_player_healthcare_investment(0.0));
  GSG_EXPECT(world.apply_player_healthcare_investment(1.0));
}

GSG_TEST(player_education_higher_raises_education_and_costs) {
  auto low = make_player_world();
  auto high = make_player_world();
  GSG_EXPECT(low.set_player_country("aaa"));
  GSG_EXPECT(high.set_player_country("aaa"));
  GSG_EXPECT(low.apply_player_education_investment(0.0));
  GSG_EXPECT(high.apply_player_education_investment(1.0));

  low.apply_economy_day();
  high.apply_economy_day();

  GSG_EXPECT(mean_education(high, "aaa") > mean_education(low, "aaa"));
  GSG_EXPECT(high.find_country("aaa")->treasury < low.find_country("aaa")->treasury);
  // educate_cost = 3 * 1 * 2 owned = 6
  GSG_EXPECT(nearly_equal(low.find_country("aaa")->treasury - high.find_country("aaa")->treasury,
                          6.0));
  GSG_EXPECT(nearly_equal(high.find_country("bbb")->education_investment,
                          gsg::EconomyParams::k_default_education_investment));
}

GSG_TEST(player_healthcare_higher_raises_healthcare_and_costs) {
  auto low = make_player_world();
  auto high = make_player_world();
  GSG_EXPECT(low.set_player_country("aaa"));
  GSG_EXPECT(high.set_player_country("aaa"));
  GSG_EXPECT(low.apply_player_healthcare_investment(0.0));
  GSG_EXPECT(high.apply_player_healthcare_investment(1.0));

  low.apply_economy_day();
  high.apply_economy_day();

  GSG_EXPECT(mean_healthcare(high, "aaa") > mean_healthcare(low, "aaa"));
  GSG_EXPECT(high.find_country("aaa")->treasury < low.find_country("aaa")->treasury);
  GSG_EXPECT(nearly_equal(low.find_country("aaa")->treasury - high.find_country("aaa")->treasury,
                          6.0));
}

GSG_TEST(player_education_healthcare_summary_budget_and_save) {
  auto world = make_player_world();
  GSG_EXPECT(world.set_player_country("aaa"));
  GSG_EXPECT(world.apply_player_education_investment(0.45));
  GSG_EXPECT(world.apply_player_healthcare_investment(0.65));

  const auto date = gsg::CalendarDate{2026, 2, 1};
  const auto summary = gsg::make_country_summary(world, date, "aaa");
  GSG_EXPECT(summary.has_value());
  GSG_EXPECT(nearly_equal(summary->education_investment, 0.45));
  GSG_EXPECT(nearly_equal(summary->healthcare_investment, 0.65));
  const auto summary_text = gsg::format_country_summary(*summary);
  GSG_EXPECT(summary_text.find("education_investment=") != std::string::npos);
  GSG_EXPECT(summary_text.find("healthcare_investment=") != std::string::npos);

  const auto readout = gsg::make_player_budget_readout(world, date, "AA");
  GSG_EXPECT(readout.has_value());
  GSG_EXPECT(nearly_equal(readout->education_investment, 0.45));
  GSG_EXPECT(nearly_equal(readout->healthcare_investment, 0.65));

  gsg::Simulation original{};
  {
    gsg::GameClock clock{date};
    gsg::DeterministicRng rng{0x45445548ULL};
    original.replace_state(std::move(clock), std::move(rng), std::move(world));
  }
  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=40") != std::string::npos);
  GSG_EXPECT(text.find("version=41") == std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored.world().player_country() == "aaa");
  GSG_EXPECT(nearly_equal(restored.world().find_country("aaa")->education_investment, 0.45));
  GSG_EXPECT(nearly_equal(restored.world().find_country("aaa")->healthcare_investment, 0.65));
}
