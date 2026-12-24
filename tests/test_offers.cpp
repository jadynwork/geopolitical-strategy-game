// Offers AI countries make to the player (offers.hpp).
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/offers.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/settlement.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>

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

// The player attacked bbb, which has a second region, long enough ago that bbb
// will talk about peace.
gsg::WorldState make_war() {
  auto world = make_world();
  auto regions = world.regions();
  auto extra = regions[1];
  extra.id = extra.name = "bbb_1";
  regions.push_back(extra);
  world.set_regions(std::move(regions));
  GSG_EXPECT(gsg::declare_war(world, "aaa", "bbb"));
  return world;
}

void take(gsg::WorldState& world, const std::string& captor, const std::string& id) {
  for (auto& r : world.regions()) {
    if (r.id == id) (void)gsg::capture_region(world, r, captor);
  }
}

void exhaust(gsg::WorldState& world, const char* id) {
  world.find_country(id)->inertia.war_exhaustion = gsg::ForcesParams::k_peace_exhaustion;
}

constexpr std::uint64_t k_talk = gsg::ForcesParams::k_peace_min_war_days;

} // namespace

GSG_TEST(offers_peace_comes_from_a_country_that_has_had_enough) {
  auto world = make_war();
  // Too soon, then on the first look after that.
  run_offers(world, 1, k_talk - 1);
  GSG_EXPECT(world.offers().open.empty());
  run_offers(world, k_talk, k_talk + 10);
  GSG_EXPECT(world.offers().open.size() == 1);
  const auto offer = world.offers().open.front();
  GSG_EXPECT(offer.kind == OfferKind::Peace && offer.from == "bbb");
  GSG_EXPECT(offer.reason == OfferReason::NeverWanted);
  GSG_EXPECT(gsg::accept_offer(world, offer.id));
  GSG_EXPECT(!world.at_war("aaa", "bbb"));
  GSG_EXPECT(world.offers().open.empty());
}

GSG_TEST(offers_peace_saying_no_costs_nothing_and_comes_again) {
  auto world = make_war();
  run_offers(world, k_talk, k_talk + 10);
  GSG_EXPECT(world.offers().open.size() == 1);
  const auto first = world.offers().open.front();
  const double relation = world.relation_between("aaa", "bbb");
  GSG_EXPECT(gsg::decline_offer(world, first.id));
  GSG_EXPECT(world.at_war("aaa", "bbb"));
  GSG_EXPECT(world.relation_between("aaa", "bbb") == relation);
  run_offers(world, first.day + 1, first.day + OfferParams::k_peace_cooldown_days - 1);
  GSG_EXPECT(world.offers().open.empty());
  run_offers(world, first.day + OfferParams::k_peace_cooldown_days,
             first.day + OfferParams::k_peace_cooldown_days + 10);
  GSG_EXPECT(world.offers().open.size() == 1);
}

GSG_TEST(offers_peace_keeps_up_with_the_front) {
  auto world = make_war();
  exhaust(world, "bbb");
  take(world, "aaa", "bbb_1");
  set_day(world, k_talk);
  DiploOffer offer;
  GSG_EXPECT(gsg::peace_offer(world, "bbb", offer));
  GSG_EXPECT(offer.reason == OfferReason::Exhausted);
  offer.id = 1;
  offer.terms.ceded = {"bbb_1"};
  world.offers().open = {offer};
  GSG_EXPECT(gsg::offer_stands(world, offer));
  // bbb wins the region back: the same offer now carries terms that work.
  take(world, "bbb", "bbb_1");
  GSG_EXPECT(!gsg::offer_stands(world, offer));
  GSG_EXPECT(!gsg::accept_offer(world, 1));
  GSG_EXPECT(world.at_war("aaa", "bbb"));
  world.offers().open = {offer};
  run_offers(world, k_talk + 1, k_talk + 1);
  GSG_EXPECT(world.offers().open.size() == 1 && world.offers().open.front().id == 1);
  GSG_EXPECT(world.offers().open.front().terms.ceded.empty());
  GSG_EXPECT(gsg::accept_offer(world, 1));
  GSG_EXPECT(!world.at_war("aaa", "bbb"));
}

GSG_TEST(offers_peace_reaches_a_player_who_has_lost_everything) {
  auto world = make_world();
  auto& home = world.regions().front();
  home.population *= 0.1;
  home.gdp *= 0.1;
  GSG_EXPECT(gsg::declare_war(world, "bbb", "aaa"));
  take(world, "bbb", "aaa_cap");
  exhaust(world, "bbb");
  run_offers(world, k_talk, k_talk + 10);
  GSG_EXPECT(world.offers().open.size() == 1);
  GSG_EXPECT(world.offers().open.front().kind == OfferKind::Peace);
}

GSG_TEST(offers_peace_does_not_wait_behind_other_offers) {
  auto world = make_war();
  (void)world.set_relation("aaa", "ccc", 0.5);
  run_offers(world, 30, 30);
  GSG_EXPECT(world.offers().open.size() == 1);
  exhaust(world, "bbb");
  run_offers(world, 31, 40);
  GSG_EXPECT(world.offers().open.size() == 2);
  GSG_EXPECT(world.offers().open.front().kind == OfferKind::Peace);
  GSG_EXPECT(world.offers().open.back().from == "ccc");
}

GSG_TEST(offers_peace_survives_a_save) {
  gsg::Simulation sim;
  sim.world() = make_war();
  run_offers(sim.world(), k_talk, k_talk + 10);
  GSG_EXPECT(sim.world().offers().open.size() == 1);
  sim.world().offers().open.front().terms.ceded = {"bbb_1", "bbb_cap"};
  gsg::Simulation loaded;
  gsg::deserialize_simulation(loaded, gsg::serialize_simulation(sim));
  GSG_EXPECT(loaded.world().offers() == sim.world().offers());
  GSG_EXPECT(loaded.world().offers().sent.front().kind == OfferKind::Peace);
}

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

GSG_TEST(offers_for_goods_come_from_buyers_that_matter) {
  auto world = make_world();
  world.regions()[0].food = k_daily_use * 200.0;
  world.regions()[1].food = 0.0;
  world.regions()[2].food = k_daily_use * 10.0;
  // bbb is hungrier, but all it needs is a rounding error to the player.
  world.regions()[1].population *= 0.001;
  DiploOffer offer;
  GSG_EXPECT(gsg::best_offer(world, offer) && offer.from == "ccc");
  world.regions()[2].food = k_daily_use * 90.0;
  GSG_EXPECT(!gsg::best_offer(world, offer));
}

GSG_TEST(offers_for_goods_leave_a_longer_gap) {
  auto world = make_world();
  world.regions()[0].food = k_daily_use * 200.0;
  world.regions()[1].food = world.regions()[2].food = 0.0;
  run_offers(world, 30, 30);
  GSG_EXPECT(world.offers().open.size() == 1);
  GSG_EXPECT(world.offers().open.front().kind == OfferKind::BuyGoods);
  run_offers(world, 31, 149);
  GSG_EXPECT(world.offers().open.empty());
  run_offers(world, 150, 150);
  GSG_EXPECT(world.offers().open.size() == 1);
}

GSG_TEST(offers_of_each_sort_take_turns) {
  // Shortages last for years: they must leave room for alliances and trade.
  auto world = make_world();
  world.regions()[0].food = k_daily_use * 200.0;
  world.regions()[2].food = 0.0;
  (void)world.set_relation("aaa", "bbb", 0.6);
  DiploOffer offer;
  GSG_EXPECT(gsg::best_offer(world, offer) && offer.kind == OfferKind::Alliance);
  world.offers().sent.push_back({"zzz", 0, OfferKind::Alliance});
  GSG_EXPECT(gsg::best_offer(world, offer) && offer.kind == OfferKind::BuyGoods);
  world.offers().sent.push_back({"yyy", 0, OfferKind::BuyGoods});
  GSG_EXPECT(gsg::best_offer(world, offer) && offer.kind == OfferKind::TradeAgreement);
  world.offers().sent.push_back({"xxx", 60, OfferKind::TradeAgreement});
  GSG_EXPECT(gsg::best_offer(world, offer) && offer.kind == OfferKind::Alliance);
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

// Two countries with the same shortage: the one next door asks, not the one
// whose name comes first.
GSG_TEST(offers_for_goods_come_from_nearby_first) {
  auto world = make_world();
  world.regions()[0].food = k_daily_use * 200.0;
  world.regions()[1].food = world.regions()[2].food = k_daily_use * 20.0;
  DiploOffer offer;
  GSG_EXPECT(gsg::best_offer(world, offer) && offer.from == "bbb");
  auto map = std::make_shared<gsg::RegionMap>();
  for (const auto& [id, lon] : {std::pair{"aaa_cap", 0.0}, {"bbb_cap", 150.0}, {"ccc_cap", 5.0}}) {
    gsg::RegionGeo g;
    g.id = id;
    g.lon = lon;
    map->index_of.emplace(g.id, static_cast<std::uint32_t>(map->regions.size()));
    map->regions.push_back(g);
  }
  world.forces().set_map(map);
  GSG_EXPECT(gsg::best_offer(world, offer) && offer.from == "ccc");
}
