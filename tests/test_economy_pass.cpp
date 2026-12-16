#include "gsg/data/loader.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>

namespace fs = std::filesystem;

namespace {

[[nodiscard]] bool nearly_equal(double a, double b, double eps = 1e-12) {
  return std::fabs(a - b) < eps;
}

gsg::data::WorldData load_example_world() {
  fs::path root = fs::path("data") / "world" / "example";
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    root = fs::path(env) / "world" / "example";
  }
  const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(result.ok());
  return *result.world;
}

} // namespace

GSG_TEST(economy_pass_interest_charged_once_per_day) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "debtor";
  country.name = "Debtor";
  country.iso2 = "DB";
  country.capital_region = "none";
  country.treasury = 10.0;
  country.debt = 365.0;
  country.interest_rate = 0.04;
  country.inflation = 0.02;
  country.army_strength = 0.0;
  world.set_countries({country});
  world.set_regions({});

  gsg::DeterministicRng rng{1};
  world.advance_day(rng);

  // Single charge: 365 * 0.04 / 365 = 0.04, paid from treasury.
  GSG_EXPECT(nearly_equal(world.countries()[0].last_debt_interest, 0.04));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, 365.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 10.0 - 0.04));
}

GSG_TEST(economy_pass_default_new_game_stable_day_one) {
  const auto data = load_example_world();
  gsg::Simulation sim{};
  sim.load_world_data(data);

  for (const auto& c : sim.world().countries()) {
    GSG_EXPECT(nearly_equal(c.debt, 0.0));
    GSG_EXPECT(c.treasury > 0.0);
    GSG_EXPECT(nearly_equal(c.research_level, 0.0));
  }
  for (const auto& r : sim.world().regions()) {
    GSG_EXPECT(r.food > 0.0);
    GSG_EXPECT(r.energy > 0.0);
    GSG_EXPECT(r.materials > 0.0);
  }

  sim.tick_one_day();

  for (const auto& c : sim.world().countries()) {
    GSG_EXPECT(nearly_equal(c.debt, 0.0));
    GSG_EXPECT(c.treasury > 0.0);
    GSG_EXPECT(nearly_equal(c.research_level, 0.0));
  }
  for (const auto& r : sim.world().regions()) {
    // Starting ~90 days of use; day 1 must not empty stocks.
    GSG_EXPECT(r.food > 0.0);
    GSG_EXPECT(r.energy > 0.0);
    GSG_EXPECT(r.materials > 0.0);
  }
}

GSG_TEST(economy_pass_default_stocks_hold_near_start_over_days) {
  // Isolated default region: production covers use → stock stays near start.
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "aaa_cap";
  country.treasury = 100.0;
  gsg::RegionState region;
  region.id = "aaa_cap";
  region.country = "aaa";
  region.name = "Cap";
  region.production = gsg::EconomyParams::k_placeholder_region_production;
  region.infrastructure = gsg::EconomyParams::k_default_infrastructure;
  region.population = gsg::EconomyParams::k_default_region_population;
  const double start = gsg::EconomyParams::starting_resource_stock(region.population);
  region.food = start;
  region.energy = start;
  region.materials = start;
  world.set_countries({country});
  world.set_regions({region});

  for (int i = 0; i < 10; ++i) {
    world.apply_resources_day();
  }
  // Population is unchanged here (resources-only); stocks should stay at start.
  GSG_EXPECT(nearly_equal(world.regions()[0].food, start));
  GSG_EXPECT(nearly_equal(world.regions()[0].energy, start));
  GSG_EXPECT(nearly_equal(world.regions()[0].materials, start));
}

GSG_TEST(economy_pass_resources_respond_to_matching_spending) {
  auto make = [](double agri, double energy, double materials) {
    gsg::WorldState world;
    gsg::CountryState country;
    country.id = "aaa";
    country.name = "Alpha";
    country.iso2 = "AA";
    country.capital_region = "aaa_cap";
    country.agriculture_spending = agri;
    country.energy_spending = energy;
    country.materials_spending = materials;
    gsg::RegionState region;
    region.id = "aaa_cap";
    region.country = "aaa";
    region.name = "Cap";
    region.production = 10.0;
    region.infrastructure = 0.5;
    region.population = gsg::EconomyParams::k_default_region_population;
    region.food = 1000.0;
    region.energy = 1000.0;
    region.materials = 1000.0;
    world.set_countries({country});
    world.set_regions({region});
    return world;
  };

  auto baseline = make(0.0, 0.0, 0.0);
  auto agri = make(1.0, 0.0, 0.0);
  auto energy = make(0.0, 1.0, 0.0);
  auto materials = make(0.0, 0.0, 1.0);
  baseline.apply_resources_day();
  agri.apply_resources_day();
  energy.apply_resources_day();
  materials.apply_resources_day();

  // Primary spend raises its resource more than the other two.
  GSG_EXPECT(agri.regions()[0].food > baseline.regions()[0].food);
  GSG_EXPECT(agri.regions()[0].food - baseline.regions()[0].food >
             agri.regions()[0].energy - baseline.regions()[0].energy);
  GSG_EXPECT(agri.regions()[0].food - baseline.regions()[0].food >
             agri.regions()[0].materials - baseline.regions()[0].materials);

  GSG_EXPECT(energy.regions()[0].energy > baseline.regions()[0].energy);
  GSG_EXPECT(energy.regions()[0].energy - baseline.regions()[0].energy >
             energy.regions()[0].food - baseline.regions()[0].food);

  GSG_EXPECT(materials.regions()[0].materials > baseline.regions()[0].materials);
  GSG_EXPECT(materials.regions()[0].materials - baseline.regions()[0].materials >
             materials.regions()[0].food - baseline.regions()[0].food);
}

GSG_TEST(economy_pass_domestic_sharing_conserves_and_skips_rebels) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "rich";
  gsg::CountryState other;
  other.id = "bbb";
  other.name = "Beta";
  other.iso2 = "BB";
  other.capital_region = "foreign";

  gsg::RegionState rich;
  rich.id = "rich";
  rich.country = "aaa";
  rich.name = "Rich";
  rich.production = 0.0; // isolate sharing after consume
  rich.population = gsg::EconomyParams::k_default_region_population;
  rich.food = 500.0; // after -100 → 400; reserve 100 → surplus 300
  rich.energy = 500.0;
  rich.materials = 500.0;

  gsg::RegionState poor;
  poor.id = "poor";
  poor.country = "aaa";
  poor.name = "Poor";
  poor.production = 0.0;
  poor.population = gsg::EconomyParams::k_default_region_population;
  poor.food = 50.0; // after -100 → 0; needs reserve fill from donor
  poor.energy = 50.0;
  poor.materials = 50.0;

  gsg::RegionState rebel;
  rebel.id = "rebel";
  rebel.country = "aaa";
  rebel.name = "Rebel";
  rebel.production = 0.0;
  rebel.population = gsg::EconomyParams::k_default_region_population;
  rebel.food = 50.0;
  rebel.energy = 50.0;
  rebel.materials = 50.0;
  rebel.rebelling = true;

  gsg::RegionState foreign;
  foreign.id = "foreign";
  foreign.country = "bbb";
  foreign.name = "Foreign";
  foreign.production = 0.0;
  foreign.population = gsg::EconomyParams::k_default_region_population;
  // Well-stocked so international trade does not pull from aaa after sharing.
  foreign.food = 1000.0;
  foreign.energy = 1000.0;
  foreign.materials = 1000.0;

  world.set_countries({country, other});
  world.set_regions({rich, poor, rebel, foreign});
  for (const auto& r : world.regions()) {
    GSG_EXPECT(nearly_equal(r.production, 0.0));
  }

  double sum_before = 0.0;
  for (const auto& r : world.regions()) {
    sum_before += r.food;
  }
  GSG_EXPECT(nearly_equal(sum_before, 1600.0));
  world.apply_resources_day();
  // After consume+share: rich 300, poor 100, rebel 0, foreign 900; no cross-country share.
  GSG_EXPECT(nearly_equal(world.regions()[0].food, 300.0));
  GSG_EXPECT(nearly_equal(world.regions()[1].food, 100.0)); // filled to reserve
  GSG_EXPECT(nearly_equal(world.regions()[2].food, 0.0));   // rebel skipped
  GSG_EXPECT(nearly_equal(world.regions()[3].food, 900.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].last_trade_balance, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].last_trade_balance, 0.0));
}

GSG_TEST(economy_pass_army_upkeep_costs_treasury) {
  auto make = [](double army) {
    gsg::WorldState world;
    gsg::CountryState country;
    country.id = "testland";
    country.name = "Testland";
    country.iso2 = "TL";
    country.capital_region = "test_a";
    country.treasury = 100.0;
    country.army_strength = army;
    country.military_spending = gsg::EconomyParams::k_default_military_spending;

    gsg::RegionState region;
    region.id = "test_a";
    region.country = "testland";
    region.name = "A";
    region.unrest = 0.0;
    region.production = 10.0;
    world.set_countries({country});
    world.set_regions({region});
    return world;
  };

  auto zero = make(0.0);
  auto base = make(gsg::EconomyParams::k_placeholder_initial_army_strength);
  auto high = make(50.0);
  zero.apply_economy_day();
  base.apply_economy_day();
  high.apply_economy_day();

  GSG_EXPECT(base.countries()[0].treasury < zero.countries()[0].treasury);
  GSG_EXPECT(high.countries()[0].treasury < base.countries()[0].treasury);
  // Default army upkeep alone does not create day-1 debt with default income.
  GSG_EXPECT(nearly_equal(base.countries()[0].debt, 0.0));
  GSG_EXPECT(base.countries()[0].treasury > 100.0);
}

GSG_TEST(economy_pass_army_upkeep_unpaid_becomes_debt) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "broke";
  country.name = "Broke";
  country.iso2 = "BR";
  country.capital_region = "broke_a";
  country.treasury = 0.0;
  country.tax_rate = 0.0;
  country.spending_level = 0.0;
  country.military_spending = gsg::EconomyParams::k_default_military_spending;
  country.army_strength = 20.0; // upkeep = 2.0; M default keeps strength flat

  gsg::RegionState region;
  region.id = "broke_a";
  region.country = "broke";
  region.name = "A";
  region.production = 0.0;
  world.set_countries({country});
  world.set_regions({region});
  world.apply_economy_day();

  // costs = upkeep 2 + military 1 + army 2 = 5 → unpaid debt
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 0.0));
  GSG_EXPECT(world.countries()[0].debt >= 5.0);
}

GSG_TEST(economy_pass_partial_shortage_less_than_empty_gdp) {
  auto make = [](double energy) {
    gsg::WorldState world;
    gsg::CountryState country;
    country.id = "aaa";
    country.name = "Alpha";
    country.iso2 = "AA";
    country.capital_region = "aaa_cap";
    gsg::RegionState region;
    region.id = "aaa_cap";
    region.country = "aaa";
    region.name = "Cap";
    region.unrest = 0.0;
    region.education = 0.5;
    region.healthcare = 0.5;
    region.population = gsg::EconomyParams::k_default_region_population;
    region.energy = energy;
    region.materials = 1000.0; // keep materials out of the penalty
    region.gdp = 1000.0;
    world.set_countries({country});
    world.set_regions({region});
    return world;
  };

  // daily energy use = 100; shortage band = 100. Penalties after gdp growth.
  auto empty = make(0.0);
  auto partial = make(50.0); // severity 0.5 → half of shortage rate
  auto full = make(1000.0);
  empty.apply_gdp_day();
  partial.apply_gdp_day();
  full.apply_gdp_day();
  empty.apply_resource_gdp_penalties_day();
  partial.apply_resource_gdp_penalties_day();
  full.apply_resource_gdp_penalties_day();

  GSG_EXPECT(empty.regions()[0].gdp < partial.regions()[0].gdp);
  GSG_EXPECT(partial.regions()[0].gdp < full.regions()[0].gdp);

  // Growth is still 1000.065. Empty and partial then take the stock penalty,
  // and every case also takes the domestic price of energy plus the materials surplus.
  const double grown = 1000.065;
  const double reserve = gsg::EconomyParams::k_default_region_population *
                         gsg::EconomyParams::k_energy_consumption_per_population;
  const auto priced = [reserve](double energy, double grown_gdp) {
    double energy_hit = 0.0;
    if (energy == 0.0) {
      energy_hit = grown_gdp * gsg::EconomyParams::k_gdp_energy_empty_penalty_rate;
    } else if (energy < reserve) {
      const double severity = 1.0 - energy / reserve;
      energy_hit = grown_gdp * gsg::EconomyParams::k_gdp_energy_shortage_penalty_rate * severity;
    }
    const double after = grown_gdp - energy_hit;
    const double food_price = gsg::domestic_price_factor(100.0, reserve);
    const double energy_price = gsg::domestic_price_factor(energy, reserve);
    const double materials_price = gsg::domestic_price_factor(1000.0, reserve);
    const double rate = gsg::EconomyParams::k_gdp_domestic_price_rate;
    return after + after * rate * ((1.0 - food_price) + (1.0 - energy_price) +
                                   (1.0 - materials_price));
  };
  GSG_EXPECT(nearly_equal(empty.regions()[0].gdp,
                          priced(0.0, grown) + empty.countries()[0].period.gdp_net_exports));
  GSG_EXPECT(nearly_equal(partial.regions()[0].gdp,
                          priced(50.0, grown) + partial.countries()[0].period.gdp_net_exports));
  GSG_EXPECT(nearly_equal(full.regions()[0].gdp,
                          priced(1000.0, grown) + full.countries()[0].period.gdp_net_exports));
  GSG_EXPECT(empty.countries()[0].goods_imports > partial.countries()[0].goods_imports);
  GSG_EXPECT(full.countries()[0].goods_exports > empty.countries()[0].goods_exports);
  GSG_EXPECT(empty.countries()[0].domestic_energy_price >
             partial.countries()[0].domestic_energy_price);
  GSG_EXPECT(partial.countries()[0].domestic_energy_price >
             full.countries()[0].domestic_energy_price);
  GSG_EXPECT(full.countries()[0].domestic_energy_price < 1.0);
}

GSG_TEST(economy_pass_gdp_shortage_uses_post_sharing_stocks) {
  // Same-country surplus covers a short region before GDP energy penalties.
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "rich";
  country.army_strength = 0.0;

  gsg::RegionState rich;
  rich.id = "rich";
  rich.country = "aaa";
  rich.name = "Rich";
  rich.production = 0.0;
  rich.population = gsg::EconomyParams::k_default_region_population;
  rich.education = 0.5;
  rich.healthcare = 0.5;
  rich.energy = 500.0;
  rich.food = 1000.0;
  rich.materials = 1000.0;
  rich.gdp = 1000.0;

  gsg::RegionState poor;
  poor.id = "poor";
  poor.country = "aaa";
  poor.name = "Poor";
  poor.production = 0.0;
  poor.population = gsg::EconomyParams::k_default_region_population;
  poor.education = 0.5;
  poor.healthcare = 0.5;
  poor.energy = 50.0; // after consume → 0; share fills to reserve 100
  // Land on the one-day reserve after consumption so food and materials prices stay neutral.
  poor.food = 200.0;
  poor.materials = 200.0;
  poor.gdp = 1000.0;

  world.set_countries({country});
  world.set_regions({rich, poor});

  world.apply_gdp_day();
  const double gdp_after_growth = world.regions()[1].gdp;
  GSG_EXPECT(nearly_equal(gdp_after_growth, 1000.065));

  world.apply_resources_day();
  GSG_EXPECT(nearly_equal(world.regions()[1].energy, 100.0));
  // Post-sharing stock is at reserve → no energy GDP penalty.
  GSG_EXPECT(nearly_equal(world.regions()[1].gdp, gdp_after_growth));
}

GSG_TEST(economy_pass_partial_food_shortage_less_than_empty) {
  auto make = [](double food) {
    gsg::WorldState world;
    gsg::CountryState country;
    country.id = "aaa";
    country.name = "Alpha";
    country.iso2 = "AA";
    country.capital_region = "aaa_cap";
    gsg::RegionState region;
    region.id = "aaa_cap";
    region.country = "aaa";
    region.name = "Cap";
    region.unrest = 0.10;
    region.baseline_unrest = 0.10;
    region.production = 0.0; // isolate shortage vs consumption
    region.population = gsg::EconomyParams::k_default_region_population;
    region.food = food;
    region.energy = 1000.0;
    region.materials = 1000.0;
    world.set_countries({country});
    world.set_regions({region});
    return world;
  };

  // After consumption of 100: empty starts at 0; partial starts at 150 → left 50.
  auto empty = make(0.0);
  auto partial = make(150.0);
  empty.apply_resources_day();
  partial.apply_resources_day();

  GSG_EXPECT(nearly_equal(empty.regions()[0].food, 0.0));
  GSG_EXPECT(nearly_equal(partial.regions()[0].food, 50.0));
  // empty +0.001; partial severity 0.5 → +0.00025
  GSG_EXPECT(nearly_equal(empty.regions()[0].unrest, 0.101));
  GSG_EXPECT(nearly_equal(partial.regions()[0].unrest, 0.10025));
  GSG_EXPECT(partial.regions()[0].unrest < empty.regions()[0].unrest);
}

GSG_TEST(economy_pass_same_seed_matches) {
  const auto data = load_example_world();
  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 0xECFA551ULL;

  gsg::Simulation a{cfg};
  gsg::Simulation b{cfg};
  a.load_world_data(data);
  b.load_world_data(data);
  for (int i = 0; i < 12; ++i) {
    a.tick_one_day();
    b.tick_one_day();
  }
  GSG_EXPECT(a == b);
}
