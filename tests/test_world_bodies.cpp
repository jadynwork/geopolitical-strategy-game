// The Security Council and IMF loans (world_bodies.hpp, D-053).
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/nuclear.hpp"
#include "gsg/sim/reputation.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_bodies.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace {

using gsg::CouncilOutcome;
using gsg::ResolutionKind;
using gsg::Vote;
using WP = gsg::WorldBodiesParams;

/// Every UN member with one region, all alike. The player is DEU, with no seat.
gsg::WorldState make_world(const char* player = "DEU") {
  gsg::WorldState world;
  std::vector<gsg::CountryState> countries;
  std::vector<gsg::RegionState> regions;
  for (const auto& m : gsg::default_un_members()) {
    gsg::CountryState c;
    c.id = m.country;
    c.name = m.country;
    c.capital_region = m.country + "_0";
    c.treasury = 1.0e9;
    c.government.political_capital = 9.0;
    c.inertia.seeded = true;
    c.inertia.mass = 0.5;
    countries.push_back(c);
    gsg::RegionState r;
    r.id = c.capital_region;
    r.name = r.id;
    r.country = m.country;
    r.population = 1.0e6;
    r.gdp = 1000.0;
    regions.push_back(r);
  }
  world.set_countries(countries);
  world.set_regions(regions);
  (void)world.set_player_country(player);
  world.forces().set_counters(1, 1, 1);
  gsg::seed_council(world);
  return world;
}

/// The council's day on its own, so nothing else moves.
void run_days(gsg::WorldState& world, std::uint64_t days) {
  for (std::uint64_t i = 0; i < days; ++i) {
    world.forces().set_counters(1, 1, world.forces().day() + 1);
    gsg::apply_world_bodies_day(world);
  }
}

/// IRN used a nuclear weapon: as strong a case as there is.
void give_case(gsg::WorldState& world, const char* id = "IRN") {
  gsg::NuclearEvent e;
  e.day = world.forces().day();
  e.kind = gsg::NuclearEventKind::Struck;
  e.country = id;
  e.target = "ISR";
  world.nuclear().events.push_back(e);
}

std::vector<std::string> seated(const gsg::WorldState& world) {
  std::vector<std::string> out;
  for (const auto& s : world.bodies().seats) out.push_back(s.country);
  std::sort(out.begin(), out.end());
  return out;
}

} // namespace

GSG_TEST(council_starts_with_the_real_fifteen) {
  const auto world = make_world();
  const std::vector<std::string> real{"BHR", "CHN", "COD", "COL", "DNK", "FRA", "GBR", "GRC",
                                      "LBR", "LVA", "PAK", "PAN", "RUS", "SOM", "USA"};
  GSG_EXPECT(seated(world) == real);
  GSG_EXPECT(gsg::council_seat(world, "USA")->permanent);
  GSG_EXPECT(!gsg::council_seat(world, "PAK")->permanent);
  GSG_EXPECT(gsg::council_seat(world, "DEU") == nullptr);
  GSG_EXPECT(gsg::default_un_members().size() == 193);
}

GSG_TEST(council_needs_a_case_before_it_hears_one) {
  auto world = make_world();
  GSG_EXPECT(gsg::council_case(world, "IRN") == 0.0);
  GSG_EXPECT(!gsg::propose_resolution(world, "DEU", "IRN", ResolutionKind::Condemn).done);
  give_case(world);
  GSG_EXPECT(gsg::council_case(world, "IRN") >= WP::k_case_nuclear_use - 1e-9);
  const double before = world.find_country("DEU")->government.political_capital;
  GSG_EXPECT(gsg::propose_resolution(world, "DEU", "IRN", ResolutionKind::Condemn).done);
  GSG_EXPECT(world.find_country("DEU")->government.political_capital < before);
  GSG_EXPECT(world.relation_between("DEU", "IRN") < 0.0);
  // One at a time.
  GSG_EXPECT(!gsg::propose_resolution(world, "DEU", "IRN", ResolutionKind::Sanction).done);
}

GSG_TEST(council_condemnation_costs_standing) {
  auto world = make_world();
  give_case(world);
  (void)gsg::propose_resolution(world, "DEU", "IRN", ResolutionKind::Condemn);
  const double before = gsg::standing_of(world, "IRN");
  run_days(world, WP::k_floor_days);
  GSG_EXPECT(world.bodies().floor.empty());
  GSG_EXPECT(world.bodies().events.back().outcome == CouncilOutcome::Passed);
  GSG_EXPECT(gsg::standing_of(world, "IRN") < before);
}

GSG_TEST(council_condemns_a_country_once_a_year) {
  auto world = make_world();
  give_case(world);
  world.find_country("DEU")->government.political_capital = 10.0;
  GSG_EXPECT(gsg::propose_resolution(world, "DEU", "IRN", ResolutionKind::Condemn).done);
  run_days(world, WP::k_floor_days);
  GSG_EXPECT(world.bodies().events.back().outcome == CouncilOutcome::Passed);
  GSG_EXPECT(!gsg::proposal_blocked(world, "DEU", "IRN", ResolutionKind::Condemn).empty());
  GSG_EXPECT(gsg::proposal_blocked(world, "DEU", "IRN", ResolutionKind::Sanction).empty());
  run_days(world, WP::k_order_days);
  GSG_EXPECT(gsg::proposal_blocked(world, "DEU", "IRN", ResolutionKind::Condemn).empty());
}

GSG_TEST(council_ally_with_a_veto_stops_it) {
  auto world = make_world();
  give_case(world);
  world.set_alliance("RUS", "IRN", true);
  const auto t = gsg::forecast(world, "DEU", "IRN", ResolutionKind::Condemn);
  GSG_EXPECT(t.yes >= WP::k_votes_needed);
  GSG_EXPECT(t.veto == "RUS");
  GSG_EXPECT(!t.passes());
  (void)gsg::propose_resolution(world, "DEU", "IRN", ResolutionKind::Condemn);
  const double before = gsg::standing_of(world, "RUS");
  run_days(world, WP::k_floor_days);
  GSG_EXPECT(world.bodies().events.back().outcome == CouncilOutcome::Vetoed);
  GSG_EXPECT(world.bodies().events.back().country == "RUS");
  GSG_EXPECT(gsg::standing_of(world, "RUS") < before);
}

GSG_TEST(council_sanctions_bind_ai_countries_for_a_year) {
  auto world = make_world();
  give_case(world);
  world.set_alliance("IRQ", "IRN", true);
  world.set_sanction("ISR", "IRN", true);
  (void)gsg::propose_resolution(world, "DEU", "IRN", ResolutionKind::Sanction);
  run_days(world, WP::k_floor_days);
  GSG_EXPECT(gsg::council_order(world, ResolutionKind::Sanction, "IRN") != nullptr);
  GSG_EXPECT(world.sanctioning("USA", "IRN"));
  GSG_EXPECT(!world.sanctioning("IRQ", "IRN"));  // its ally does not
  GSG_EXPECT(!world.sanctioning("DEU", "IRN"));  // the player decides
  // Ignoring it costs standing, once.
  run_days(world, WP::k_join_days);
  const double after = gsg::standing_of(world, "DEU");
  GSG_EXPECT(after < 0.0);
  GSG_EXPECT(gsg::standing_record(world, "DEU")->deed == gsg::Deed::DefiedCouncil);
  run_days(world, 5);
  GSG_EXPECT(gsg::standing_of(world, "DEU") >= after);
  run_days(world, WP::k_order_days - WP::k_join_days - 5);
  GSG_EXPECT(!world.sanctioning("USA", "IRN"));
  GSG_EXPECT(world.sanctioning("ISR", "IRN"));  // its own, from before
  GSG_EXPECT(world.bodies().orders.empty());
}

GSG_TEST(council_player_who_joins_sanctions_keeps_its_name) {
  auto world = make_world();
  give_case(world);
  (void)gsg::propose_resolution(world, "DEU", "IRN", ResolutionKind::Sanction);
  run_days(world, WP::k_floor_days);
  world.set_sanction("DEU", "IRN", true);
  run_days(world, WP::k_join_days + 1);
  GSG_EXPECT(gsg::standing_of(world, "DEU") == 0.0);
}

GSG_TEST(council_mandate_makes_a_war_just) {
  auto world = make_world();
  GSG_EXPECT(gsg::judge_war(world, "DEU", "IRN") == gsg::Deed::AttackedUnprovoked);
  give_case(world);
  (void)gsg::propose_resolution(world, "DEU", "IRN", ResolutionKind::Authorise);
  run_days(world, WP::k_floor_days);
  GSG_EXPECT(gsg::council_order(world, ResolutionKind::Authorise, "IRN") != nullptr);
  GSG_EXPECT(gsg::judge_war(world, "DEU", "IRN") == gsg::Deed::Count);
}

GSG_TEST(council_lobbying_turns_the_closest_member) {
  auto world = make_world();
  give_case(world);
  for (const auto& s : world.bodies().seats) {
    // Close enough to IRN to hesitate, not to refuse whatever it is told.
    if (!s.permanent) world.set_relation(s.country, "IRN", 0.75);
  }
  (void)gsg::propose_resolution(world, "DEU", "IRN", ResolutionKind::Condemn);
  world.bodies().floor.front().kind = ResolutionKind::Sanction;
  const int before = gsg::count_votes(world, world.bodies().floor.front()).yes;
  const std::string who = gsg::lobby_target(world, true);
  GSG_EXPECT(!who.empty());
  const double money = world.find_country("DEU")->treasury;
  GSG_EXPECT(gsg::lobby(world, true).done);
  GSG_EXPECT(world.find_country("DEU")->treasury < money);
  GSG_EXPECT(gsg::count_votes(world, world.bodies().floor.front()).yes == before + 1);
  GSG_EXPECT(gsg::lobby_target(world, true) != who);
}

GSG_TEST(council_player_member_votes_and_vetoes) {
  auto world = make_world("USA");
  give_case(world);
  (void)gsg::propose_resolution(world, "FRA", "IRN", ResolutionKind::Condemn);
  GSG_EXPECT(gsg::count_votes(world, world.bodies().floor.front()).passes());
  GSG_EXPECT(gsg::cast_vote(world, Vote::No).done);
  GSG_EXPECT(gsg::count_votes(world, world.bodies().floor.front()).veto == "USA");
  auto outside = make_world();
  give_case(outside);
  (void)gsg::propose_resolution(outside, "FRA", "IRN", ResolutionKind::Condemn);
  GSG_EXPECT(!gsg::cast_vote(outside, Vote::No).done);
}

GSG_TEST(council_seats_rotate_by_group) {
  auto world = make_world();
  run_days(world, 365);
  auto now = seated(world);
  GSG_EXPECT(now.size() == 15);
  // Elected before the game began.
  for (const char* id : {"AUT", "PRT", "TTO", "ZWE", "KGZ", "BHR"}) {
    GSG_EXPECT(std::binary_search(now.begin(), now.end(), std::string(id)));
  }
  GSG_EXPECT(!gsg::council_seat(world, "PAK"));
  for (int year = 0; year < 6; ++year) {
    run_days(world, 365);
    now = seated(world);
    GSG_EXPECT(now.size() == 15);
    std::vector<int> groups(5, 0);
    for (const auto& m : gsg::un_members()) {
      if (!m.permanent && std::binary_search(now.begin(), now.end(), m.country)) {
        ++groups[static_cast<std::size_t>(m.group)];
      }
    }
    GSG_EXPECT(groups == (std::vector<int>{3, 2, 1, 2, 2}));
    // The player never sits without asking to.
    GSG_EXPECT(!gsg::council_seat(world, "DEU"));
  }
}

GSG_TEST(council_campaign_can_win_a_seat) {
  auto world = make_world();
  run_days(world, 366);
  gsg::record_deed(world, "DEU", gsg::Deed::KeptLoanTerms, {});
  GSG_EXPECT(gsg::start_campaign(world, "DEU").done);
  GSG_EXPECT(!gsg::start_campaign(world, "DEU").done);
  run_days(world, 365 * 3);
  // It ran in one race only, and was told how it went.
  GSG_EXPECT(world.bodies().campaigns.empty());
  const auto& events = world.bodies().events;
  GSG_EXPECT(std::count_if(events.begin(), events.end(), [](const gsg::CouncilEvent& e) {
               return e.outcome == CouncilOutcome::Elected || e.outcome == CouncilOutcome::LostRace;
             }) == 1);
}

GSG_TEST(council_brings_the_players_conduct_up) {
  auto world = make_world();
  world.set_relation("RUS", "DEU", -0.6);
  run_days(world, 60);
  GSG_EXPECT(world.bodies().floor.empty());  // no case
  give_case(world, "DEU");
  run_days(world, 30);
  GSG_EXPECT(world.bodies().floor.size() == 1);
  GSG_EXPECT(world.bodies().floor.front().target == "DEU");
  GSG_EXPECT(world.bodies().floor.front().proposer == "RUS");
  GSG_EXPECT(world.bodies().floor.front().kind == ResolutionKind::Sanction);
}

GSG_TEST(council_without_a_player_passes_nothing) {
  auto world = make_world("");
  give_case(world);
  world.set_relation("RUS", "IRN", -0.9);
  run_days(world, 400);
  GSG_EXPECT(world.bodies().events.empty());
  GSG_EXPECT(world.bodies().orders.empty());
}

GSG_TEST(imf_loan_lends_only_in_need_and_holds_to_its_terms) {
  auto world = make_world();
  GSG_EXPECT(!gsg::take_loan(world, "DEU").done);  // rich
  auto* me = world.find_country("DEU");
  me->treasury = 0.0;
  me->debt = 0.0;
  me->spending_level = 0.4;
  me->tax_rate = 0.5;
  GSG_EXPECT(gsg::take_loan(world, "DEU").done);
  GSG_EXPECT(me->treasury > 0.0);
  GSG_EXPECT(std::abs(me->debt - me->treasury) < 1e-6);
  me->treasury = 0.0;
  GSG_EXPECT(!gsg::take_loan(world, "DEU").done);  // one at a time
  run_days(world, WP::k_loan_days + 1);
  GSG_EXPECT(gsg::loan_of(world, "DEU") == nullptr);
  GSG_EXPECT(gsg::standing_of(world, "DEU") > 0.0);

  GSG_EXPECT(gsg::take_loan(world, "DEU").done);
  me->spending_level = 0.8;
  run_days(world, WP::k_loan_grace_days - 1);
  GSG_EXPECT(!gsg::loan_of(world, "DEU")->broken);
  run_days(world, 1);
  GSG_EXPECT(gsg::loan_of(world, "DEU")->broken);
  GSG_EXPECT(gsg::standing_record(world, "DEU")->deed == gsg::Deed::BrokeLoanTerms);
  me->treasury = 0.0;
  run_days(world, 1000);
  GSG_EXPECT(!gsg::take_loan(world, "DEU").done);  // the door stays shut
}

GSG_TEST(council_save_round_trip) {
  gsg::Simulation sim;
  sim.world() = make_world();
  auto& world = sim.world();
  give_case(world);
  world.set_alliance("RUS", "IRN", true);
  (void)gsg::propose_resolution(world, "DEU", "IRN", ResolutionKind::Condemn);
  world.bodies().floor.front().lobbied = {{"PAK", true}, {"SOM", false}};
  gsg::CouncilOrder order;
  order.target = "PRK";
  order.day = 3;
  order.until = 368;
  order.by = {"USA", "FRA"};
  order.defied = true;
  world.bodies().orders.push_back(order);
  world.bodies().events.push_back({2, CouncilOutcome::Vetoed, ResolutionKind::Sanction, "PRK", "RUS", 11});
  world.bodies().loans.push_back({"ARG", 1, 731, true});
  world.bodies().campaigns = {"DEU"};
  world.bodies().last_case = 7;
  const std::string text = gsg::serialize_simulation(sim);
  gsg::Simulation back;
  gsg::deserialize_simulation(back, text);
  GSG_EXPECT(back.world().bodies() == world.bodies());
  GSG_EXPECT(gsg::serialize_simulation(back) == text);

  // A save from before the council gets its starting seats.
  std::string old;
  std::size_t at = 0;
  while (at < text.size()) {
    const auto end = text.find('\n', at);
    const std::string line = text.substr(at, end - at);
    if (line.rfind("council_", 0) != 0 && line.rfind("imf_", 0) != 0) old += line + "\n";
    if (end == std::string::npos) break;
    at = end + 1;
  }
  gsg::Simulation before;
  gsg::deserialize_simulation(before, old);
  GSG_EXPECT(before.world().bodies().seats.size() == 15);
  GSG_EXPECT(before.world().bodies().floor.empty());
}
