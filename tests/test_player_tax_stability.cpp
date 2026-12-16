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

[[nodiscard]] double mean_unrest(const gsg::WorldState& world, std::string_view country_id) {
  double sum = 0.0;
  std::size_t n = 0;
  for (const auto& region : world.regions()) {
    if (region.country == country_id) {
      sum += region.unrest;
      ++n;
    }
  }
  return n == 0 ? 0.0 : sum / static_cast<double>(n);
}

gsg::WorldState make_player_world(double unrest = 0.25) {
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

  auto region = [&](const char* id, const char* country) {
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

  world.set_countries({a, b});
  world.set_regions({region("aaa_cap", "aaa"), region("aaa_east", "aaa"),
                     region("bbb_cap", "bbb")});
  return world;
}

} // namespace

GSG_TEST(player_tax_and_stability_set_and_reject) {
  auto world = make_player_world();
  GSG_EXPECT(!world.apply_player_tax_rate(0.6));
  GSG_EXPECT(!world.apply_player_stability_spending(0.4));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->tax_rate,
                          gsg::EconomyParams::k_default_tax_rate));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->stability_spending,
                          gsg::EconomyParams::k_default_stability_spending));

  GSG_EXPECT(world.set_player_country("aaa"));
  GSG_EXPECT(world.apply_player_tax_rate(0.6));
  GSG_EXPECT(world.apply_player_stability_spending(0.4));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->tax_rate, 0.6));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->stability_spending, 0.4));

  const double prior_tax = world.find_country("aaa")->tax_rate;
  const double prior_stab = world.find_country("aaa")->stability_spending;
  GSG_EXPECT(!world.apply_player_tax_rate(1.5));
  GSG_EXPECT(!world.apply_player_tax_rate(-0.1));
  GSG_EXPECT(!world.apply_player_stability_spending(1.1));
  GSG_EXPECT(!world.apply_player_stability_spending(-0.01));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->tax_rate, prior_tax));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->stability_spending, prior_stab));

  // Boundaries accepted.
  GSG_EXPECT(world.apply_player_tax_rate(0.0));
  GSG_EXPECT(world.apply_player_tax_rate(1.0));
  GSG_EXPECT(world.apply_player_stability_spending(0.0));
  GSG_EXPECT(world.apply_player_stability_spending(1.0));
}

GSG_TEST(player_tax_higher_raises_unrest_over_days) {
  auto low = make_player_world(0.20);
  auto high = make_player_world(0.20);
  GSG_EXPECT(low.set_player_country("aaa"));
  GSG_EXPECT(high.set_player_country("aaa"));
  GSG_EXPECT(low.apply_player_tax_rate(0.25));
  GSG_EXPECT(high.apply_player_tax_rate(0.75));

  gsg::DeterministicRng rng_low{0x54415831ULL};
  gsg::DeterministicRng rng_high{0x54415831ULL};
  for (int day = 0; day < 5; ++day) {
    low.advance_day(rng_low);
    high.advance_day(rng_high);
  }

  GSG_EXPECT(mean_unrest(high, "aaa") > mean_unrest(low, "aaa"));
  // Other country untouched by player tax.
  GSG_EXPECT(nearly_equal(low.find_country("bbb")->tax_rate,
                          gsg::EconomyParams::k_default_tax_rate));
  GSG_EXPECT(nearly_equal(high.find_country("bbb")->tax_rate,
                          gsg::EconomyParams::k_default_tax_rate));
}

GSG_TEST(player_stability_lowers_unrest_and_costs_treasury) {
  auto none = make_player_world(0.40);
  auto full = make_player_world(0.40);
  GSG_EXPECT(none.set_player_country("aaa"));
  GSG_EXPECT(full.set_player_country("aaa"));
  GSG_EXPECT(none.apply_player_stability_spending(0.0));
  GSG_EXPECT(full.apply_player_stability_spending(1.0));

  none.apply_economy_day();
  full.apply_economy_day();

  GSG_EXPECT(full.find_country("aaa")->treasury < none.find_country("aaa")->treasury);
  // stability_cost = 3 * 1 * 2 owned = 6
  GSG_EXPECT(nearly_equal(none.find_country("aaa")->treasury - full.find_country("aaa")->treasury,
                          6.0));
  GSG_EXPECT(mean_unrest(full, "aaa") < mean_unrest(none, "aaa"));
}

GSG_TEST(player_tax_stability_in_summary_budget_and_save) {
  auto world = make_player_world();
  GSG_EXPECT(world.set_player_country("aaa"));
  GSG_EXPECT(world.apply_player_tax_rate(0.55));
  GSG_EXPECT(world.apply_player_stability_spending(0.35));

  const auto date = gsg::CalendarDate{2026, 2, 1};
  const auto summary = gsg::make_country_summary(world, date, "aaa");
  GSG_EXPECT(summary.has_value());
  GSG_EXPECT(nearly_equal(summary->tax_rate, 0.55));
  GSG_EXPECT(nearly_equal(summary->stability_spending, 0.35));
  const auto summary_text = gsg::format_country_summary(*summary);
  GSG_EXPECT(summary_text.find("tax_rate=") != std::string::npos);
  GSG_EXPECT(summary_text.find("stability_spending=") != std::string::npos);

  const auto readout = gsg::make_player_budget_readout(world, date, "AA");
  GSG_EXPECT(readout.has_value());
  GSG_EXPECT(nearly_equal(readout->tax_rate, 0.55));
  GSG_EXPECT(nearly_equal(readout->stability_spending, 0.35));

  gsg::Simulation original{};
  {
    gsg::GameClock clock{date};
    gsg::DeterministicRng rng{0x53544142ULL};
    original.replace_state(std::move(clock), std::move(rng), std::move(world));
  }
  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=40") != std::string::npos);
  GSG_EXPECT(text.find("version=41") == std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored.world().player_country() == "aaa");
  GSG_EXPECT(nearly_equal(restored.world().find_country("aaa")->tax_rate, 0.55));
  GSG_EXPECT(nearly_equal(restored.world().find_country("aaa")->stability_spending, 0.35));
}
