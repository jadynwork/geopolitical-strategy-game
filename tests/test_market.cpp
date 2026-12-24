// The market's rules, prices and contracts (market.hpp).
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/equipment.hpp"
#include "gsg/sim/market.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/vehicle_design.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace {

using gsg::Company;
using gsg::CompanyRole;
using gsg::MarketBlock;
using gsg::MarketParams;
using gsg::MarketTerms;

constexpr double k_pop = 1'000'000.0;

std::uint32_t add_company(gsg::WorldState& world, const std::string& owner, gsg::UnitKind kind,
                          std::uint16_t units) {
  auto& f = world.forces();
  Company c;
  c.id = f.next_company_id();
  f.set_counters(c.id + 1, f.next_engagement_id(), f.day());
  c.owner = owner;
  c.region = owner + "_cap";
  c.name = owner + " company " + std::to_string(c.id);
  c.units[static_cast<std::size_t>(kind)] = units;
  c.troops = c.full_troops();
  c.vehicles = c.full_vehicles();
  c.experience = 0.4;
  f.companies().push_back(c);
  return c.id;
}

// aaa plays; bbb, ccc and ddd are run by the AI. Each has two rifle companies.
gsg::WorldState make_world() {
  gsg::WorldState world;
  std::vector<gsg::CountryState> countries;
  std::vector<gsg::RegionState> regions;
  for (const char* id : {"aaa", "bbb", "ccc", "ddd"}) {
    gsg::CountryState c;
    c.id = id;
    c.name = id;
    c.iso2 = std::string(id).substr(0, 2);
    c.capital_region = std::string(id) + "_cap";
    c.army_strength = 10.0;
    c.treasury = 1.0e6;
    countries.push_back(c);
    gsg::RegionState r;
    r.id = c.capital_region;
    r.country = id;
    r.name = id;
    r.population = k_pop;
    r.gdp = 1000.0;
    r.food = r.energy = r.materials =
        k_pop * gsg::EconomyParams::k_food_consumption_per_population * 90.0;
    regions.push_back(r);
  }
  world.set_countries(countries);
  world.set_regions(regions);
  (void)world.set_player_country("aaa");
  for (const char* id : {"aaa", "bbb", "ccc", "ddd"}) {
    (void)add_company(world, id, gsg::UnitKind::Rifle, 3);
    (void)add_company(world, id, gsg::UnitKind::Rifle, 2);
  }
  return world;
}

void set_day(gsg::WorldState& world, std::uint64_t day) {
  auto& f = world.forces();
  f.set_counters(f.next_company_id(), f.next_engagement_id(), day);
}

MarketBlock block_of(const gsg::WorldState& world, const char* seller, const char* buyer) {
  MarketBlock block = MarketBlock::None;
  (void)gsg::market_terms(world, seller, buyer, &block);
  return block;
}

} // namespace

GSG_TEST(market_terms_follow_the_relationship) {
  auto world = make_world();
  GSG_EXPECT(gsg::market_terms(world, "bbb", "aaa") == MarketTerms::Basic);
  (void)world.set_relation("aaa", "bbb", 0.4);
  GSG_EXPECT(gsg::market_terms(world, "bbb", "aaa") == MarketTerms::Partner);
  (void)world.set_relation("aaa", "bbb", 0.0);
  (void)world.set_trade_pact("aaa", "bbb", true);
  GSG_EXPECT(gsg::market_terms(world, "bbb", "aaa") == MarketTerms::Partner);
  (void)gsg::form_alliance(world, "aaa", "bbb");
  GSG_EXPECT(gsg::market_terms(world, "bbb", "aaa") == MarketTerms::Ally);
  GSG_EXPECT(gsg::market_price_factor(MarketTerms::Ally) <
             gsg::market_price_factor(MarketTerms::Partner));
  GSG_EXPECT(gsg::market_price_factor(MarketTerms::Partner) <
             gsg::market_price_factor(MarketTerms::Basic));
}

GSG_TEST(market_says_why_a_seller_is_closed) {
  auto world = make_world();
  (void)world.set_relation("aaa", "bbb", -0.2);
  GSG_EXPECT(block_of(world, "bbb", "aaa") == MarketBlock::Distrust);
  GSG_EXPECT(gsg::goods_block(world, "bbb", "aaa") == MarketBlock::None);
  (void)world.set_relation("aaa", "bbb", 0.0);
  (void)world.set_sanction("aaa", "bbb", true);
  GSG_EXPECT(block_of(world, "bbb", "aaa") == MarketBlock::BuyerSanctions);
  GSG_EXPECT(block_of(world, "aaa", "bbb") == MarketBlock::SellerSanctions);
  (void)world.set_sanction("aaa", "bbb", false);
  (void)world.set_war("aaa", "bbb", true);
  GSG_EXPECT(block_of(world, "bbb", "aaa") == MarketBlock::War);
  // ccc is bbb's ally, so it will not arm the country fighting bbb.
  GSG_EXPECT(block_of(world, "ccc", "aaa") == MarketBlock::None);
  (void)gsg::form_alliance(world, "bbb", "ccc");
  GSG_EXPECT(block_of(world, "ccc", "aaa") == MarketBlock::FoughtFriend);
}

GSG_TEST(market_book_prices_goods_like_the_country_menu) {
  auto world = make_world();
  world.regions()[1].food *= 1.7;
  world.regions()[2].gdp = 250.0;
  (void)world.set_trade_pact("aaa", "ccc", true);
  (void)world.set_relation("aaa", "bbb", 0.3);
  const auto book = gsg::goods_book(world);
  const auto& all = world.countries();
  for (std::size_t s = 0; s < all.size(); ++s) {
    for (std::size_t b = 0; b < all.size(); ++b) {
      if (s == b) continue;
      for (std::size_t g = 0; g < gsg::GoodsBook::k_goods; ++g) {
        const auto good = static_cast<gsg::DealGood>(g);
        const auto one = gsg::plan_resource_deal(world, book, s, b, good);
        const auto other = gsg::plan_resource_deal(world, all[s].id, all[b].id, good);
        GSG_EXPECT(one.quantity == other.quantity && one.price == other.price &&
                   one.proceeds == other.proceeds);
      }
    }
  }
}

GSG_TEST(market_hires_a_partners_company_and_sends_it_home) {
  auto world = make_world();
  auto quotes = gsg::hire_quotes(world, "aaa", CompanyRole::Infantry);
  GSG_EXPECT(quotes.size() == 3);
  for (const auto& q : quotes) GSG_EXPECT(q.block == MarketBlock::NeedsPartner);

  (void)world.set_trade_pact("aaa", "bbb", true);
  quotes = gsg::hire_quotes(world, "aaa", CompanyRole::Infantry);
  GSG_EXPECT(quotes[0].seller == "bbb" && quotes[0].block == MarketBlock::None);
  const auto id = quotes[0].company;
  GSG_EXPECT(world.forces().find_company(id)->units[0] == 3);  // its best one
  const double mine = world.find_country("aaa")->treasury;
  const double theirs = world.find_country("bbb")->treasury;
  GSG_EXPECT(gsg::hire_company(world, "aaa", id));
  const double paid = mine - world.find_country("aaa")->treasury;
  GSG_EXPECT(paid > 0.0);
  GSG_EXPECT(std::fabs(world.find_country("bbb")->treasury - theirs - paid) < 1e-6 * paid);
  const auto* c = world.forces().find_company(id);
  GSG_EXPECT(c->owner == "aaa" && c->region == "aaa_cap");
  GSG_EXPECT(c->training_days == MarketParams::k_hire_travel_days);
  // Its last company stays home, and a hired one is not hired out again.
  GSG_EXPECT(gsg::hire_quotes(world, "aaa", CompanyRole::Infantry)[0].block ==
             MarketBlock::SellerBusy);
  GSG_EXPECT(gsg::hire_quote(world, "ccc", id).block == MarketBlock::NothingToSell);

  set_day(world, MarketParams::k_hire_days - 1);
  gsg::apply_market_day(world);
  GSG_EXPECT(world.forces().find_company(id)->owner == "aaa");
  set_day(world, MarketParams::k_hire_days);
  gsg::apply_market_day(world);
  c = world.forces().find_company(id);
  GSG_EXPECT(c->owner == "bbb" && c->region == "bbb_cap");
  GSG_EXPECT(world.market().hired.empty());
  GSG_EXPECT(world.market().news.back().how == gsg::MarketNews::How::Ended);
}

GSG_TEST(market_calls_a_hired_company_home_when_its_friend_is_attacked) {
  auto world = make_world();
  (void)world.set_trade_pact("aaa", "bbb", true);
  (void)gsg::form_alliance(world, "bbb", "ccc");
  const auto id = gsg::hire_quotes(world, "aaa", CompanyRole::Infantry)[0].company;
  GSG_EXPECT(gsg::hire_company(world, "aaa", id));
  set_day(world, 1);
  gsg::apply_market_day(world);
  GSG_EXPECT(world.forces().find_company(id)->owner == "aaa");
  (void)world.set_war("aaa", "ccc", true);
  gsg::apply_market_day(world);
  GSG_EXPECT(world.forces().find_company(id)->owner == "bbb");
  GSG_EXPECT(world.market().news.back().how == gsg::MarketNews::How::CalledHome);
}

GSG_TEST(market_losing_a_hired_company_costs_goodwill) {
  auto world = make_world();
  (void)world.set_trade_pact("aaa", "bbb", true);
  const auto id = gsg::hire_quotes(world, "aaa", CompanyRole::Infantry)[0].company;
  GSG_EXPECT(gsg::hire_company(world, "aaa", id));
  auto& cs = world.forces().companies();
  std::erase_if(cs, [&](const Company& c) { return c.id == id; });
  const double before = world.relation_between("aaa", "bbb");
  set_day(world, 1);
  gsg::apply_market_day(world);
  GSG_EXPECT(std::fabs(before - world.relation_between("aaa", "bbb") -
                       MarketParams::k_hire_loss_relation) < 1e-9);
  GSG_EXPECT(world.market().hired.empty());
  GSG_EXPECT(world.market().news.back().how == gsg::MarketNews::How::Lost);
}

GSG_TEST(market_limits_what_a_buyer_can_hire) {
  auto world = make_world();
  for (const char* id : {"bbb", "ccc", "ddd"}) (void)world.set_trade_pact("aaa", id, true);
  world.find_country("aaa")->treasury = 0.0;
  MarketBlock block = MarketBlock::None;
  const auto id = gsg::hire_quotes(world, "aaa", CompanyRole::Infantry)[0].company;
  GSG_EXPECT(!gsg::hire_company(world, "aaa", id, &block) && block == MarketBlock::BuyerBroke);
  world.find_country("aaa")->treasury = 1.0e6;
  for (int i = 0; i < MarketParams::k_hire_max; ++i) {
    GSG_EXPECT(gsg::hire_company(world, "aaa",
                                 gsg::hire_quotes(world, "aaa", CompanyRole::Infantry)[0].company));
  }
  (void)add_company(world, "bbb", gsg::UnitKind::Rifle, 3);
  GSG_EXPECT(gsg::hire_quotes(world, "aaa", CompanyRole::Infantry)[0].block == MarketBlock::TooMany);
}

GSG_TEST(market_ai_countries_trade_with_each_other_only) {
  auto world = make_world();
  // bbb is almost out of food; the player is the cheapest seller, ccc the other.
  world.regions()[1].food /= 30.0;
  (void)world.set_trade_pact("aaa", "bbb", true);
  const double mine = world.regions()[0].food;
  const double short_of = world.regions()[1].food;
  const double money = world.find_country("bbb")->treasury;
  set_day(world, MarketParams::k_ai_days);
  // It keeps its last money rather than spend it on a reserve.
  world.find_country("bbb")->treasury = 1.0;
  gsg::apply_market_day(world);
  GSG_EXPECT(world.regions()[1].food == short_of);
  world.find_country("bbb")->treasury = money;
  gsg::apply_market_day(world);
  GSG_EXPECT(world.regions()[1].food > short_of);
  GSG_EXPECT(world.regions()[0].food == mine);
  // At war, bbb hires from its partner ccc.
  (void)world.set_trade_pact("bbb", "ccc", true);
  (void)world.set_war("bbb", "ddd", true);
  set_day(world, 2 * MarketParams::k_ai_days);
  gsg::apply_market_day(world);
  GSG_EXPECT(world.market().hired.size() == 1);
  GSG_EXPECT(world.market().hired[0].home == "ccc" && world.market().hired[0].hirer == "bbb");
}

GSG_TEST(market_contracts_survive_a_save) {
  gsg::Simulation sim{{}};
  sim.world() = make_world();
  (void)sim.world().set_trade_pact("aaa", "bbb", true);
  const auto id = gsg::hire_quotes(sim.world(), "aaa", CompanyRole::Infantry)[0].company;
  GSG_EXPECT(gsg::hire_company(sim.world(), "aaa", id));
  const std::string text = gsg::serialize_simulation(sim);
  gsg::Simulation back{{}};
  gsg::deserialize_simulation(back, text);
  GSG_EXPECT(back.world() == sim.world());
  // A save from before the market loads with no contracts.
  std::string old;
  for (std::size_t at = 0; at < text.size();) {
    const auto end = text.find('\n', at);
    const auto line = text.substr(at, end - at + 1);
    if (!line.starts_with("market_")) old += line;
    at = end + 1;
  }
  gsg::deserialize_simulation(back, old);
  GSG_EXPECT(back.world().market().hired.empty());
}

namespace {

/// The same four, with industry enough in bbb to sell equipment abroad.
gsg::WorldState make_arms_world() {
  auto world = make_world();
  for (const char* id : {"aaa", "bbb", "ccc", "ddd"}) {
    auto& n = world.find_country(id)->inertia;
    n.seeded = true;
    n.industrial_depth = 0.6;
    n.mass = std::string(id) == "bbb" ? 0.6 : 0.1;
  }
  return world;
}

constexpr const char* k_item = "modern_infantry";

/// Runs market days up to and including `day`.
void run_market_to(gsg::WorldState& world, std::uint64_t day) {
  while (world.forces().day() < day) {
    set_day(world, world.forces().day() + 1);
    gsg::apply_market_day(world);
  }
}

} // namespace

GSG_TEST(market_equipment_costs_friends_less) {
  auto world = make_arms_world();
  GSG_EXPECT(gsg::export_capacity(world, "bbb") >= MarketParams::k_gear_lot);
  GSG_EXPECT(gsg::export_capacity(world, "ccc") == 0);
  const auto stranger = gsg::gear_sellers(world, "aaa", k_item);
  GSG_EXPECT(stranger.size() == 1 && stranger[0].seller == "bbb");
  GSG_EXPECT(stranger[0].block == MarketBlock::None);
  (void)world.set_trade_pact("aaa", "bbb", true);
  const auto partner = gsg::gear_sellers(world, "aaa", k_item);
  (void)gsg::form_alliance(world, "aaa", "bbb");
  const auto ally = gsg::gear_sellers(world, "aaa", k_item);
  GSG_EXPECT(ally[0].price_musd < partner[0].price_musd);
  GSG_EXPECT(partner[0].price_musd < stranger[0].price_musd);
  (void)world.set_war("aaa", "bbb", true);
  GSG_EXPECT(gsg::gear_sellers(world, "aaa", k_item)[0].block == MarketBlock::War);
}

GSG_TEST(market_order_is_paid_built_and_delivered) {
  auto world = make_arms_world();
  const double before = world.find_country("aaa")->treasury;
  const auto quote = gsg::gear_sellers(world, "aaa", k_item)[0];
  GSG_EXPECT(gsg::order_gear(world, "bbb", "aaa", k_item));
  GSG_EXPECT(world.find_country("aaa")->treasury < before);
  // One payment, not a yearly flow.
  GSG_EXPECT(std::abs(world.find_country("aaa")->period.trade -
                      world.find_country("aaa")->period.deals) < 1e-9);
  GSG_EXPECT(world.market().orders.size() == 1);
  GSG_EXPECT(gsg::arsenal_sets(world, "aaa", k_item) == 0);
  // The factory is full until those sets leave it.
  GSG_EXPECT(gsg::sets_for_sale(world, "bbb", k_item) ==
             gsg::export_capacity(world, "bbb") - quote.sets);
  run_market_to(world, quote.days);
  GSG_EXPECT(world.market().orders.empty());
  GSG_EXPECT(gsg::arsenal_sets(world, "aaa", k_item) == quote.sets);
  GSG_EXPECT(world.market().news.back().how == gsg::MarketNews::How::Delivered);
  // Bought abroad, so they take nothing from what its own industry may build.
  GSG_EXPECT(gsg::modern_built(world, "aaa") == 0);
}

GSG_TEST(market_order_is_refunded_when_the_two_fall_out) {
  auto world = make_arms_world();
  const auto quote = gsg::gear_sellers(world, "aaa", k_item)[0];
  const double before = world.find_country("aaa")->treasury;
  GSG_EXPECT(gsg::order_gear(world, "bbb", "aaa", k_item));
  (void)world.set_sanction("bbb", "aaa", true);
  run_market_to(world, quote.days);
  GSG_EXPECT(gsg::arsenal_sets(world, "aaa", k_item) == 0);
  GSG_EXPECT(std::abs(world.find_country("aaa")->treasury - before) < 1e-6 * before);
  GSG_EXPECT(world.market().news.back().how == gsg::MarketNews::How::Cancelled);
}

GSG_TEST(market_cut_off_buyer_runs_out_of_parts) {
  auto world = make_arms_world();
  const auto quote = gsg::gear_sellers(world, "aaa", k_item)[0];
  GSG_EXPECT(gsg::order_gear(world, "bbb", "aaa", k_item));
  run_market_to(world, quote.days);
  GSG_EXPECT(gsg::parts_supply(world, "aaa", k_item) == 1.0);
  (void)world.set_sanction("bbb", "aaa", true);
  const auto cut = quote.days + 7;
  run_market_to(world, cut);
  GSG_EXPECT(world.market().news.back().how == gsg::MarketNews::How::PartsCut);
  run_market_to(world, cut + 60);
  const double later = gsg::parts_supply(world, "aaa", k_item);
  run_market_to(world, cut + 200);
  const double last = gsg::parts_supply(world, "aaa", k_item);
  GSG_EXPECT(later < 1.0 && last < later);
  GSG_EXPECT(std::abs(last - (1.0 - MarketParams::k_parts_loss)) < 1e-9);
  GSG_EXPECT(gsg::equipment_parts01(world, "aaa", k_item) == last);
  // A licence means making the parts at home; so does making up.
  auto licensed = world;
  GSG_EXPECT(gsg::grant_licence(licensed, "aaa", k_item));
  GSG_EXPECT(gsg::parts_supply(licensed, "aaa", k_item) == 1.0);
  (void)world.set_sanction("bbb", "aaa", false);
  run_market_to(world, cut + 210);
  GSG_EXPECT(gsg::parts_supply(world, "aaa", k_item) == 1.0);
}

GSG_TEST(market_licences_are_for_allies) {
  auto world = make_arms_world();
  (void)world.set_trade_pact("aaa", "bbb", true);
  MarketBlock block = MarketBlock::None;
  GSG_EXPECT(!gsg::buy_licence(world, "bbb", "aaa", k_item, &block));
  GSG_EXPECT(block == MarketBlock::NeedsAlliance);
  GSG_EXPECT(!gsg::can_make(world, "aaa", k_item));
  (void)gsg::form_alliance(world, "aaa", "bbb");
  GSG_EXPECT(gsg::buy_licence(world, "bbb", "aaa", k_item, &block));
  GSG_EXPECT(gsg::can_make(world, "aaa", k_item));
  // Building under licence does not make a country an exporter.
  GSG_EXPECT(gsg::export_capacity(world, "aaa") == 0);
  GSG_EXPECT(gsg::licence_sellers(world, "aaa", k_item).empty());
}

GSG_TEST(market_trainers_bring_green_troops_up) {
  auto world = make_arms_world();
  GSG_EXPECT(gsg::trainer_sellers(world, "aaa").empty()); // nobody needs teaching
  auto& green = world.forces().companies().front();
  green.experience = 0.05;
  const auto id = green.id;
  const auto locked = gsg::trainer_sellers(world, "aaa");
  GSG_EXPECT(!locked.empty() && locked[0].block == MarketBlock::NeedsPartner);
  (void)world.set_trade_pact("aaa", "ccc", true);
  GSG_EXPECT(gsg::hire_trainers(world, "ccc", "aaa"));
  const auto* taught = world.forces().find_company(id);
  GSG_EXPECT(std::abs(taught->experience - 0.15) < 1e-9);
  GSG_EXPECT(taught->training_days == MarketParams::k_trainer_days);
}

GSG_TEST(market_arming_a_country_angers_its_enemy) {
  auto world = make_arms_world();
  (void)world.set_war("ccc", "ddd", true);
  world.find_country("ccc")->treasury = 1.0e12;
  const double before = world.relation_between("bbb", "ddd");
  GSG_EXPECT(gsg::order_gear(world, "bbb", "ccc", k_item));
  GSG_EXPECT(world.relation_between("bbb", "ddd") < before);
}

GSG_TEST(market_ai_countries_buy_equipment) {
  auto world = make_arms_world();
  world.find_country("ccc")->treasury = 1.0e12;
  run_market_to(world, 200);
  GSG_EXPECT(gsg::arsenal_sets(world, "ccc", k_item) == 3);
  // The next visit is for its second company, and then it has all it needs.
  GSG_EXPECT(gsg::sets_wanted(world, "ccc", k_item) == 2);
  run_market_to(world, 400);
  GSG_EXPECT(gsg::arsenal_sets(world, "ccc", k_item) == 5);
  GSG_EXPECT(gsg::sets_wanted(world, "ccc", k_item) == 0);
  // Nobody orders for the player.
  GSG_EXPECT(gsg::equipment_held(world, "aaa", k_item) == 0);
}

GSG_TEST(market_hired_company_keeps_its_own_equipment) {
  auto world = make_arms_world();
  (void)world.set_trade_pact("aaa", "bbb", true);
  const auto quotes = gsg::hire_quotes(world, "aaa", CompanyRole::Infantry);
  const auto id = quotes[0].company;
  world.forces().find_company(id)->gear[0] = k_item;
  const int held = gsg::equipment_held(world, "bbb", k_item);
  GSG_EXPECT(gsg::hire_company(world, "aaa", id));
  GSG_EXPECT(gsg::equipment_held(world, "bbb", k_item) == held);
  GSG_EXPECT(gsg::equipment_held(world, "aaa", k_item) == 0);
  GSG_EXPECT(gsg::refit_quote(world, id, gsg::UnitKind::Rifle, "rifle").error ==
             gsg::ForcesError::NotOwner);
}

GSG_TEST(market_orders_and_sources_survive_a_save) {
  gsg::Simulation sim{{}};
  sim.world() = make_arms_world();
  GSG_EXPECT(gsg::order_gear(sim.world(), "bbb", "aaa", k_item));
  sim.world().market().sources["aaa"].push_back({"bbb", k_item, 3, true, 12});
  gsg::Simulation back{{}};
  gsg::deserialize_simulation(back, gsg::serialize_simulation(sim));
  GSG_EXPECT(back.world().market() == sim.world().market());
}

// ------------------------------------------------- designs (D-062)

namespace {

/// A finished modern design of `owner` in the arms world.
std::string add_design(gsg::WorldState& world, const std::string& owner, gsg::UnitKind unit) {
  const auto spec = gsg::design_spec(owner, {unit, gsg::k_generation_modern, 4, 3, 2}, 1);
  world.forces().designs().push_back({spec.id, owner, 1.0, false});
  return spec.id;
}

} // namespace

GSG_TEST(market_sells_what_a_country_designed) {
  auto world = make_arms_world();
  const auto id = add_design(world, "bbb", gsg::UnitKind::Tank);
  const auto on_sale = gsg::gear_on_market(world, gsg::UnitKind::Tank);
  GSG_EXPECT(on_sale.size() == 2 && on_sale[0]->id == id); // stronger than the ordinary set
  const auto quotes = gsg::gear_sellers(world, "aaa", id);
  GSG_EXPECT(quotes.size() == 1 && quotes[0].seller == "bbb");
  const auto days = quotes[0].days;
  GSG_EXPECT(gsg::order_gear(world, "bbb", "aaa", id));
  run_market_to(world, days);
  GSG_EXPECT(gsg::arsenal_sets(world, "aaa", id) == MarketParams::k_gear_lot);
  // It can use them, but not build more.
  GSG_EXPECT(!gsg::can_make(world, "aaa", id));
  GSG_EXPECT(gsg::modern_built(world, "aaa") == 0);
}

GSG_TEST(market_sells_only_finished_designs) {
  auto world = make_arms_world();
  const auto id = add_design(world, "bbb", gsg::UnitKind::Tank);
  world.forces().designs().back().progress01 = 0.5;
  GSG_EXPECT(gsg::gear_sellers(world, "aaa", id).empty());
  GSG_EXPECT(gsg::gear_on_market(world, gsg::UnitKind::Tank).size() == 1);
  world.forces().designs().back().progress01 = 1.0;
  GSG_EXPECT(!gsg::gear_sellers(world, "aaa", id).empty());
  // Out of production: only what is left in the depot.
  GSG_EXPECT(gsg::retire_design(world, id));
  GSG_EXPECT(gsg::gear_sellers(world, "aaa", id).empty());
  GSG_EXPECT(gsg::add_to_arsenal(world, "bbb", id, 2));
  GSG_EXPECT(gsg::sets_for_sale(world, "bbb", id) == 2);
  GSG_EXPECT(gsg::gear_sellers(world, "aaa", id).at(0).sets == 2);
}

GSG_TEST(market_licences_a_design_to_an_ally) {
  auto world = make_arms_world();
  const auto id = add_design(world, "bbb", gsg::UnitKind::Tank);
  (void)gsg::form_alliance(world, "aaa", "bbb");
  GSG_EXPECT(gsg::buy_licence(world, "bbb", "aaa", id));
  GSG_EXPECT(gsg::can_make(world, "aaa", id));
  // It may not sell the design on.
  world.find_country("aaa")->inertia = world.find_country("bbb")->inertia;
  GSG_EXPECT(!gsg::exports_gear(world, "aaa", *gsg::find_equipment(id)));
}

GSG_TEST(market_ai_countries_buy_the_better_design) {
  auto world = make_arms_world();
  world.find_country("ccc")->treasury = 1.0e12;
  const auto id = add_design(world, "bbb", gsg::UnitKind::Tank);
  auto& companies = world.forces().companies();
  for (auto& c : companies) {
    if (c.owner == "ccc") c.units[static_cast<std::size_t>(gsg::UnitKind::Tank)] = 2;
  }
  run_market_to(world, 400);
  GSG_EXPECT(gsg::arsenal_sets(world, "ccc", id) == 4); // two companies of two
  // With those in its depot it wants no ordinary ones as well, and no design
  // that is hardly better.
  GSG_EXPECT(gsg::sets_wanted(world, "ccc", "modern_tanks") == 0);
  const auto close = gsg::design_spec("bbb", {gsg::UnitKind::Tank, gsg::k_generation_modern, 4, 3, 3}, 2);
  GSG_EXPECT(gsg::sets_wanted(world, "ccc", close.id) == 0);
  // A company with ordinary modern sets still wants a clearly better design.
  const auto better = gsg::design_spec("bbb", {gsg::UnitKind::Tank, gsg::k_generation_modern, 5, 4, 1}, 3);
  gsg::take_from_arsenal(world, "ccc", id, 4);
  for (auto& c : companies) {
    if (c.owner == "ccc") c.gear[static_cast<std::size_t>(gsg::UnitKind::Tank)] = "modern_tanks";
  }
  GSG_EXPECT(gsg::sets_wanted(world, "ccc", id) == 0);
  GSG_EXPECT(gsg::sets_wanted(world, "ccc", better.id) == 2);
}

GSG_TEST(market_ai_countries_shop_for_every_company) {
  auto world = make_arms_world();
  world.find_country("ccc")->treasury = 1.0e12;
  // Its best company is infantry; the tanks are with a green one.
  const auto tanks = add_company(world, "ccc", gsg::UnitKind::Tank, 3);
  world.forces().find_company(tanks)->experience = 0.0;
  const auto id = add_design(world, "bbb", gsg::UnitKind::Tank);
  GSG_EXPECT(gsg::sets_wanted(world, "ccc", id) == 3);
  GSG_EXPECT(gsg::order_gear(world, "bbb", "ccc", id));
  GSG_EXPECT(gsg::sets_wanted(world, "ccc", id) == 0);
  // A company uses one type: too few of another don't make up the number.
  world.market().orders.clear();
  GSG_EXPECT(gsg::add_to_arsenal(world, "ccc", id, 2));
  GSG_EXPECT(gsg::sets_wanted(world, "ccc", "modern_tanks") == 3);
  GSG_EXPECT(gsg::sets_wanted(world, "ccc", id) == 1);
}

// ------------------------------------------------- no free money

GSG_TEST(market_goods_bought_cheap_cannot_be_sold_on) {
  auto world = make_world();
  // bbb is poor and has food to spare, ccc is rich and short of it.
  world.regions()[1].gdp = 100.0;
  world.regions()[2].gdp = 10000.0;
  world.regions()[2].food /= 30.0;
  world.regions()[0].food /= 3.0;
  const auto food = gsg::DealGood::Food;
  int bought = 0;
  while (bought < 50 && gsg::resource_deal_open(world, "bbb", "aaa", food)) {
    GSG_EXPECT(gsg::carry_out_deal(world, "bbb", "aaa", food));
    ++bought;
  }
  GSG_EXPECT(bought > 0);
  // Buying stops where selling starts, so what came in stays in.
  GSG_EXPECT(!gsg::resource_deal_open(world, "aaa", "ccc", food));
}

GSG_TEST(market_used_sets_sell_for_less_than_new_ones_cost) {
  auto world = make_arms_world();
  world.find_country("ccc")->treasury = 1.0e12;
  (void)gsg::form_alliance(world, "aaa", "bbb");
  const auto bought = gsg::gear_sellers(world, "aaa", k_item)[0];
  GSG_EXPECT(gsg::order_gear(world, "bbb", "aaa", k_item));
  run_market_to(world, bought.days);
  // From the best buying terms to the best selling ones: still a loss.
  const auto buyers = gsg::gear_buyers(world, "aaa", k_item);
  const auto sold = std::find_if(buyers.begin(), buyers.end(), [](const auto& q) { return q.buyer == "ccc"; });
  GSG_EXPECT(sold != buyers.end() && sold->block == MarketBlock::None);
  GSG_EXPECT(sold->terms == MarketTerms::Basic);
  GSG_EXPECT(sold->price_musd / sold->sets < bought.price_musd / bought.sets);
}

GSG_TEST(market_ai_buyers_keep_a_reserve_whoever_sells) {
  auto world = make_arms_world();
  world.set_player_country("bbb");
  const double per = gsg::money_per_musd(world, "ccc");
  const auto price = gsg::gear_buyers(world, "bbb", k_item)[0].price_musd;
  world.find_country("ccc")->treasury = 2.0 * price * per;
  MarketBlock block = MarketBlock::None;
  GSG_EXPECT(!gsg::order_gear(world, "bbb", "ccc", k_item, &block));
  GSG_EXPECT(block == MarketBlock::BuyerBroke);
  world.find_country("ccc")->treasury = 1.01 * MarketParams::k_ai_hire_reserve * price * per;
  GSG_EXPECT(gsg::order_gear(world, "bbb", "ccc", k_item, &block));
}

GSG_TEST(market_trainers_are_one_company_at_a_time) {
  auto world = make_arms_world();
  (void)world.set_trade_pact("aaa", "ccc", true);
  (void)world.set_trade_pact("aaa", "ddd", true);
  for (auto& c : world.forces().companies()) c.experience = c.owner == "aaa" ? 0.1 : 0.4;
  world.forces().companies()[0].experience = 0.3; // the only one that can teach
  for (const char* id : {"ccc", "ddd"}) {
    world.find_country(id)->treasury = 1.0e12;
    for (auto& c : world.forces().companies()) {
      if (c.owner == id) c.experience = 0.05;
    }
  }
  const auto teacher = gsg::trainer_company(world, "aaa");
  GSG_EXPECT(teacher == world.forces().companies()[0].id);
  GSG_EXPECT(gsg::hire_trainers(world, "aaa", "ccc"));
  GSG_EXPECT(world.forces().find_company(teacher)->training_days == MarketParams::k_trainer_days);
  GSG_EXPECT(!gsg::hire_trainers(world, "aaa", "ddd"));
  world.forces().find_company(teacher)->training_days = 0;
  GSG_EXPECT(gsg::hire_trainers(world, "aaa", "ddd"));
}

GSG_TEST(market_calling_a_company_home_returns_the_unused_fee) {
  auto world = make_world();
  (void)world.set_trade_pact("aaa", "bbb", true);
  const auto quote = gsg::hire_quotes(world, "aaa", CompanyRole::Infantry)[0];
  GSG_EXPECT(gsg::hire_company(world, "aaa", quote.company));
  const double paid = world.find_country("aaa")->treasury;
  (void)world.set_sanction("bbb", "aaa", true);
  set_day(world, MarketParams::k_hire_days / 4);
  gsg::apply_market_day(world);
  GSG_EXPECT(world.market().hired.empty());
  const double back = (world.find_country("aaa")->treasury - paid) / gsg::money_per_musd(world, "aaa");
  GSG_EXPECT(std::abs(back - 0.75 * quote.fee_musd) < 1e-6 * quote.fee_musd);
}

GSG_TEST(market_a_licence_is_for_its_own_design_only) {
  auto world = make_arms_world(); // ccc's own industry builds nothing modern
  GSG_EXPECT(gsg::modern_capacity(world, "ccc") == 0);
  GSG_EXPECT(gsg::grant_licence(world, "ccc", "smart_missiles"));
  GSG_EXPECT(gsg::sets_buildable(world, "ccc", *gsg::find_equipment("smart_missiles")) == 4);
  GSG_EXPECT(!gsg::can_make(world, "ccc", "modern_tanks"));
  GSG_EXPECT(gsg::sets_buildable(world, "ccc", *gsg::find_equipment("modern_tanks")) == 0);
  // It leaves a country with industry as much room for the rest as before.
  const auto& tanks = *gsg::find_equipment("modern_tanks");
  const int before = gsg::sets_buildable(world, "bbb", tanks);
  GSG_EXPECT(gsg::grant_licence(world, "bbb", "smart_missiles"));
  GSG_EXPECT(gsg::sets_buildable(world, "bbb", tanks) == before);
  (void)gsg::add_to_arsenal(world, "bbb", "smart_missiles", 3);
  GSG_EXPECT(gsg::sets_buildable(world, "bbb", tanks) == before);
}

GSG_TEST(market_poor_sellers_are_not_paid_at_a_rich_countrys_level) {
  auto world = make_world();
  world.regions()[1].food /= 3.0; // bbb is rich and short of food
  world.regions()[1].gdp = 1000.0 * world.regions()[0].gdp;
  const auto deal = gsg::plan_resource_deal(world, "aaa", "bbb", gsg::DealGood::Food);
  // A month of food for as many people is worth this much at home.
  const double days = deal.quantity / gsg::daily_use_of(world, "aaa", gsg::DealGood::Food);
  const double home = world.regions()[0].gdp * gsg::DiplomacyParams::k_food_gdp_share * days / 365.0;
  GSG_EXPECT(days > 0.0);
  GSG_EXPECT(std::abs(deal.proceeds - gsg::DiplomacyParams::k_deal_seller_max_markup * home) < 1e-6 * home);
}
