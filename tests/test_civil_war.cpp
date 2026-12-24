// Civil war (D-056): causes, towns, rebel attacks, support and secession.
#include "gsg/sim/civil_war.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace {

using gsg::CivilWarParams;
using gsg::UnrestCause;
using gsg::UprisingEventKind;

constexpr const char* k_map_csv =
    "region_id,lat,lon,area_km2,terrain,neighbors,oil,gas,minerals,farmland,timber\n"
    "aaa_cap,10.0,10.0,20000,plains,aaa_2,0,0,0,0,0\n"
    "aaa_2,10.0,10.5,20000,plains,aaa_cap;aaa_3,0,0,0,0,0\n"
    "aaa_3,10.0,11.0,20000,plains,aaa_2,0,0,0,0,0\n";
constexpr const char* k_towns_csv =
    "# towns\n"
    "region_id,name,lat,lon\n"
    "aaa_2,Bigton,10.0,10.5\n"
    "aaa_2,Midham,10.1,10.4\n"
    "aaa_2,Leaford,10.2,10.6\n"
    "aaa_2,Farwick,9.9,10.6\n"
    "aaa_3,Loneville,10.0,11.0\n"
    "nowhere,Ghost,0,0\n";

gsg::WorldState make_world() {
  gsg::WorldState world;
  gsg::CountryState c;
  c.id = "aaa";
  c.name = "Aland";
  c.iso2 = "AA";
  c.capital_region = "aaa_cap";
  c.treasury = 1.0e6;
  c.army_strength = 12.0;
  c.readiness = 0.6;
  world.set_countries({c});
  auto region = [](const char* id, const char* name) {
    gsg::RegionState r;
    r.id = id;
    r.country = "aaa";
    r.name = name;
    r.population = 1.0e6;
    r.infrastructure = 0.5;
    return r;
  };
  world.set_regions({region("aaa_cap", "Capital"), region("aaa_2", "Two"), region("aaa_3", "Three")});
  auto map = gsg::parse_region_map(k_map_csv);
  gsg::add_region_towns(*map, k_towns_csv);
  world.forces().set_map(map);
  world.set_player_country("aaa");
  return world;
}

gsg::RegionState& region(gsg::WorldState& w, const char* id) {
  for (auto& r : w.regions()) {
    if (r.id == id) return r;
  }
  std::abort();
}

/// One day of revolt with nothing else in the economy moving: the causes of
/// the day are what the test put there.
void revolt_day(gsg::WorldState& w) {
  w.apply_rebellion_day();
  gsg::apply_civil_war_day(w);
  gsg::apply_forces_day(w);
}

/// aaa_2 rises today over unemployment (with some tax anger).
void rise(gsg::WorldState& w) {
  auto& r = region(w, "aaa_2");
  r.unrest = 0.9;
  r.high_unrest_days = gsg::EconomyParams::k_rebellion_days_required - 1;
  r.unrest_causes[static_cast<std::size_t>(UnrestCause::Unemployment)] = 0.003;
  r.unrest_causes[static_cast<std::size_t>(UnrestCause::Tax)] = 0.001;
  revolt_day(w);
}

std::uint32_t station(gsg::WorldState& w, const char* where) {
  gsg::UnitCounts u{};
  u[static_cast<std::size_t>(gsg::UnitKind::Rifle)] = 4;
  const auto id = gsg::purchase_company(w, "aaa", "aaa_cap", u).company;
  GSG_EXPECT(id != 0);
  auto* c = w.forces().find_company(id);
  c->training_days = 0;
  c->region = where;
  return id;
}

gsg::EngagementOutcome win_for(gsg::EngagementWinner who) {
  gsg::EngagementOutcome o;
  o.winner = who;
  o.territory_secured01 = who == gsg::EngagementWinner::Attacker ? 1.0 : 0.0;
  return o;
}

std::size_t count_events(const gsg::WorldState& w, UprisingEventKind kind) {
  const auto& ev = w.forces().uprising_events();
  return static_cast<std::size_t>(
      std::count_if(ev.begin(), ev.end(), [&](const auto& e) { return e.kind == kind; }));
}

} // namespace

GSG_TEST(civil_war_places_are_real_towns_filled_up_with_districts) {
  auto w = make_world();
  const auto& map = *w.forces().map();
  const auto towns = gsg::uprising_places(*map.find("aaa_2"), "Two");
  GSG_EXPECT(towns.size() == 4);
  GSG_EXPECT(towns.front().name == "Bigton");
  const auto lone = gsg::uprising_places(*map.find("aaa_3"), "Three");
  GSG_EXPECT(lone.size() == CivilWarParams::k_min_places);
  GSG_EXPECT(lone[0].name == "Loneville");
  GSG_EXPECT(lone[1].name == "Loneville rail yards");
  // No towns on record: districts of the region itself.
  const auto none = gsg::uprising_places(*map.find("aaa_cap"), "Capital");
  GSG_EXPECT(none.size() == CivilWarParams::k_min_places);
  GSG_EXPECT(none[0].name == "Capital centre");
}

GSG_TEST(civil_war_remembers_what_drove_people_to_it) {
  auto w = make_world();
  rise(w);
  GSG_EXPECT(region(w, "aaa_2").rebelling);
  const auto why = gsg::region_grievances(region(w, "aaa_2"));
  GSG_EXPECT(why.size() == 2);
  GSG_EXPECT(why[0].cause == UnrestCause::Unemployment);
  GSG_EXPECT(std::abs(why[0].share01 - 0.75) < 1e-9);
  GSG_EXPECT(why[0].still_growing);
  const auto& ev = w.forces().uprising_events();
  GSG_EXPECT(ev.size() == 1);
  GSG_EXPECT(ev.front().kind == UprisingEventKind::Rose);
  GSG_EXPECT(ev.front().cause == static_cast<std::uint8_t>(UnrestCause::Unemployment));
  // Calm regions keep no ledger.
  GSG_EXPECT(gsg::region_grievances(region(w, "aaa_cap")).empty());
}

GSG_TEST(civil_war_rebels_hold_the_outer_half_and_then_take_undefended_towns) {
  auto w = make_world();
  rise(w);
  const auto* u = gsg::find_uprising(w.forces(), "aaa_2");
  GSG_EXPECT(u != nullptr);
  GSG_EXPECT(!u->places[0].rebels && !u->places[1].rebels);
  GSG_EXPECT(u->places[2].rebels && u->places[3].rebels);
  // Insurgents hold what they have; nothing changes hands before the civil
  // war stage.
  while (region(w, "aaa_2").rebelling_days < gsg::EconomyParams::k_civil_war_rebelling_days) {
    GSG_EXPECT(gsg::find_uprising(w.forces(), "aaa_2")->rebel_places() == 2);
    revolt_day(w);
  }
  GSG_EXPECT(gsg::find_uprising(w.forces(), "aaa_2")->rebel_places() == 3);
  for (std::uint64_t d = 0; d < CivilWarParams::k_attack_period_days; ++d) revolt_day(w);
  GSG_EXPECT(gsg::find_uprising(w.forces(), "aaa_2")->rebel_places() == 4);
  // Nobody ever fought them: the region leaves on the usual day.
  while (region(w, "aaa_2").rebelling) revolt_day(w);
  GSG_EXPECT(region(w, "aaa_2").country != "aaa");
  GSG_EXPECT(gsg::find_uprising(w.forces(), "aaa_2") == nullptr);
  GSG_EXPECT(count_events(w, UprisingEventKind::Seceded) == 1);
}

GSG_TEST(civil_war_no_secession_while_the_government_holds_a_town) {
  auto w = make_world();
  rise(w);
  region(w, "aaa_2").rebelling_days = gsg::EconomyParams::k_secession_rebelling_days_required;
  w.apply_rebellion_day();
  GSG_EXPECT(region(w, "aaa_2").country == "aaa");
  for (auto& p : gsg::find_uprising(w.forces(), "aaa_2")->places) p.rebels = true;
  w.apply_rebellion_day();
  GSG_EXPECT(region(w, "aaa_2").country != "aaa");
}

GSG_TEST(civil_war_is_fought_town_by_town_until_the_last_one_falls) {
  auto w = make_world();
  rise(w);
  w.forces().set_auto_resolve_player(false);
  w.forces().find_company(station(w, "aaa_2"))->troops = 200;  // enough that the rebels wait
  int battles = 0;
  std::string first;
  std::uint64_t last_day = 0;
  for (int d = 0; d < 30 && region(w, "aaa_2").rebelling; ++d) {
    revolt_day(w);
    if (w.forces().engagements().empty()) continue;
    const auto e = w.forces().engagements().front();
    GSG_EXPECT(e.rebels && e.awaiting_player);
    const auto in = gsg::engagement_input(w, e);
    GSG_EXPECT(in.place == e.place);
    GSG_EXPECT(in.terrain == gsg::Terrain::Urban);
    if (battles++ == 0) {
      first = e.place;
    } else {
      // Both sides regroup between battles.
      GSG_EXPECT(e.day_started >= last_day + CivilWarParams::k_regroup_days);
    }
    last_day = e.day_started;
    GSG_EXPECT(gsg::resolve_engagement(w, e.id, win_for(gsg::EngagementWinner::Attacker)));
    region(w, "aaa_2").unrest = 0.9;  // support alone would not have ended it
  }
  GSG_EXPECT(battles == 2);
  GSG_EXPECT(first == "Farwick");
  const auto& r = region(w, "aaa_2");
  GSG_EXPECT(!r.rebelling);
  GSG_EXPECT(r.country == "aaa");
  GSG_EXPECT(r.unrest < gsg::EconomyParams::k_rebellion_end_unrest);
  GSG_EXPECT(r.rebel_strength == 0.0);
  GSG_EXPECT(count_events(w, UprisingEventKind::PlaceTaken) == 2);
  GSG_EXPECT(count_events(w, UprisingEventKind::PutDown) == 1);
}

GSG_TEST(civil_war_rebels_attack_a_company_that_defends) {
  auto w = make_world();
  rise(w);
  w.forces().set_auto_resolve_player(false);
  const auto id = station(w, "aaa_2");
  w.forces().find_company(id)->order = gsg::CompanyOrder::Defend;
  // Told to defend, it starts nothing during the insurgency.
  while (region(w, "aaa_2").rebelling_days < gsg::EconomyParams::k_civil_war_rebelling_days - 1) {
    w.forces().find_company(id)->troops = 400;  // enough that the rebels wait
    revolt_day(w);
    GSG_EXPECT(w.forces().engagements().empty());
  }
  revolt_day(w);
  GSG_EXPECT(w.forces().engagements().size() == 1);
  const auto e = w.forces().engagements().front();
  GSG_EXPECT(e.rebels && e.attacker == 0 && e.defender == id);
  GSG_EXPECT(e.defender_country == "aaa" && e.awaiting_player);
  GSG_EXPECT(e.place == "Bigton");  // the main town is the prize
  const auto in = gsg::engagement_input(w, e);
  GSG_EXPECT(in.attacker.name == "Two rebels");
  GSG_EXPECT(in.attacker.troops > 0);
  GSG_EXPECT(in.attacker.quality01 == CivilWarParams::k_organised_quality);
  GSG_EXPECT(!in.player_is_attacker && in.player_involved);

  auto lost = w;
  GSG_EXPECT(gsg::resolve_engagement(lost, e.id, win_for(gsg::EngagementWinner::Attacker)));
  GSG_EXPECT(gsg::find_uprising(lost.forces(), "aaa_2")->places[0].rebels);
  GSG_EXPECT(lost.forces().find_company(id)->region != "aaa_2");
  GSG_EXPECT(lost.forces().recent_reports().back().attacker_name == "Two rebels");

  const double before = region(w, "aaa_2").unrest;
  GSG_EXPECT(gsg::resolve_engagement(w, e.id, win_for(gsg::EngagementWinner::Defender)));
  GSG_EXPECT(!gsg::find_uprising(w.forces(), "aaa_2")->places[0].rebels);
  GSG_EXPECT(w.forces().find_company(id)->region == "aaa_2");
  GSG_EXPECT(region(w, "aaa_2").unrest < before);
}

GSG_TEST(civil_war_rebels_come_for_a_company_they_outnumber) {
  auto w = make_world();
  rise(w);
  w.forces().set_auto_resolve_player(false);
  const auto id = station(w, "aaa_2");
  w.forces().find_company(id)->troops = 10;
  revolt_day(w);
  GSG_EXPECT(w.forces().engagements().size() == 1);
  GSG_EXPECT(w.forces().engagements().front().attacker == 0);
  GSG_EXPECT(w.forces().engagements().front().place == "Bigton");
}

GSG_TEST(civil_war_rebel_numbers_follow_anger_and_losses) {
  auto w = make_world();
  rise(w);
  auto& r = region(w, "aaa_2");
  const int angry = gsg::rebel_troops(w.forces(), r);
  r.unrest = 0.6;
  const int calmer = gsg::rebel_troops(w.forces(), r);
  GSG_EXPECT(calmer < angry);
  // Beaten men are gone from the next fight, then others take their place
  // while the cause persists.
  gsg::begin_regroup(w.forces(), "aaa_2", 20);
  const int beaten = gsg::rebel_troops(w.forces(), r);
  GSG_EXPECT(calmer - beaten >= 19 && calmer - beaten <= 21);
  r.unrest = 0.9;
  const double fallen = gsg::find_uprising(w.forces(), "aaa_2")->fallen;
  auto fixed = w;
  region(fixed, "aaa_2").unrest_causes = {};
  revolt_day(w);
  revolt_day(fixed);
  GSG_EXPECT(gsg::find_uprising(w.forces(), "aaa_2")->fallen < fallen);
  GSG_EXPECT(gsg::find_uprising(fixed.forces(), "aaa_2")->fallen == fallen);
}

GSG_TEST(civil_war_an_uprising_left_alone_digs_in) {
  auto w = make_world();
  rise(w);
  auto& r = region(w, "aaa_2");
  const int early = gsg::rebel_troops(w.forces(), r);
  const int trucks = gsg::rebel_vehicles(r);
  const double quality = gsg::rebel_quality(r);
  r.rebelling_days = gsg::EconomyParams::k_civil_war_rebelling_days;
  GSG_EXPECT(gsg::rebel_troops(w.forces(), r) > early);
  GSG_EXPECT(gsg::rebel_vehicles(r) >= trucks);
  GSG_EXPECT(gsg::rebel_quality(r) > quality);
}

GSG_TEST(civil_war_support_drains_once_the_cause_is_fixed) {
  auto w = make_world();
  rise(w);
  auto fixed = w;
  auto& causes = region(fixed, "aaa_2").unrest_causes;
  causes[static_cast<std::size_t>(UnrestCause::Unemployment)] = 0.0;
  causes[static_cast<std::size_t>(UnrestCause::Tax)] = 0.0;
  for (int d = 0; d < 20; ++d) {
    revolt_day(w);
    revolt_day(fixed);
  }
  // Still hurting: more people join. Fixed: the uprising loses its reason.
  GSG_EXPECT(region(w, "aaa_2").rebel_strength > region(fixed, "aaa_2").rebel_strength);
  GSG_EXPECT(region(fixed, "aaa_2").unrest < region(w, "aaa_2").unrest - 0.1);
}

GSG_TEST(civil_war_starts_where_people_are_worst_off) {
  auto world = make_world();
  gsg::NationalAverage average;
  average.gdp = 100.0;
  average.unemployment = 0.06;
  auto better = region(world, "aaa_2");
  better.gdp = 140.0;
  better.unemployment = 0.03;
  auto worse = better;
  worse.gdp = 50.0;
  worse.unemployment = 0.15;
  const double low = gsg::region_hardship(better, average);
  const double high = gsg::region_hardship(worse, average);
  GSG_EXPECT(low < high);
  GSG_EXPECT(low >= CivilWarParams::k_hardship_min);
  GSG_EXPECT(high <= CivilWarParams::k_hardship_max);
  better.war_damage = 0.4;
  GSG_EXPECT(gsg::region_hardship(better, average) > low);
}

GSG_TEST(civil_war_a_beaten_company_does_not_fall_back_into_another_revolt) {
  auto w = make_world();
  rise(w);
  w.forces().set_auto_resolve_player(false);
  const auto id = station(w, "aaa_2");
  revolt_day(w);
  GSG_EXPECT(w.forces().engagements().size() == 1);
  const auto e = w.forces().engagements().front();
  const auto beaten = win_for(e.attacker != 0 ? gsg::EngagementWinner::Defender
                                              : gsg::EngagementWinner::Attacker);
  // The capital, first on the map, has risen too: it goes to the calm region.
  region(w, "aaa_cap").rebelling = true;
  auto calm = w;
  GSG_EXPECT(gsg::resolve_engagement(calm, e.id, beaten));
  GSG_EXPECT(calm.forces().find_company(id)->region == "aaa_3");
  // Nowhere is calm: it stays, and does not surrender.
  region(w, "aaa_3").rebelling = true;
  GSG_EXPECT(gsg::resolve_engagement(w, e.id, beaten));
  GSG_EXPECT(w.forces().find_company(id) != nullptr);
  GSG_EXPECT(w.forces().find_company(id)->region == "aaa_2");
  GSG_EXPECT(w.forces().find_company(id)->troops > 0);
}

GSG_TEST(civil_war_locals_rise_even_when_the_army_is_spent) {
  auto w = make_world();
  w.countries()[0].army_strength = 0.0;
  rise(w);
  auto& r = region(w, "aaa_2");
  GSG_EXPECT(r.rebel_strength == 0.0);
  GSG_EXPECT(gsg::rebel_troops(w.forces(), r) > 20);
  // A company still has to win the towns, one by one.
  (void)station(w, "aaa_2");
  revolt_day(w);
  GSG_EXPECT(r.rebelling);
  GSG_EXPECT(gsg::find_uprising(w.forces(), "aaa_2")->rebel_places() >= 1);
  // Once they have all fallen nobody is left, and it walks back in.
  gsg::find_uprising(w.forces(), "aaa_2")->fallen = 1.0e6;
  GSG_EXPECT(gsg::rebel_troops(w.forces(), r) == 0);
}

GSG_TEST(civil_war_the_strongest_company_does_the_fighting) {
  auto w = make_world();
  rise(w);
  w.forces().set_auto_resolve_player(false);
  const auto worn = station(w, "aaa_2");
  const auto strong = station(w, "aaa_2");
  // Each is outnumbered, but together they are not, so the rebels wait.
  const int rebels = gsg::rebel_troops(w.forces(), region(w, "aaa_2"));
  w.forces().find_company(worn)->troops = rebels / 2;
  w.forces().find_company(strong)->troops = rebels * 9 / 10;
  auto both = w;
  revolt_day(both);
  GSG_EXPECT(both.forces().engagements().size() == 1);
  GSG_EXPECT(both.forces().engagements().front().attacker == strong);
  // One told to defend, or still training, does not go on the attack.
  w.forces().find_company(strong)->order = gsg::CompanyOrder::Defend;
  w.forces().find_company(worn)->training_days = 5;
  revolt_day(w);
  GSG_EXPECT(w.forces().engagements().empty());
}

GSG_TEST(civil_war_losing_every_region_is_a_defeat_and_says_so) {
  auto w = make_world();
  auto& c = w.countries()[0];
  c.government.political_capital = 40.0;
  for (auto& r : w.regions()) {
    r.unrest = 0.9;
    r.high_unrest_days = gsg::EconomyParams::k_rebellion_days_required - 1;
  }
  revolt_day(w);
  GSG_EXPECT(w.forces().uprisings().size() == 3);
  for (auto& u : w.forces().uprisings()) {
    for (auto& p : u.places) p.rebels = true;
  }
  for (auto& r : w.regions()) {
    r.rebelling_days = gsg::EconomyParams::k_secession_rebelling_days_required;
  }
  revolt_day(w);
  GSG_EXPECT(w.country_count() == 1);
  GSG_EXPECT(w.forces().uprisings().empty());
  GSG_EXPECT(count_events(w, UprisingEventKind::Overthrown) == 1);
  GSG_EXPECT(count_events(w, UprisingEventKind::Faded) == 0);
  GSG_EXPECT(w.countries()[0].government.political_capital == 0.0);
  GSG_EXPECT(w.countries()[0].politics.opposition_days > 0);
}

GSG_TEST(civil_war_survives_save_and_load) {
  auto w = make_world();
  rise(w);
  w.forces().set_auto_resolve_player(false);
  (void)station(w, "aaa_2");
  revolt_day(w);
  GSG_EXPECT(w.forces().engagements().size() == 1);
  gsg::Simulation sim{};
  sim.replace_state(sim.clock(), sim.rng(), w);
  const std::string text = gsg::serialize_simulation(sim);
  gsg::Simulation loaded{};
  gsg::deserialize_simulation(loaded, text);
  GSG_EXPECT(loaded.world().forces().uprisings() == w.forces().uprisings());
  GSG_EXPECT(loaded.world().forces().uprising_events() == w.forces().uprising_events());
  GSG_EXPECT(loaded.world().forces().engagements() == w.forces().engagements());
  GSG_EXPECT(loaded.world().regions()[1].grievances == region(w, "aaa_2").grievances);
}

GSG_TEST(civil_war_peaceful_worlds_save_nothing_new) {
  auto w = make_world();
  gsg::Simulation sim{};
  sim.replace_state(sim.clock(), sim.rng(), w);
  const std::string text = gsg::serialize_simulation(sim);
  GSG_EXPECT(text.find("uprising") == std::string::npos);
  GSG_EXPECT(text.find("grievances") == std::string::npos);
}

GSG_TEST(civil_war_shipped_towns_belong_to_known_regions) {
  const char* root = std::getenv("GSG_DATA_ROOT");
  const std::string dir = std::string(root != nullptr ? root : "data") + "/world/roster";
  const auto map = gsg::load_region_map(dir + "/region_geo.csv");
  std::size_t with_towns = 0;
  for (const auto& g : map->regions) {
    with_towns += g.towns.empty() ? 0 : 1;
    GSG_EXPECT(g.towns.size() <= CivilWarParams::k_max_places);
    const auto places = gsg::uprising_places(g, g.id);
    GSG_EXPECT(places.size() >= CivilWarParams::k_min_places);
    for (const auto& p : places) {
      // The save format separates places with these.
      GSG_EXPECT(p.name.find_first_of("|;=\n") == std::string::npos);
      GSG_EXPECT(std::abs(p.lat) <= 90.0 && std::abs(p.lon) <= 181.0);
    }
  }
  GSG_EXPECT(with_towns > 2000);
}
