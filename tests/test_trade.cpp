#include "gsg/data/loader.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/sim/save.hpp"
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

[[nodiscard]] double quoted_food_payment(const gsg::WorldState& world, double qty) {
  return qty * gsg::trade_unit_price(
                   gsg::EconomyParams::k_trade_food_price,
                   gsg::EconomyParams::k_food_consumption_per_population, world.regions()[0],
                   world.regions()[0].food, world.countries()[0].research_level,
                   world.regions()[1], world.regions()[1].food,
                   world.countries()[1].research_level,
                   world.relation_between("buy", "sel"));
}

[[nodiscard]] const gsg::ContributionLine* find_trade(
    const std::vector<gsg::ContributionLine>& lines) {
  for (const auto& line : lines) {
    if (line.key == "trade") {
      return &line;
    }
  }
  return nullptr;
}

[[nodiscard]] const gsg::ContributionLine* find_key(
    const std::vector<gsg::ContributionLine>& lines, const char* key) {
  for (const auto& line : lines) {
    if (line.key == key) {
      return &line;
    }
  }
  return nullptr;
}

gsg::WorldState make_price_country(double food, double energy, double materials) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "aaa_cap";
  country.army_strength = 0.0;
  gsg::RegionState region;
  region.id = "aaa_cap";
  region.country = "aaa";
  region.name = "Cap";
  region.population = gsg::EconomyParams::k_default_region_population;
  region.production = 0.0;
  region.gdp = 1000.0;
  region.food = food;
  region.energy = energy;
  region.materials = materials;
  world.set_countries({country});
  world.set_regions({region});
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

  auto priced = make_two_country_food_trade_world();
  const double payment = quoted_food_payment(priced, 100.0);
  // Empty importer and a fat surplus both move the price off the flat anchor.
  GSG_EXPECT(payment != 100.0 * gsg::EconomyParams::k_trade_food_price);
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
  world.countries()[0].treasury = 5.0; // less than the quoted import bill
  const double cash_before = cash_net(world);
  const double payment = quoted_food_payment(world, 100.0);
  GSG_EXPECT(payment > 5.0);

  world.apply_international_trade_day();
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
  // No bilateral deal. Surplus stocks still settle the country goods balance.
  const double rate = gsg::EconomyParams::k_net_export_rate;
  GSG_EXPECT(nearly_equal(
      world.countries()[0].treasury,
      treasury_a + rate * (world.countries()[0].goods_exports - world.countries()[0].goods_imports)));
  GSG_EXPECT(nearly_equal(
      world.countries()[1].treasury,
      treasury_b + rate * (world.countries()[1].goods_exports - world.countries()[1].goods_imports)));
}

[[nodiscard]] double per_unit(const gsg::WorldState& before, const gsg::WorldState& after) {
  const double qty = after.countries()[0].last_food_imported;
  GSG_EXPECT(qty > 0.0);
  return (before.countries()[0].treasury - after.countries()[0].treasury) / qty;
}

GSG_TEST(trade_shortage_raises_the_price_the_buyer_pays) {
  auto empty = make_two_country_food_trade_world();
  auto mild = make_two_country_food_trade_world();
  mild.regions()[0].food = 90.0; // needs 10 to reach the reserve
  const auto empty_before = empty;
  const auto mild_before = mild;
  empty.apply_international_trade_day();
  mild.apply_international_trade_day();
  GSG_EXPECT(per_unit(empty_before, empty) > per_unit(mild_before, mild));
  GSG_EXPECT(nearly_equal(mild.regions()[0].food, 100.0));
}

GSG_TEST(trade_surplus_lowers_what_the_seller_earns) {
  auto thin = make_two_country_food_trade_world();
  auto fat = make_two_country_food_trade_world();
  thin.regions()[1].food = 120.0; // surplus 20
  fat.regions()[1].food = 5000.0;
  const auto thin_before = thin;
  const auto fat_before = fat;
  thin.apply_international_trade_day();
  fat.apply_international_trade_day();
  const double thin_qty = thin.countries()[1].last_food_exported;
  const double fat_qty = fat.countries()[1].last_food_exported;
  GSG_EXPECT(thin_qty > 0.0);
  GSG_EXPECT(fat_qty > thin_qty);
  const double thin_unit =
      (thin.countries()[1].treasury - thin_before.countries()[1].treasury) / thin_qty;
  const double fat_unit =
      (fat.countries()[1].treasury - fat_before.countries()[1].treasury) / fat_qty;
  GSG_EXPECT(fat_unit < thin_unit);
}

GSG_TEST(trade_relation_changes_the_price) {
  auto cool = make_two_country_food_trade_world();
  auto warm = make_two_country_food_trade_world();
  GSG_EXPECT(cool.set_relation("buy", "sel", -0.4));
  GSG_EXPECT(warm.set_relation("buy", "sel", 0.8));
  const auto cool_before = cool;
  const auto warm_before = warm;
  cool.apply_international_trade_day();
  warm.apply_international_trade_day();
  GSG_EXPECT(nearly_equal(cool.regions()[0].food, 100.0));
  GSG_EXPECT(nearly_equal(warm.regions()[0].food, 100.0));
  GSG_EXPECT(per_unit(cool_before, cool) > per_unit(warm_before, warm));
}

GSG_TEST(trade_production_changes_the_price) {
  auto dependent = make_two_country_food_trade_world();
  auto capable = make_two_country_food_trade_world();
  capable.regions()[0].production = 20.0;
  const auto dependent_before = dependent;
  const auto capable_before = capable;
  dependent.apply_international_trade_day();
  capable.apply_international_trade_day();
  GSG_EXPECT(per_unit(dependent_before, dependent) > per_unit(capable_before, capable));

  auto scarce_seller = make_two_country_food_trade_world();
  auto easy_seller = make_two_country_food_trade_world();
  easy_seller.regions()[1].production = 20.0;
  const auto scarce_before = scarce_seller;
  const auto easy_before = easy_seller;
  scarce_seller.apply_international_trade_day();
  easy_seller.apply_international_trade_day();
  const double scarce_unit =
      (scarce_seller.countries()[1].treasury - scarce_before.countries()[1].treasury) /
      scarce_seller.countries()[1].last_food_exported;
  const double easy_unit =
      (easy_seller.countries()[1].treasury - easy_before.countries()[1].treasury) /
      easy_seller.countries()[1].last_food_exported;
  GSG_EXPECT(easy_unit < scarce_unit);
}

GSG_TEST(trade_sanctions_and_war_block_the_transfer) {
  auto sanctioned = make_two_country_food_trade_world();
  GSG_EXPECT(sanctioned.set_sanction("sel", "buy", true));
  sanctioned.apply_international_trade_day();
  GSG_EXPECT(nearly_equal(sanctioned.regions()[0].food, 0.0));
  GSG_EXPECT(nearly_equal(sanctioned.regions()[1].food, 500.0));
  GSG_EXPECT(nearly_equal(sanctioned.countries()[0].last_trade_balance, 0.0));

  auto wartime = make_two_country_food_trade_world();
  GSG_EXPECT(wartime.set_war("buy", "sel", true));
  wartime.apply_international_trade_day();
  GSG_EXPECT(nearly_equal(wartime.regions()[0].food, 0.0));
  GSG_EXPECT(nearly_equal(wartime.regions()[1].food, 500.0));
  GSG_EXPECT(nearly_equal(wartime.countries()[0].treasury, 50.0));
  GSG_EXPECT(nearly_equal(wartime.countries()[1].treasury, 20.0));
}

GSG_TEST(trade_cash_is_a_treasury_contribution) {
  auto world = make_two_country_food_trade_world();
  world.apply_international_trade_day();
  const auto buyer = gsg::make_period_contributions(world, "buy");
  const auto seller = gsg::make_period_contributions(world, "sel");
  GSG_EXPECT(buyer.has_value());
  GSG_EXPECT(seller.has_value());
  const auto* buyer_trade = find_trade(buyer->treasury);
  const auto* seller_trade = find_trade(seller->treasury);
  GSG_EXPECT(buyer_trade != nullptr);
  GSG_EXPECT(seller_trade != nullptr);
  GSG_EXPECT(nearly_equal(buyer_trade->amount, world.countries()[0].last_trade_balance));
  GSG_EXPECT(nearly_equal(seller_trade->amount, world.countries()[1].last_trade_balance));
  GSG_EXPECT(nearly_equal(buyer_trade->amount, world.countries()[0].treasury - 50.0));
  GSG_EXPECT(nearly_equal(seller_trade->amount, world.countries()[1].treasury - 20.0));
  GSG_EXPECT(find_trade(buyer->debt) == nullptr);

  auto broke = make_two_country_food_trade_world();
  broke.countries()[0].treasury = 1.0;
  broke.apply_international_trade_day();
  const auto broke_lines = gsg::make_period_contributions(broke, "buy");
  const auto* cash = find_trade(broke_lines->treasury);
  const auto* borrowed = find_trade(broke_lines->debt);
  GSG_EXPECT(cash != nullptr && nearly_equal(cash->amount, -1.0));
  GSG_EXPECT(borrowed != nullptr && borrowed->amount > 0.0);
  GSG_EXPECT(nearly_equal(broke.countries()[0].debt, borrowed->amount));
  GSG_EXPECT(nearly_equal(broke.countries()[1].period.trade,
                          -broke.countries()[0].period.trade + borrowed->amount));
}

GSG_TEST(domestic_price_is_separate_from_the_trade_quote) {
  const double reserve = gsg::EconomyParams::k_default_region_population *
                         gsg::EconomyParams::k_food_consumption_per_population;
  GSG_EXPECT(nearly_equal(gsg::domestic_price_factor(0.0, reserve),
                          1.0 + gsg::EconomyParams::k_domestic_shortage_price));
  GSG_EXPECT(nearly_equal(gsg::domestic_price_factor(reserve, reserve), 1.0));
  const double eased = gsg::domestic_price_factor(reserve * 10.0, reserve);
  GSG_EXPECT(eased < 1.0);
  GSG_EXPECT(eased > 1.0 - gsg::EconomyParams::k_domestic_surplus_ease);

  auto world = make_two_country_food_trade_world();
  const double quote = gsg::trade_unit_price(
      gsg::EconomyParams::k_trade_food_price,
      gsg::EconomyParams::k_food_consumption_per_population, world.regions()[0],
      world.regions()[0].food, 0.0, world.regions()[1], world.regions()[1].food, 0.0, 0.0);
  GSG_EXPECT(quote > 0.0);
  GSG_EXPECT(!nearly_equal(quote, gsg::domestic_price_factor(0.0, reserve)));
}

GSG_TEST(domestic_shortage_cuts_real_gdp_and_surplus_eases_it) {
  const double reserve = gsg::EconomyParams::k_default_region_population *
                         gsg::EconomyParams::k_food_consumption_per_population;
  auto shortage = make_price_country(0.0, reserve, reserve);
  auto neutral = make_price_country(reserve, reserve, reserve);
  auto surplus = make_price_country(reserve * 10.0, reserve, reserve);
  shortage.apply_resource_gdp_penalties_day();
  neutral.apply_resource_gdp_penalties_day();
  surplus.apply_resource_gdp_penalties_day();

  GSG_EXPECT(shortage.countries()[0].domestic_food_price > 1.0);
  GSG_EXPECT(nearly_equal(neutral.countries()[0].domestic_food_price, 1.0));
  GSG_EXPECT(surplus.countries()[0].domestic_food_price < 1.0);
  GSG_EXPECT(shortage.regions()[0].gdp < neutral.regions()[0].gdp);
  GSG_EXPECT(surplus.regions()[0].gdp > neutral.regions()[0].gdp);
  GSG_EXPECT(nearly_equal(neutral.regions()[0].gdp, 1000.0));

  const auto short_lines = gsg::make_period_contributions(shortage, "aaa");
  const auto surplus_lines = gsg::make_period_contributions(surplus, "aaa");
  const auto* short_food = find_key(short_lines->gdp, "food_price");
  const auto* surplus_food = find_key(surplus_lines->gdp, "food_price");
  GSG_EXPECT(short_food != nullptr && short_food->amount < 0.0);
  GSG_EXPECT(surplus_food != nullptr && surplus_food->amount > 0.0);
  const auto* short_net = find_key(short_lines->gdp, "net_exports");
  const auto* surplus_net = find_key(surplus_lines->gdp, "net_exports");
  GSG_EXPECT(short_net != nullptr && short_net->amount < 0.0);
  GSG_EXPECT(surplus_net != nullptr && surplus_net->amount > 0.0);
  GSG_EXPECT(nearly_equal(short_food->amount + short_net->amount,
                          shortage.regions()[0].gdp - 1000.0));
  GSG_EXPECT(nearly_equal(surplus_food->amount + surplus_net->amount,
                          surplus.regions()[0].gdp - 1000.0));
  GSG_EXPECT(find_key(short_lines->gdp, "energy_price") == nullptr);
}

GSG_TEST(imports_relieve_a_domestic_food_shortage) {
  auto open = make_two_country_food_trade_world();
  auto blocked = make_two_country_food_trade_world();
  const double reserve = gsg::EconomyParams::k_default_region_population *
                         gsg::EconomyParams::k_food_consumption_per_population;
  for (auto* world : {&open, &blocked}) {
    for (auto& region : world->regions()) {
      region.gdp = 1000.0;
      region.energy = reserve * 2.0;
      region.materials = reserve * 2.0;
    }
    world->countries()[0].treasury = 1000.0;
  }
  GSG_EXPECT(blocked.set_war("buy", "sel", true));
  open.apply_resources_day();
  blocked.apply_resources_day();

  GSG_EXPECT(nearly_equal(open.regions()[0].food, reserve));
  GSG_EXPECT(nearly_equal(open.countries()[0].domestic_food_price, 1.0));
  GSG_EXPECT(nearly_equal(open.regions()[0].gdp, 1000.0));
  GSG_EXPECT(nearly_equal(blocked.regions()[0].food, 0.0));
  GSG_EXPECT(blocked.countries()[0].domestic_food_price > 1.0);
  GSG_EXPECT(blocked.regions()[0].gdp < open.regions()[0].gdp);
  GSG_EXPECT(open.countries()[0].last_food_imported > 0.0);
  GSG_EXPECT(nearly_equal(blocked.countries()[0].last_food_imported, 0.0));

  const auto lines = gsg::make_period_contributions(blocked, "buy");
  const auto* food_price = find_key(lines->gdp, "food_price");
  const auto* net_exports = find_key(lines->gdp, "net_exports");
  GSG_EXPECT(food_price != nullptr);
  GSG_EXPECT(net_exports != nullptr && net_exports->amount < 0.0);
  GSG_EXPECT(nearly_equal(food_price->amount + net_exports->amount,
                          blocked.regions()[0].gdp - 1000.0));

  gsg::Simulation saved;
  saved.world() = blocked;
  const auto text = gsg::serialize_simulation(saved);
  GSG_EXPECT(text.find("version=54") != std::string::npos);
  gsg::Simulation loaded;
  gsg::deserialize_simulation(loaded, text);
  GSG_EXPECT(nearly_equal(loaded.world().regions()[0].gdp, blocked.regions()[0].gdp));
  // The next day's inflation, tax and politics read the raised price, so a
  // save keeps it (D-059).
  GSG_EXPECT(nearly_equal(loaded.world().countries()[0].domestic_food_price,
                          blocked.countries()[0].domestic_food_price));
}
