#include "gsg/data/loader.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/sim/rng.hpp"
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

[[nodiscard]] double cash_net(const gsg::WorldState& world) {
  double net = 0.0;
  for (const auto& c : world.countries()) {
    net += c.treasury - c.debt;
  }
  return net;
}

[[nodiscard]] double sum_food(const gsg::WorldState& world) {
  double sum = 0.0;
  for (const auto& r : world.regions()) {
    sum += r.food;
  }
  return sum;
}

gsg::WorldState make_two_country_food_trade_world() {
  gsg::WorldState world;

  gsg::CountryState buyer;
  buyer.id = "buy";
  buyer.name = "Buyer";
  buyer.iso2 = "BY";
  buyer.capital_region = "buy_cap";
  buyer.treasury = 50.0;
  buyer.debt = 0.0;
  buyer.army_strength = 0.0;

  gsg::CountryState seller;
  seller.id = "sel";
  seller.name = "Seller";
  seller.iso2 = "SL";
  seller.capital_region = "sel_cap";
  seller.treasury = 20.0;
  seller.debt = 0.0;
  seller.army_strength = 0.0;

  gsg::RegionState buy_r;
  buy_r.id = "buy_cap";
  buy_r.country = "buy";
  buy_r.name = "BuyCap";
  buy_r.population = gsg::EconomyParams::k_default_region_population;
  buy_r.production = 0.0;
  buy_r.food = 0.0; // short of reserve 100
  buy_r.energy = 1000.0;
  buy_r.materials = 1000.0;

  gsg::RegionState sel_r;
  sel_r.id = "sel_cap";
  sel_r.country = "sel";
  sel_r.name = "SelCap";
  sel_r.population = gsg::EconomyParams::k_default_region_population;
  sel_r.production = 0.0;
  sel_r.food = 500.0; // surplus above reserve 100 → 400 available
  sel_r.energy = 1000.0;
  sel_r.materials = 1000.0;

  world.set_countries({buyer, seller});
  world.set_regions({buy_r, sel_r});
  return world;
}

} // namespace

GSG_TEST(trade_transfers_stock_and_money_conserving_both) {
  auto world = make_two_country_food_trade_world();
  const double food_before = sum_food(world);
  const double cash_before = cash_net(world);

  world.apply_international_trade_day();

  // Buyer needs 100 to reach reserve; seller has surplus 400.
  GSG_EXPECT(nearly_equal(world.regions()[0].food, 100.0));
  GSG_EXPECT(nearly_equal(world.regions()[1].food, 400.0));
  GSG_EXPECT(nearly_equal(sum_food(world), food_before));

  const double payment = 100.0 * gsg::EconomyParams::k_trade_food_price;
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 50.0 - payment));
  GSG_EXPECT(nearly_equal(world.countries()[1].treasury, 20.0 + payment));
  GSG_EXPECT(nearly_equal(cash_net(world), cash_before));

  GSG_EXPECT(nearly_equal(world.countries()[0].last_trade_balance, -payment));
  GSG_EXPECT(nearly_equal(world.countries()[1].last_trade_balance, payment));
  GSG_EXPECT(nearly_equal(world.countries()[0].last_food_imported, 100.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].last_food_exported, 100.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].last_food_exported, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].last_food_imported, 0.0));
}

GSG_TEST(trade_unpaid_amount_becomes_debt_and_conserves_cash_net) {
  auto world = make_two_country_food_trade_world();
  world.countries()[0].treasury = 5.0; // less than payment 10
  const double cash_before = cash_net(world);

  world.apply_international_trade_day();

  const double payment = 100.0 * gsg::EconomyParams::k_trade_food_price;
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, payment - 5.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].treasury, 20.0 + payment));
  GSG_EXPECT(nearly_equal(cash_net(world), cash_before));
}

GSG_TEST(trade_skips_rebelling_regions) {
  auto world = make_two_country_food_trade_world();
  world.regions()[1].rebelling = true; // seller region rebelling → no export
  world.apply_international_trade_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].food, 0.0));
  GSG_EXPECT(nearly_equal(world.regions()[1].food, 500.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].last_trade_balance, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].last_trade_balance, 0.0));

  // Buyer rebelling → cannot import either.
  world.regions()[0].rebelling = true;
  world.regions()[1].rebelling = false;
  world.regions()[0].food = 0.0;
  world.regions()[1].food = 500.0;
  world.countries()[0].treasury = 50.0;
  world.countries()[0].debt = 0.0;
  world.countries()[1].treasury = 20.0;
  world.apply_international_trade_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].food, 0.0));
  GSG_EXPECT(nearly_equal(world.regions()[1].food, 500.0));
}

GSG_TEST(trade_default_new_game_does_not_trade_day_one) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    gsg::Simulation sim{};
    sim.load_world_data(*result.world);

    double treasury_before = 0.0;
    double debt_before = 0.0;
    for (const auto& c : sim.world().countries()) {
      treasury_before += c.treasury;
      debt_before += c.debt;
    }

    sim.tick_one_day();

    for (const auto& c : sim.world().countries()) {
      GSG_EXPECT(nearly_equal(c.last_trade_balance, 0.0));
      GSG_EXPECT(nearly_equal(c.last_food_exported, 0.0));
      GSG_EXPECT(nearly_equal(c.last_food_imported, 0.0));
      GSG_EXPECT(nearly_equal(c.last_energy_exported, 0.0));
      GSG_EXPECT(nearly_equal(c.last_energy_imported, 0.0));
      GSG_EXPECT(nearly_equal(c.last_materials_exported, 0.0));
      GSG_EXPECT(nearly_equal(c.last_materials_imported, 0.0));
    }

    // Trade itself must not move treasury/debt; economy still runs, so only
    // assert trade counters stayed zero (already done) and report exposes them.
    const auto report =
        gsg::make_country_report(sim.world(), sim.clock().current_date(), "US");
    GSG_EXPECT(report.has_value());
    GSG_EXPECT(nearly_equal(report->trade_balance, 0.0));
    const auto text = gsg::format_country_report(*report);
    GSG_EXPECT(text.find("trade_balance=") != std::string::npos);
    GSG_EXPECT(text.find("food_exported=") != std::string::npos);
    GSG_EXPECT(text.find("energy_imported=") != std::string::npos);
    GSG_EXPECT(text.find("materials_exported=") != std::string::npos);
    (void)treasury_before;
    (void)debt_before;
  }
}

GSG_TEST(trade_is_deterministic) {
  auto run = []() {
    auto world = make_two_country_food_trade_world();
    // Add a third surplus country later in order; buyer still fills from first seller.
    gsg::CountryState other;
    other.id = "zzz";
    other.name = "Other";
    other.iso2 = "ZZ";
    other.capital_region = "zzz_cap";
    other.treasury = 10.0;
    other.army_strength = 0.0;
    gsg::RegionState other_r;
    other_r.id = "zzz_cap";
    other_r.country = "zzz";
    other_r.name = "Z";
    other_r.population = gsg::EconomyParams::k_default_region_population;
    other_r.production = 0.0;
    other_r.food = 800.0;
    other_r.energy = 1000.0;
    other_r.materials = 1000.0;
    auto countries = world.countries();
    auto regions = world.regions();
    countries.push_back(other);
    regions.push_back(other_r);
    world.set_countries(std::move(countries));
    world.set_regions(std::move(regions));
    world.apply_international_trade_day();
    return world;
  };

  const auto a = run();
  const auto b = run();
  GSG_EXPECT(nearly_equal(a.regions()[0].food, b.regions()[0].food));
  GSG_EXPECT(nearly_equal(a.regions()[1].food, b.regions()[1].food));
  GSG_EXPECT(nearly_equal(a.regions()[2].food, b.regions()[2].food));
  GSG_EXPECT(nearly_equal(a.countries()[0].last_trade_balance,
                          b.countries()[0].last_trade_balance));
  GSG_EXPECT(nearly_equal(a.countries()[1].last_food_exported, 100.0));
  GSG_EXPECT(nearly_equal(a.countries()[2].last_food_exported, 0.0));
  GSG_EXPECT(nearly_equal(a.regions()[2].food, 800.0)); // untouched
}

GSG_TEST(trade_resources_day_runs_after_domestic_share) {
  // Domestic share covers same-country need first; no international buy needed.
  gsg::WorldState world;
  gsg::CountryState aaa;
  aaa.id = "aaa";
  aaa.name = "A";
  aaa.iso2 = "AA";
  aaa.capital_region = "rich";
  aaa.treasury = 100.0;
  aaa.army_strength = 0.0;
  gsg::CountryState bbb;
  bbb.id = "bbb";
  bbb.name = "B";
  bbb.iso2 = "BB";
  bbb.capital_region = "foreign";
  bbb.treasury = 100.0;
  bbb.army_strength = 0.0;

  gsg::RegionState rich;
  rich.id = "rich";
  rich.country = "aaa";
  rich.name = "Rich";
  rich.production = 0.0;
  rich.population = gsg::EconomyParams::k_default_region_population;
  rich.food = 500.0;
  rich.energy = 1000.0;
  rich.materials = 1000.0;

  gsg::RegionState poor;
  poor.id = "poor";
  poor.country = "aaa";
  poor.name = "Poor";
  poor.production = 0.0;
  poor.population = gsg::EconomyParams::k_default_region_population;
  poor.food = 50.0;
  poor.energy = 1000.0;
  poor.materials = 1000.0;

  gsg::RegionState foreign;
  foreign.id = "foreign";
  foreign.country = "bbb";
  foreign.name = "Foreign";
  foreign.production = 0.0;
  foreign.population = gsg::EconomyParams::k_default_region_population;
  foreign.food = 500.0;
  foreign.energy = 1000.0;
  foreign.materials = 1000.0;

  world.set_countries({aaa, bbb});
  world.set_regions({rich, poor, foreign});

  const double treasury_a = world.countries()[0].treasury;
  const double treasury_b = world.countries()[1].treasury;
  world.apply_resources_day();

  GSG_EXPECT(nearly_equal(world.regions()[1].food, 100.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].last_trade_balance, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[1].last_trade_balance, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, treasury_a));
  GSG_EXPECT(nearly_equal(world.countries()[1].treasury, treasury_b));
}
