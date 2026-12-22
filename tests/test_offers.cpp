// Offers AI countries make to the player (offers.hpp).
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/offers.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace {

using gsg::DiploOffer;
using gsg::OfferKind;
using gsg::OfferParams;
using gsg::OfferReason;

constexpr double k_pop = 1'000'000.0;
constexpr double k_daily_use = k_pop * gsg::EconomyParams::k_food_consumption_per_population;

// The player (aaa) and two AI countries of the same size, no map, so nobody
// is a neighbour and nobody has a reason to ask for anything.
gsg::WorldState make_world() {
  gsg::WorldState world;
  std::vector<gsg::CountryState> countries;
  std::vector<gsg::RegionState> regions;
  for (const char* id : {"aaa", "bbb", "ccc"}) {
    gsg::CountryState c;
    c.id = id;
    c.name = id;
    c.iso2 = std::string(id).substr(0, 2);
    c.capital_region = std::string(id) + "_cap";
    c.army_strength = 10.0;
    c.treasury = 1000.0;
    countries.push_back(c);
    gsg::RegionState r;
    r.id = c.capital_region;
    r.country = id;
    r.name = id;
    r.population = k_pop;
    r.gdp = 1000.0;
    r.food = r.energy = r.materials = k_daily_use * 90.0;
    regions.push_back(r);
  }
  world.set_countries(countries);
  world.set_regions(regions);
  (void)world.set_player_country("aaa");
  for (auto& c : world.countries()) {
    auto& n = c.inertia;
    n.seeded = true;
    n.mass = 0.5;
    n.industrial_depth = 0.3;
    n.institutional_trust = 0.5;
    n.doctrine = 0.3;
    n.anchor = {0.3, 0.5, 0.3};
    n.gravity_slow = gsg::national_gravity(n);
    n.gravity_start = n.gravity_slow;
  }
  return world;
}

void set_day(gsg::WorldState& world, std::uint64_t day) {
  auto& f = world.forces();
  f.set_counters(f.next_company_id(), f.next_engagement_id(), day);
}

// The offers day on its own, so nothing else moves.
void run_offers(gsg::WorldState& world, std::uint64_t from, std::uint64_t to) {
  for (std::uint64_t d = from; d <= to; ++d) {
    set_day(world, d);
    gsg::apply_offers_day(world);
  }
}

} // namespace

GSG_TEST(offers_need_a_reason) {
  auto world = make_world();
  DiploOffer offer;
  GSG_EXPECT(!gsg::best_offer(world, offer));
  run_offers(world, 1, 400);
  GSG_EXPECT(world.offers().open.empty());
}

GSG_TEST(offers_need_a_player) {
  auto world = make_world();
  (void)world.set_player_country("");
  (void)world.set_relation("aaa", "bbb", 0.9);
  run_offers(world, 1, 400);
  GSG_EXPECT(world.offers() == gsg::OffersState{});
}

GSG_TEST(offers_warm_country_asks_for_an_alliance_and_it_holds) {
  auto world = make_world();
  (void)world.set_relation("aaa", "bbb", 0.5);
  run_offers(world, 1, OfferParams::k_first_day - 1);
  GSG_EXPECT(world.offers().open.empty());
  run_offers(world, OfferParams::k_first_day, OfferParams::k_first_day);
  GSG_EXPECT(world.offers().open.size() == 1);
  const auto offer = world.offers().open.front();
  GSG_EXPECT(offer.from == "bbb" && offer.kind == OfferKind::Alliance &&
             offer.reason == OfferReason::Friendship && !offer.seen);
  GSG_EXPECT(gsg::accept_offer(world, offer.id));
  GSG_EXPECT(world.allied("aaa", "bbb") && world.offers().open.empty());
  for (int d = 1; d <= 365; ++d) {
    world.apply_relations_day();
    if (d % 30 == 0) world.apply_ai_assessment({});
  }
  GSG_EXPECT(world.allied("aaa", "bbb"));
  // Answering twice does nothing.
  GSG_EXPECT(!gsg::accept_offer(world, offer.id) && !gsg::decline_offer(world, offer.id));
}

GSG_TEST(offers_say_why_a_country_leans_on_the_player) {
  // A stronger army far away is a protector; better institutions are trusted.
  auto world = make_world();
  world.find_country("aaa")->inertia.doctrine = 0.9;
  world.apply_ai_assessment({});
  (void)world.set_relation("aaa", "bbb", 0.2);
  DiploOffer offer;
  GSG_EXPECT(gsg::best_offer(world, offer));
  GSG_EXPECT(offer.from == "bbb" && offer.kind == OfferKind::Alliance &&
             offer.reason == OfferReason::Security);

  world = make_world();
  world.find_country("aaa")->inertia.institutional_trust = 0.9;
  world.apply_ai_assessment({});
  GSG_EXPECT(gsg::best_offer(world, offer));
  GSG_EXPECT(offer.reason == OfferReason::Trust);
}

GSG_TEST(offers_threatened_country_seeks_a_protector) {
  auto world = make_world();
  world.forces().crises().push_back(
      {7, "ccc", "bbb", gsg::WarReason::BorderHostility, 0, 60, 1.0});
  DiploOffer offer;
  // A stranger far away does not think of the player; a friendly one does.
  GSG_EXPECT(!gsg::best_offer(world, offer));
  (void)world.set_relation("aaa", "bbb", 0.12);
  GSG_EXPECT(gsg::best_offer(world, offer));
  GSG_EXPECT(offer.from == "bbb" && offer.kind == OfferKind::Alliance &&
             offer.reason == OfferReason::Threatened && offer.third == "ccc");
  // Not from a player who could not face the threat down...
  world.find_country("ccc")->army_strength = 100.0;
  GSG_EXPECT(!gsg::best_offer(world, offer));
  // ...nor against the player's own ally.
  world.find_country("ccc")->army_strength = 10.0;
  (void)world.set_alliance("aaa", "ccc", true);
  GSG_EXPECT(!gsg::best_offer(world, offer) || offer.from != "bbb");
}

GSG_TEST(offers_common_enemy_brings_countries_together) {
  auto world = make_world();
  (void)world.set_war("aaa", "ccc", true);
  (void)world.set_relation("bbb", "ccc", -0.8);
  DiploOffer offer;
  GSG_EXPECT(gsg::best_offer(world, offer));
  GSG_EXPECT(offer.from == "bbb" && offer.reason == OfferReason::CommonEnemy &&
             offer.third == "ccc");
}

GSG_TEST(offers_bigger_market_draws_a_trade_agreement) {
  auto world = make_world();
  (void)world.set_relation("aaa", "bbb", 0.18);
  DiploOffer offer;
  GSG_EXPECT(gsg::best_offer(world, offer));
  GSG_EXPECT(offer.from == "bbb" && offer.kind == OfferKind::TradeAgreement);
  offer.id = 5;
  world.offers().open.push_back(offer);
  GSG_EXPECT(gsg::accept_offer(world, 5));
  GSG_EXPECT(world.trade_pact("aaa", "bbb"));
  // Signed, so it has nothing more to ask.
  GSG_EXPECT(!gsg::best_offer(world, offer));
}

GSG_TEST(offers_trade_partner_comes_back_for_an_alliance) {
  auto world = make_world();
  (void)world.set_trade_pact("aaa", "bbb", true);
  (void)world.set_relation("aaa", "bbb", 0.3);
  world.apply_ai_assessment({});
  DiploOffer offer;
  GSG_EXPECT(gsg::best_offer(world, offer));
  GSG_EXPECT(offer.kind == OfferKind::Alliance && offer.reason == OfferReason::Partner);
}

GSG_TEST(offers_democracy_and_autocracy_keep_their_distance) {
  auto world = make_world();
  (void)world.set_relation("aaa", "bbb", 0.18);
  for (auto& c : world.countries()) c.politics.seeded = true;
  world.find_country("aaa")->politics.regime = gsg::Regime::Democracy;
  world.find_country("bbb")->politics.regime = gsg::Regime::Autocracy;
  DiploOffer offer;
  GSG_EXPECT(!gsg::best_offer(world, offer));
  world.find_country("bbb")->politics.regime = gsg::Regime::Democracy;
  GSG_EXPECT(gsg::best_offer(world, offer));
}

GSG_TEST(offers_goods_when_one_side_runs_short) {
  auto world = make_world();
  auto& mine = world.regions()[0];
  auto& theirs = world.regions()[1];
  mine.food = k_daily_use * 200.0;
  theirs.food = k_daily_use * 20.0;
  DiploOffer offer;
  GSG_EXPECT(gsg::best_offer(world, offer));
  GSG_EXPECT(offer.from == "bbb" && offer.kind == OfferKind::BuyGoods &&
             offer.good == gsg::DealGood::Food && offer.reason == OfferReason::Shortage);
  offer.id = 1;
  world.offers().open.push_back(offer);
  const double money = world.countries()[0].treasury;
  GSG_EXPECT(gsg::accept_offer(world, 1));
  GSG_EXPECT(world.countries()[0].treasury > money);
  GSG_EXPECT(theirs.food > k_daily_use * 45.0 && mine.food < k_daily_use * 200.0);

  world = make_world();
  world.regions()[0].energy = k_daily_use * 10.0;
  world.regions()[2].energy = k_daily_use * 300.0;
  world.regions()[1].energy = k_daily_use * 60.0;
  GSG_EXPECT(gsg::best_offer(world, offer));
  GSG_EXPECT(offer.from == "ccc" && offer.kind == OfferKind::SellGoods &&
             offer.reason == OfferReason::PlayerShortage);
}

GSG_TEST(offers_come_one_at_a_time_and_lapse) {
  auto world = make_world();
  (void)world.set_relation("aaa", "bbb", 0.6);
  (void)world.set_relation("aaa", "ccc", 0.5);
  run_offers(world, 1, 59);
  GSG_EXPECT(world.offers().open.size() == 1 && world.offers().open[0].from == "bbb");
  run_offers(world, 60, 89);
  GSG_EXPECT(world.offers().open.size() == 1);
  // Unanswered, the first runs out; the second country then gets its turn.
  run_offers(world, 90, 90);
  GSG_EXPECT(world.offers().open.size() == 1 && world.offers().open[0].from == "ccc");
  GSG_EXPECT(world.relation_between("aaa", "bbb") == 0.6);
  // Nobody asks again within the year.
  run_offers(world, 91, 394);
  GSG_EXPECT(world.offers().open.empty());
  run_offers(world, 395, 420);
  GSG_EXPECT(world.offers().open.size() == 1 && world.offers().open[0].from == "bbb");
}

GSG_TEST(offers_saying_no_costs_a_little_goodwill) {
  auto world = make_world();
  (void)world.set_relation("aaa", "bbb", 0.5);
  run_offers(world, 30, 30);
  GSG_EXPECT(gsg::decline_offer(world, world.offers().open.front().id));
  GSG_EXPECT(world.offers().open.empty());
  GSG_EXPECT(std::fabs(world.relation_between("aaa", "bbb") -
                       (0.5 - OfferParams::k_decline_relation)) < 1e-12);
}

GSG_TEST(offers_drop_when_they_stop_making_sense) {
  auto world = make_world();
  (void)world.set_relation("aaa", "bbb", 0.5);
  run_offers(world, 30, 30);
  GSG_EXPECT(world.offers().open.size() == 1);
  (void)world.set_war("aaa", "bbb", true);
  GSG_EXPECT(!gsg::offer_stands(world, world.offers().open.front()));
  run_offers(world, 31, 31);
  GSG_EXPECT(world.offers().open.empty());
}

GSG_TEST(offers_survive_a_save) {
  gsg::Simulation sim;
  sim.world() = make_world();
  sim.world().forces().crises().push_back(
      {7, "ccc", "bbb", gsg::WarReason::BorderHostility, 0, 60, 1.0});
  (void)sim.world().set_relation("aaa", "bbb", 0.2);
  run_offers(sim.world(), 30, 30);
  GSG_EXPECT(sim.world().offers().open.size() == 1);
  sim.world().offers().open.front().seen = true;
  gsg::Simulation loaded;
  gsg::deserialize_simulation(loaded, gsg::serialize_simulation(sim));
  GSG_EXPECT(loaded.world().offers() == sim.world().offers());
  // A save from before offers loads with none.
  std::string text = gsg::serialize_simulation(sim);
  std::string old;
  for (std::size_t at = 0; at < text.size();) {
    const auto end = text.find('\n', at);
    const auto line = text.substr(at, end - at + 1);
    if (line.rfind("offer", 0) != 0) old += line;
    at = end + 1;
  }
  gsg::deserialize_simulation(loaded, old);
  GSG_EXPECT(loaded.world().offers() == gsg::OffersState{});
}
