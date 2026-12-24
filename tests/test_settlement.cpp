// How wars end (D-046): occupied land, peace terms and what they do.
#include "gsg/sim/crisis.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/reputation.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/settlement.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using gsg::PeaceAnswer;
using gsg::PeaceTerms;
using FP = gsg::ForcesParams;

/// "aaa" and "bbb" with a capital and four provinces each, "ccc" with one
/// region. Every region is worth the same: a fifth of its country.
gsg::WorldState make_world() {
  gsg::WorldState world;
  std::vector<gsg::CountryState> countries;
  std::vector<gsg::RegionState> regions;
  const auto add_region = [&](const std::string& id, const std::string& owner) {
    gsg::RegionState r;
    r.id = id;
    r.name = id;
    r.country = owner;
    r.population = 1.0e6;
    r.gdp = 100.0;
    r.unrest = 0.1;
    regions.push_back(r);
  };
  for (const std::string id : {"aaa", "bbb", "ccc"}) {
    gsg::CountryState c;
    c.id = id;
    c.name = id;
    c.iso2 = id.substr(0, 2);
    c.capital_region = id + "_cap";
    c.treasury = 100.0;
    c.army_strength = 5.0;
    c.readiness = 0.6;
    countries.push_back(c);
    add_region(id + "_cap", id);
    if (id == "ccc") continue;
    for (int i = 1; i <= 4; ++i) add_region(id + "_" + std::to_string(i), id);
  }
  world.set_countries(std::move(countries));
  world.set_regions(std::move(regions));
  (void)world.seed_starting_programs({});
  world.set_player_country("aaa");
  return world;
}

gsg::RegionState& region(gsg::WorldState& w, const std::string& id) {
  for (auto& r : w.regions()) {
    if (r.id == id) return r;
  }
  throw std::runtime_error("no region " + id);
}

void take(gsg::WorldState& w, const std::string& captor, const std::vector<std::string>& ids) {
  for (const auto& id : ids) (void)gsg::capture_region(w, region(w, id), captor);
}

/// Player "aaa" attacked "bbb" long enough ago that it will talk.
gsg::WorldState long_war() {
  auto w = make_world();
  GSG_EXPECT(gsg::declare_war(w, "aaa", "bbb"));
  auto& f = w.forces();
  f.set_counters(f.next_company_id(), f.next_engagement_id(), f.day() + FP::k_peace_min_war_days);
  return w;
}

void exhaust(gsg::WorldState& w, const char* id) {
  w.find_country(id)->inertia.war_exhaustion = FP::k_peace_exhaustion;
}

} // namespace

GSG_TEST(captured_land_remembers_its_owner_until_freed) {
  auto w = make_world();
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  take(w, "aaa", {"bbb_2", "bbb_1"});
  GSG_EXPECT(region(w, "bbb_1").country == "aaa");
  GSG_EXPECT(region(w, "bbb_1").unrest > 0.3);
  GSG_EXPECT(w.forces().occupations().size() == 2);
  GSG_EXPECT(w.forces().occupations()[0].region == "bbb_1");
  GSG_EXPECT(gsg::occupied_from(w, "bbb_1") == "bbb");
  // Taken back by its owner: no longer occupied, and calm again.
  take(w, "bbb", {"bbb_1"});
  GSG_EXPECT(region(w, "bbb_1").country == "bbb");
  GSG_EXPECT(region(w, "bbb_1").unrest < 0.11);
  GSG_EXPECT(gsg::occupied_from(w, "bbb_1").empty());
  // A third country at war only with the occupier frees it for its owner.
  GSG_EXPECT(w.set_war("aaa", "ccc", true));
  take(w, "ccc", {"bbb_2"});
  GSG_EXPECT(region(w, "bbb_2").country == "bbb");
  GSG_EXPECT(w.forces().occupations().empty());
}

GSG_TEST(settlement_moves_ceded_land_and_returns_the_rest) {
  auto w = long_war();
  take(w, "aaa", {"bbb_1", "bbb_2"});
  take(w, "bbb", {"aaa_1", "aaa_2"});
  // A term that names land nobody took is stale: nothing changes.
  GSG_EXPECT(!gsg::apply_settlement(w, "aaa", "bbb", PeaceTerms{{"bbb_3"}}));
  GSG_EXPECT(w.at_war("aaa", "bbb"));
  GSG_EXPECT(gsg::apply_settlement(w, "aaa", "bbb", PeaceTerms{{"aaa_2", "bbb_1"}}));
  GSG_EXPECT(!w.at_war("aaa", "bbb"));
  GSG_EXPECT(region(w, "bbb_1").country == "aaa");
  GSG_EXPECT(region(w, "bbb_2").country == "bbb");
  GSG_EXPECT(region(w, "aaa_1").country == "aaa");
  GSG_EXPECT(region(w, "aaa_2").country == "bbb");
  GSG_EXPECT(w.forces().occupations().empty());
  GSG_EXPECT(w.forces().war_goals().empty());
  GSG_EXPECT(w.forces().peaces().size() == 1);
  GSG_EXPECT(w.forces().peaces()[0].a_gained == 1 && w.forces().peaces()[0].b_gained == 1);
}

GSG_TEST(peace_stops_the_battles_between_the_two) {
  auto w = long_war();
  gsg::Company c;
  c.id = 7;
  c.owner = "aaa";
  c.region = "bbb_1";
  c.troops = 100;
  c.engagement = 3;
  w.forces().companies().push_back(c);
  gsg::Engagement e;
  e.id = 3;
  e.region = "bbb_1";
  e.attacker = 7;
  e.attacker_country = "aaa";
  e.defender_country = "bbb";
  e.awaiting_player = true;
  w.forces().engagements().push_back(e);
  GSG_EXPECT(gsg::apply_settlement(w, "aaa", "bbb", {}));
  GSG_EXPECT(w.forces().engagements().empty());
  GSG_EXPECT(w.forces().companies()[0].engagement == 0);
}

GSG_TEST(a_country_yields_more_land_the_worse_its_war_goes) {
  auto w = long_war();
  take(w, "aaa", {"bbb_1", "bbb_2", "bbb_3"});
  // Fresh: it takes a white peace, but will not sign a fifth of itself away.
  GSG_EXPECT(gsg::peace_answer(w, "aaa", "bbb") == PeaceAnswer::AcceptDefender);
  const auto fresh = gsg::weigh_peace(w, "aaa", "bbb", PeaceTerms{{"bbb_1", "bbb_2"}});
  GSG_EXPECT(fresh.answer == PeaceAnswer::RefuseTooMuch);
  GSG_EXPECT(fresh.cost > 0.39 && fresh.cost < 0.41);
  // Exhausted: two of the three, not all.
  exhaust(w, "bbb");
  const auto tired = gsg::weigh_peace(w, "aaa", "bbb", PeaceTerms{{"bbb_1", "bbb_2"}});
  GSG_EXPECT(tired.yield > fresh.yield);
  GSG_EXPECT(tired.answer == PeaceAnswer::AcceptExhausted);
  GSG_EXPECT(gsg::peace_answer(w, "aaa", "bbb", PeaceTerms{{"bbb_1", "bbb_2", "bbb_3"}}) ==
             PeaceAnswer::RefuseTooMuch);
  GSG_EXPECT((gsg::best_terms(w, "aaa", "bbb") == PeaceTerms{{"bbb_1", "bbb_2"}}));
  // Its capital too: all three provinces, never the capital.
  take(w, "aaa", {"bbb_cap"});
  GSG_EXPECT(gsg::peace_answer(w, "aaa", "bbb", PeaceTerms{{"bbb_cap"}}) ==
             PeaceAnswer::RefuseCapital);
  GSG_EXPECT((gsg::best_terms(w, "aaa", "bbb") == PeaceTerms{{"bbb_1", "bbb_2", "bbb_3"}}));
  // Beaten outright: whatever the victor says.
  take(w, "aaa", {"bbb_4"});
  GSG_EXPECT(w.at_war("aaa", "bbb"));
  const auto all = gsg::best_terms(w, "aaa", "bbb");
  GSG_EXPECT(all.ceded.size() == 5);
  GSG_EXPECT(gsg::offer_peace(w, "aaa", "bbb", all) == PeaceAnswer::AcceptBeaten);
  GSG_EXPECT(region(w, "bbb_cap").country == "aaa");
}

GSG_TEST(player_can_buy_peace_with_land) {
  auto w = long_war();
  take(w, "bbb", {"aaa_1", "aaa_2"});
  w.find_country("bbb")->army_strength = 50.0;
  GSG_EXPECT(gsg::peace_answer(w, "aaa", "bbb") == PeaceAnswer::RefuseWinning);
  const PeaceTerms both{{"aaa_1", "aaa_2"}};
  GSG_EXPECT(gsg::peace_answer(w, "aaa", "bbb", both) == PeaceAnswer::AcceptGains);
  GSG_EXPECT(gsg::best_terms(w, "aaa", "bbb") == both);
  // Once the armies are even it would still rather keep some of it.
  w.find_country("bbb")->army_strength = 5.0;
  GSG_EXPECT(gsg::peace_answer(w, "aaa", "bbb") == PeaceAnswer::RefuseTooMuch);
  const auto best = gsg::best_terms(w, "aaa", "bbb");
  GSG_EXPECT(best.ceded.size() == 1);
  GSG_EXPECT(gsg::accepts(gsg::peace_answer(w, "aaa", "bbb", best)));
}

GSG_TEST(aggressor_takes_peace_only_when_it_keeps_its_goal) {
  auto w = make_world();
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  w.forces().war_goals().push_back(
      {"bbb", "aaa", gsg::WarReason::BorderHostility, 0, {"aaa_1"}});
  take(w, "bbb", {"aaa_1", "aaa_2"});
  GSG_EXPECT(gsg::peace_answer(w, "aaa", "bbb") == PeaceAnswer::RefuseGoal);
  GSG_EXPECT(gsg::peace_answer(w, "aaa", "bbb", PeaceTerms{{"aaa_1"}}) ==
             PeaceAnswer::AcceptGoalHeld);
  GSG_EXPECT((gsg::best_terms(w, "aaa", "bbb") == PeaceTerms{{"aaa_1"}}));
  GSG_EXPECT((gsg::settlement_terms(w, "bbb", "aaa") == PeaceTerms{{"aaa_1"}}));
}

GSG_TEST(ai_wars_settle_on_the_goal_and_spare_the_capital) {
  auto w = make_world();
  w.set_player_country("ccc");
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  w.forces().war_goals().push_back(
      {"bbb", "aaa", gsg::WarReason::Opportunism, 0, {"aaa_1", "aaa_cap"}});
  take(w, "bbb", {"aaa_1", "aaa_2", "aaa_3", "aaa_4", "aaa_cap"});
  GSG_EXPECT((gsg::settlement_terms(w, "bbb", "aaa") == PeaceTerms{{"aaa_1"}}));
  // Only a breakaway can be reclaimed whole.
  w.forces().war_goals()[0].reason = gsg::WarReason::ReclaimBreakaway;
  GSG_EXPECT((gsg::settlement_terms(w, "bbb", "aaa") == PeaceTerms{{"aaa_1", "aaa_cap"}}));
}

GSG_TEST(losing_ai_opens_below_what_it_would_yield) {
  auto w = long_war();
  take(w, "aaa", {"bbb_1", "bbb_2", "bbb_3"});
  exhaust(w, "bbb");
  const auto offer = gsg::settlement_terms(w, "bbb", "aaa");
  const auto best = gsg::best_terms(w, "aaa", "bbb");
  GSG_EXPECT(offer.ceded.size() == 1);
  GSG_EXPECT(best.ceded.size() == 2);
  GSG_EXPECT(gsg::accepts(gsg::peace_answer(w, "aaa", "bbb", offer)));
}

GSG_TEST(ai_with_much_of_its_land_occupied_offers_some_of_it) {
  auto w = long_war();
  take(w, "aaa", {"bbb_1"});
  GSG_EXPECT(gsg::settlement_terms(w, "bbb", "aaa").ceded.empty());
  // Most of it taken: it yields a region even before it is worn down.
  region(w, "bbb_1").gdp = region(w, "bbb_1").population = 1.0;
  take(w, "aaa", {"bbb_2", "bbb_3", "bbb_4"});
  GSG_EXPECT(!gsg::settlement_terms(w, "bbb", "aaa").ceded.empty());
}

GSG_TEST(land_goes_home_when_a_war_ends_without_terms) {
  auto w = make_world();
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  take(w, "aaa", {"bbb_1"});
  gsg::sweep_occupations(w);
  GSG_EXPECT(region(w, "bbb_1").country == "aaa");
  GSG_EXPECT(w.set_war("aaa", "bbb", false));
  gsg::apply_forces_day(w);
  GSG_EXPECT(region(w, "bbb_1").country == "bbb");
  GSG_EXPECT(w.forces().occupations().empty());
}

GSG_TEST(occupied_land_that_revolts_goes_home) {
  auto w = make_world();
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  take(w, "aaa", {"bbb_1"});
  auto& r = region(w, "bbb_1");
  r.unrest = 1.0;
  r.rebelling = true;
  r.rebelling_days = gsg::EconomyParams::k_secession_rebelling_days_required;
  const auto countries = w.countries().size();
  w.apply_rebellion_day();
  GSG_EXPECT(region(w, "bbb_1").country == "bbb");
  GSG_EXPECT(!region(w, "bbb_1").rebelling);
  GSG_EXPECT(w.countries().size() == countries);
}

GSG_TEST(occupations_round_trip_through_a_save) {
  gsg::Simulation sim{};
  sim.world() = make_world();
  GSG_EXPECT(sim.world().set_war("aaa", "bbb", true));
  take(sim.world(), "aaa", {"bbb_1", "bbb_3"});
  const auto text = gsg::serialize_simulation(sim);
  gsg::Simulation loaded{};
  gsg::deserialize_simulation(loaded, text);
  GSG_EXPECT(loaded.world().forces().occupations() == sim.world().forces().occupations());
  GSG_EXPECT(loaded.world() == sim.world());
  const PeaceTerms terms{{"bbb_1", "bbb_3"}};
  GSG_EXPECT(gsg::peace_terms_from_string(gsg::peace_terms_to_string(terms)) == terms);
  GSG_EXPECT(gsg::peace_terms_from_string("").ceded.empty());
}

GSG_TEST(attacking_again_right_after_peace_breaks_it) {
  auto w = long_war();
  GSG_EXPECT(gsg::truce_between(w, "aaa", "bbb") == 0);
  GSG_EXPECT(gsg::apply_settlement(w, "aaa", "bbb", {}));
  GSG_EXPECT(gsg::truce_between(w, "bbb", "aaa") == gsg::SettlementParams::k_truce_days);
  // Still hostile from the war, which used to count as cause for the next.
  GSG_EXPECT(w.relation_between("aaa", "bbb") <=
             gsg::EconomyParams::k_relation_hostile_threshold);
  GSG_EXPECT(gsg::judge_war(w, "aaa", "bbb") == gsg::Deed::BrokePeace);
  GSG_EXPECT(gsg::in_respite(w, "bbb", "aaa"));
  // A save keeps it.
  gsg::Simulation sim{};
  sim.world() = w;
  gsg::Simulation loaded{};
  gsg::deserialize_simulation(loaded, gsg::serialize_simulation(sim));
  GSG_EXPECT(gsg::judge_war(loaded.world(), "aaa", "bbb") == gsg::Deed::BrokePeace);
  // They threaten us: that is cause again.
  auto threatened = w;
  threatened.forces().crises().push_back(
      {1, "bbb", "aaa", gsg::WarReason::BorderHostility, 1, 61, 1.0});
  GSG_EXPECT(gsg::judge_war(threatened, "aaa", "bbb") == gsg::Deed::Count);
  // Two years on it has run out.
  auto later = w;
  auto& f = later.forces();
  f.set_counters(f.next_company_id(), f.next_engagement_id(),
                 f.day() + gsg::SettlementParams::k_truce_days);
  GSG_EXPECT(gsg::judge_war(later, "aaa", "bbb") == gsg::Deed::Count);
  GSG_EXPECT(gsg::perform_diplomacy(w, "aaa", "bbb", gsg::DiploAction::DeclareWar).done);
  GSG_EXPECT(gsg::standing_of(w, "aaa") <= -gsg::ReputationParams::k_broke_peace + 1e-9);
}

GSG_TEST(peace_terms_read_as_one_sentence) {
  auto w = long_war();
  GSG_EXPECT(gsg::peace_terms_text(w, "aaa", "bbb", {}) ==
             "The war ends and no land changes hands");
  take(w, "aaa", {"bbb_1", "bbb_2"});
  take(w, "bbb", {"aaa_1"});
  GSG_EXPECT(gsg::peace_terms_text(w, "aaa", "bbb", PeaceTerms{{"bbb_1"}}) ==
             "You keep bbb_1; they give back aaa_1; you give back bbb_2");
  GSG_EXPECT(gsg::peace_terms_text(w, "bbb", "aaa", PeaceTerms{{"bbb_1"}}) ==
             "They keep bbb_1; they give back bbb_2; you give back aaa_1");
}

GSG_TEST(country_menu_offers_the_best_terms) {
  auto w = long_war();
  exhaust(w, "bbb");
  take(w, "aaa", {"bbb_1", "bbb_2"});
  const auto options = gsg::diplomacy_options(w, "aaa", "bbb");
  const auto it = std::find_if(options.begin(), options.end(), [](const auto& o) {
    return o.action == gsg::DiploAction::MakePeace;
  });
  GSG_EXPECT(it != options.end() && it->available);
  GSG_EXPECT(it->detail == "You keep bbb_1; you give back bbb_2" ||
             it->detail == "You keep bbb_1 and bbb_2");
  GSG_EXPECT(gsg::perform_diplomacy(w, "aaa", "bbb", gsg::DiploAction::MakePeace).done);
  GSG_EXPECT(region(w, "bbb_1").country == "aaa");
}
