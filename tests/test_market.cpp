// The market's rules, prices and contracts (market.hpp).
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/market.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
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
  GSG_EXPECT(world.market().news.back().how == gsg::HireOutcome::How::Ended);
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
  GSG_EXPECT(world.market().news.back().how == gsg::HireOutcome::How::CalledHome);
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
  GSG_EXPECT(world.market().news.back().how == gsg::HireOutcome::How::Lost);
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
  // bbb is short of food; the player is the cheapest seller, ccc the other.
  world.regions()[1].food /= 3.0;
  (void)world.set_trade_pact("aaa", "bbb", true);
  const double mine = world.regions()[0].food;
  const double short_of = world.regions()[1].food;
  set_day(world, MarketParams::k_ai_days);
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
