// Ships, carrying companies across water and battles at sea (naval.hpp, D-072).
#include "gsg/sim/forces.hpp"
#include "gsg/sim/naval.hpp"
#include "gsg/sim/rules.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/sea.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/supply.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using gsg::ForcesError;
using gsg::ShipClass;

namespace {

// aaa has two islands west of a long north-south wall of land, bbb one with an
// inland region behind the port, east of it. ccc sits on the only gap.
constexpr const char* k_map_csv =
    "region_id,lat,lon,area_km2,terrain,neighbors,oil,gas,minerals,farmland,timber\n"
    "aaa_cap,0.5,0.0,20000,plains,,0,0,0,0,0\n"
    "aaa_isle,6.5,0.0,20000,plains,,0,0,0,0,0\n"
    "bbb_port,0.5,10.0,20000,plains,bbb_cap,0,0,0,0,0\n"
    "bbb_cap,0.5,11.0,20000,plains,bbb_port,0,0,0,0,0\n"
    "ccc_cap,1.5,5.0,20000,plains,,0,0,0,0,0\n";

constexpr const char* k_sea_csv =
    "point,west,0.5,2\n"
    "point,east,0.5,8\n"
    "strait,narrows,The Narrows,0.5,5.5,ccc_cap\n"
    "lane,west,narrows\n"
    "lane,narrows,east\n"
    "access,aaa,west\n"
    "access,bbb,east\n"
    "access,ccc,narrows\n";

std::string grid_text(bool gap = true) {
  std::string out = "# test\ngrid,180,360\n";
  for (int r = 0; r < 180; ++r) {
    const int lat = 89 - r;  // the row's southern edge
    // Land: the wall at 5 to 6 east, 20 south to 20 north.
    const bool wall = lat >= -20 && lat < 20 && !(gap && lat == 0);
    out += "row," + std::to_string(r) + (wall ? ",0;185;1;174\n" : ",0;360\n");
  }
  out += "port,aaa_cap,0.5,1.5\nport,aaa_isle,6.5,1.5\nport,bbb_port,0.5,8.5\n"
         "port,ccc_cap,0.5,5.5\nport,nobody,0,0\n";
  return out;
}

gsg::WorldState make_world() {
  gsg::WorldState w;
  const auto country = [](const char* id, double army) {
    gsg::CountryState c;
    c.id = id;
    c.name = id;
    c.iso2 = std::string(id).substr(0, 2);
    c.capital_region = std::string(id) + "_cap";
    c.army_strength = army;
    c.treasury = 1.0e6;
    c.external.world_weight = 1.0;
    return c;
  };
  const auto region = [](const char* id, const char* owner) {
    gsg::RegionState r;
    r.id = id;
    r.country = owner;
    r.name = id;
    r.population = 1.0e6;
    r.gdp = 1000.0;
    return r;
  };
  w.set_countries({country("aaa", 5.0), country("bbb", 0.5), country("ccc", 2.0)});
  w.set_regions({region("aaa_cap", "aaa"), region("aaa_isle", "aaa"), region("bbb_port", "bbb"),
                 region("bbb_cap", "bbb"), region("ccc_cap", "ccc")});
  auto map = gsg::parse_region_map(k_map_csv);
  map->sea = gsg::parse_sea_map(k_sea_csv, *map);
  map->grid = gsg::parse_sea_grid(grid_text(), *map);
  w.forces().set_map(map);
  w.forces().set_fleets_seeded(true);  // no starting ships unless a test asks
  w.set_player_country("aaa");
  return w;
}

std::uint32_t add_fleet(gsg::WorldState& w, const char* owner, const char* port,
                        std::vector<std::pair<ShipClass, int>> ships) {
  gsg::Fleet f;
  f.id = w.forces().next_fleet_id();
  w.forces().set_next_fleet_id(f.id + 1);
  f.owner = owner;
  f.name = std::string(owner) + " fleet";
  f.port = port;
  for (const auto& [ship, n] : ships) f.ships[static_cast<std::size_t>(ship)] = static_cast<std::uint16_t>(n);
  w.forces().fleets().push_back(f);
  return f.id;
}

std::uint32_t add_company(gsg::WorldState& w, const char* owner, const char* region, int rifles,
                          int tanks = 0) {
  gsg::UnitCounts u{};
  u[0] = static_cast<std::uint16_t>(rifles);
  u[2] = static_cast<std::uint16_t>(tanks);
  const auto r = gsg::purchase_company(w, owner, region, u);
  auto* c = w.forces().find_company(r.company);
  if (!c) throw std::runtime_error("no company");
  c->training_days = 0;
  c->experience = 0.6;
  return r.company;
}

template <class Done>
int days_until(gsg::WorldState& w, int limit, Done done) {
  for (int d = 0; d < limit; ++d) {
    if (done()) return d;
    gsg::apply_forces_day(w);
  }
  return done() ? limit : -1;
}

bool rejects(const std::string& text) {
  const auto map = gsg::parse_region_map(k_map_csv);
  try {
    (void)gsg::parse_sea_grid(text, *map);
  } catch (const std::runtime_error&) {
    return true;
  }
  return false;
}

const gsg::Company& company(const gsg::WorldState& w, std::uint32_t id) {
  const auto* c = w.forces().find_company(id);
  if (!c) throw std::runtime_error("company gone");
  return *c;
}

} // namespace

GSG_TEST(naval_grid_finds_the_way_round) {
  const auto map = gsg::parse_region_map(k_map_csv);
  const auto grid = gsg::parse_sea_grid(grid_text(), *map);
  GSG_EXPECT(grid->port_count() == 4);
  GSG_EXPECT(grid->port(map->index("bbb_cap")) == nullptr);
  GSG_EXPECT(grid->port(gsg::k_no_region) == nullptr);
  GSG_EXPECT(!grid->water(10.5, 5.5));
  const gsg::SeaSpot a{0.5, 1.5};
  const gsg::SeaSpot b{0.5, 8.5};
  const auto open = grid->route(a, b);
  GSG_EXPECT(open.found() && std::abs(open.km - 778.0) < 10.0);
  GSG_EXPECT(open.points.front() == a && open.points.back() == b);
  // The gap shut: round the end of the wall, twenty degrees off.
  const gsg::SeaSpot gap{0.5, 5.5};
  const auto round = grid->route(a, b, {&gap, 1});
  GSG_EXPECT(round.found() && round.km > 4000.0);
  for (std::size_t i = 0; i <= 200; ++i) {
    const auto at = gsg::course_at(round.points, round.km * static_cast<double>(i) / 200.0);
    GSG_EXPECT(grid->water(at.lat, at.lon));
  }
  // A port inside the strait can still be reached.
  GSG_EXPECT(grid->route(a, gap, {&gap, 1}).found());
  // Across the date line the short way.
  GSG_EXPECT(grid->route({30.5, 179.5}, {30.5, -179.5}).km < 200.0);
}

GSG_TEST(naval_grid_rejects_bad_rows) {
  GSG_EXPECT(!rejects("grid,2,4\nrow,0,0;4\n"));
  GSG_EXPECT(rejects("grid,2,5\n"));
  GSG_EXPECT(rejects("row,0,0;4\n"));
  GSG_EXPECT(rejects("grid,2,4\nrow,0,0;5\n"));
  GSG_EXPECT(rejects("grid,2,4\nrow,0,0;3\n"));
  GSG_EXPECT(rejects("grid,2,4\nrow,7,0;4\n"));
  GSG_EXPECT(rejects("grid,2,4\nrow,0,x\n"));
  GSG_EXPECT(rejects("island,2,4\n"));
}

GSG_TEST(naval_company_sails_between_its_own_islands) {
  auto w = make_world();
  const auto id = add_company(w, "aaa", "aaa_cap", 3);
  GSG_EXPECT(gsg::order_move(w, id, "aaa_isle") == ForcesError::NoShip);
  const auto fleet = add_fleet(w, "aaa", "aaa_cap", {{ShipClass::TransportBoat, 1}});
  GSG_EXPECT(gsg::sea_move_block(w, company(w, id), "aaa_isle") == ForcesError::None);
  GSG_EXPECT(gsg::order_move(w, id, "aaa_isle") == ForcesError::None);
  GSG_EXPECT(gsg::company_destination(company(w, id)) == "aaa_isle");
  const double eta = gsg::company_eta_days(w, company(w, id));
  gsg::apply_forces_day(w);
  GSG_EXPECT(company(w, id).aboard());
  GSG_EXPECT(gsg::fleet_load(w, fleet) == 3);
  GSG_EXPECT(gsg::reinforce_company(w, id, {1}).error == ForcesError::AtSea);
  GSG_EXPECT(gsg::order_hold(w, id, true) == ForcesError::AtSea);
  const int days = days_until(w, 30, [&] { return company(w, id).region == "aaa_isle"; });
  GSG_EXPECT(days >= 1 && std::abs(days + 1 - eta) <= 2.0);
  GSG_EXPECT(company(w, id).fleet == 0 && company(w, id).sea_target.empty());
  GSG_EXPECT(company(w, id).troops == 90);
  GSG_EXPECT(!w.forces().naval_events().empty() &&
             w.forces().naval_events().back().kind == gsg::NavalEvent::Kind::Landed);
}

GSG_TEST(naval_room_limits_what_a_fleet_carries) {
  auto w = make_world();
  const auto boat = add_fleet(w, "aaa", "aaa_cap", {{ShipClass::TransportBoat, 1}});  // room 6
  const auto tanks = add_company(w, "aaa", "aaa_cap", 0, 4);                          // takes 8
  const auto a = add_company(w, "aaa", "aaa_cap", 4);
  const auto b = add_company(w, "aaa", "aaa_cap", 2);
  const auto c = add_company(w, "aaa", "aaa_cap", 1);
  GSG_EXPECT(gsg::company_load(company(w, tanks)) == 8);
  GSG_EXPECT(gsg::order_move(w, tanks, "aaa_isle") == ForcesError::ShipsTooSmall);
  GSG_EXPECT(gsg::order_move(w, a, "aaa_isle") == ForcesError::None);
  GSG_EXPECT(gsg::order_move(w, b, "aaa_isle") == ForcesError::None);  // shares it: full now
  GSG_EXPECT(gsg::order_move(w, c, "aaa_isle") == ForcesError::ShipsBusy);
  GSG_EXPECT(gsg::fleet_load(w, boat) == 6);
  // One stays after all: its room is free again.
  GSG_EXPECT(gsg::order_hold(w, b, false) == ForcesError::None);
  GSG_EXPECT(gsg::fleet_load(w, boat) == 4);
  GSG_EXPECT(gsg::order_move(w, c, "aaa_isle") == ForcesError::None);
  GSG_EXPECT(days_until(w, 30, [&] {
               return company(w, a).region == "aaa_isle" && company(w, c).region == "aaa_isle";
             }) > 0);
  GSG_EXPECT(company(w, b).region == "aaa_cap");
}

GSG_TEST(naval_invasion_lands_fights_and_marches_on) {
  auto w = make_world();
  const auto fleet = add_fleet(w, "aaa", "aaa_isle", {{ShipClass::LandingCraft, 1}});
  const auto id = add_company(w, "aaa", "aaa_cap", 4, 4);
  GSG_EXPECT(gsg::order_move(w, id, "bbb_cap") == ForcesError::NoPath);  // at peace
  GSG_EXPECT(gsg::declare_war(w, "aaa", "bbb"));
  GSG_EXPECT(gsg::order_move(w, id, "bbb_cap") == ForcesError::None);
  // The fleet comes over from the other island first.
  GSG_EXPECT(w.forces().find_fleet(fleet)->to == "aaa_cap");
  GSG_EXPECT(w.forces().find_fleet(fleet)->landing == "bbb_port");
  const auto owner = [&](const char* region) {
    for (const auto& r : w.regions()) {
      if (r.id == region) return r.country;
    }
    return std::string{};
  };
  GSG_EXPECT(days_until(w, 60, [&] { return owner("bbb_port") == "aaa"; }) > 0);
  GSG_EXPECT(days_until(w, 60, [&] { return owner("bbb_cap") == "aaa"; }) >= 0);
}

GSG_TEST(naval_fleet_supplies_the_beach_and_takes_the_beaten_back) {
  auto w = make_world();
  (void)gsg::declare_war(w, "aaa", "bbb");
  const auto fleet = add_fleet(w, "aaa", "bbb_port", {{ShipClass::TransportBoat, 1}});
  const auto id = add_company(w, "aaa", "aaa_cap", 2);
  auto* c = w.forces().find_company(id);
  c->region = "bbb_port";
  GSG_EXPECT(gsg::company_supply(w, *c) == 1.0);
  w.forces().fleets().front().port = "aaa_cap";
  GSG_EXPECT(gsg::company_supply(w, *c) < 0.1);
  w.forces().fleets().front().port = "bbb_port";
  // Beaten on the beach: back aboard, and home.
  gsg::Engagement e;
  e.id = 7;
  e.region = "bbb_port";
  e.attacker = id;
  e.attacker_country = "aaa";
  e.defender_country = "bbb";
  e.garrison_troops = 100;
  c->engagement = 7;
  w.forces().engagements().push_back(e);
  gsg::EngagementOutcome lost;
  lost.winner = gsg::EngagementWinner::Defender;
  lost.attacker_killed = 5;
  GSG_EXPECT(gsg::resolve_engagement(w, 7, lost));
  GSG_EXPECT(company(w, id).aboard() && company(w, id).fleet == fleet);
  GSG_EXPECT(days_until(w, 30, [&] { return company(w, id).region == "aaa_cap" || company(w, id).region == "aaa_isle"; }) > 0);
  GSG_EXPECT(company(w, id).troops >= 55);
}

GSG_TEST(naval_supplies_ground_held_overseas) {
  auto w = make_world();
  (void)gsg::declare_war(w, "aaa", "bbb");
  for (auto& r : w.regions()) {
    if (r.id == "bbb_port") r.country = "aaa";
  }
  const auto id = add_company(w, "aaa", "bbb_port", 2);
  GSG_EXPECT(gsg::company_supply(w, company(w, id)) < 0.1);  // touches the enemy, no ships
  (void)add_fleet(w, "aaa", "aaa_cap", {{ShipClass::TransportBoat, 1}});
  GSG_EXPECT(gsg::company_supply(w, company(w, id)) == 1.0);
  // Enemy warships off the port cut it, until ours come.
  (void)add_fleet(w, "bbb", "bbb_port", {{ShipClass::PatrolBoat, 1}});
  GSG_EXPECT(gsg::company_supply(w, company(w, id)) < 0.1);
  (void)add_fleet(w, "aaa", "bbb_port", {{ShipClass::PatrolBoat, 1}});
  GSG_EXPECT(gsg::company_supply(w, company(w, id)) == 1.0);
}

GSG_TEST(naval_closed_strait_bars_ships) {
  auto w = make_world();
  (void)gsg::declare_war(w, "aaa", "bbb");
  const auto fleet = add_fleet(w, "aaa", "aaa_cap", {{ShipClass::TransportBoat, 1}});
  GSG_EXPECT(gsg::order_fleet(w, fleet, "bbb_port") == ForcesError::None);
  const double through = gsg::course_length_km(w.forces().find_fleet(fleet)->course);
  GSG_EXPECT(gsg::order_fleet(w, fleet, "aaa_cap") == ForcesError::None);
  for (auto& c : w.countries()) {
    if (c.id == "ccc") c.army_strength = 50.0;
  }
  (void)gsg::declare_war(w, "ccc", "aaa");
  GSG_EXPECT(gsg::order_fleet(w, fleet, "bbb_port") == ForcesError::None);
  GSG_EXPECT(gsg::course_length_km(w.forces().find_fleet(fleet)->course) > 3.0 * through);
}

GSG_TEST(naval_battle_sinks_ships_and_drowns_men) {
  auto w = make_world();
  (void)gsg::declare_war(w, "aaa", "bbb");
  (void)add_fleet(w, "bbb", "bbb_port", {{ShipClass::Destroyer, 3}});
  const auto fleet = add_fleet(w, "aaa", "aaa_cap", {{ShipClass::TransportBoat, 1}});
  const auto id = add_company(w, "aaa", "aaa_cap", 4);
  const double army = w.find_country("aaa")->army_strength;
  GSG_EXPECT(gsg::order_move(w, id, "bbb_port") == ForcesError::None);
  GSG_EXPECT(days_until(w, 20, [&] { return w.forces().find_company(id) == nullptr; }) > 0);
  GSG_EXPECT(w.forces().find_fleet(fleet) == nullptr);
  GSG_EXPECT(w.find_country("aaa")->army_strength < army);
  bool told = false;
  for (const auto& e : w.forces().naval_events()) {
    told = told || (e.kind == gsg::NavalEvent::Kind::Battle && e.country == "bbb" && e.other == "aaa" &&
                    e.other_count == 1 && e.count == 0 && e.drowned == 120);
  }
  GSG_EXPECT(told);

  // Warships shield the boats they sail with.
  auto s = make_world();
  (void)gsg::declare_war(s, "aaa", "bbb");
  (void)add_fleet(s, "bbb", "bbb_port", {{ShipClass::PatrolBoat, 1}});
  const auto strong = add_fleet(s, "aaa", "aaa_cap",
                                {{ShipClass::TransportBoat, 1}, {ShipClass::Frigate, 3}});
  const auto men = add_company(s, "aaa", "aaa_cap", 4);
  GSG_EXPECT(gsg::order_move(s, men, "bbb_port") == ForcesError::None);
  GSG_EXPECT(days_until(s, 30, [&] { return company(s, men).region == "bbb_port"; }) > 0);
  GSG_EXPECT(s.forces().find_fleet(strong) && gsg::ship_count(*s.forces().find_fleet(strong)) == 4);
}

GSG_TEST(naval_men_aboard_a_beaten_fleet_go_home_with_it) {
  auto w = make_world();
  (void)gsg::declare_war(w, "aaa", "bbb");
  (void)add_fleet(w, "bbb", "bbb_port", {{ShipClass::PatrolBoat, 1}});
  const auto fleet = add_fleet(w, "aaa", "aaa_cap", {{ShipClass::TransportBoat, 12}});
  const auto id = add_company(w, "aaa", "aaa_cap", 4);
  GSG_EXPECT(gsg::order_move(w, id, "bbb_port") == ForcesError::None);
  GSG_EXPECT(gsg::company_destination(company(w, id)) == "bbb_port");
  const auto beaten = [&] {
    const auto& log = w.forces().naval_events();
    return !log.empty() && log.back().kind == gsg::NavalEvent::Kind::Battle;
  };
  GSG_EXPECT(days_until(w, 30, beaten) > 0);
  GSG_EXPECT(w.forces().naval_events().back().other == "aaa");
  const auto* f = w.forces().find_fleet(fleet);
  GSG_EXPECT(f && f->at_sea() && f->to != "bbb_port" && f->landing.empty());
  GSG_EXPECT(company(w, id).aboard() && gsg::company_destination(company(w, id)) == f->to);
  GSG_EXPECT(days_until(w, 60, [&] { return !company(w, id).aboard(); }) > 0);
  GSG_EXPECT(company(w, id).region.starts_with("aaa") && company(w, id).path.empty());
}

GSG_TEST(naval_ships_are_built_in_own_ports) {
  auto w = make_world();
  GSG_EXPECT(gsg::home_port(w, "aaa") == "aaa_cap");
  GSG_EXPECT(gsg::home_port(w, "bbb") == "bbb_port");
  GSG_EXPECT(gsg::ship_block(w, "bbb", "bbb_cap", ShipClass::TransportBoat) == ForcesError::NoPort);
  GSG_EXPECT(gsg::ship_block(w, "aaa", "bbb_port", ShipClass::TransportBoat) == ForcesError::NotOwnRegion);
  GSG_EXPECT(gsg::ship_block(w, "aaa", "aaa_cap", ShipClass::AssaultShip) == ForcesError::NoShipyard);
  const double before = w.find_country("aaa")->treasury;
  const auto r = gsg::build_ship(w, "aaa", "aaa_cap", ShipClass::TransportBoat);
  GSG_EXPECT(r.error == ForcesError::None && r.cost_money > 0.0);
  GSG_EXPECT(std::abs(before - r.cost_money - w.find_country("aaa")->treasury) < 1e-6);
  GSG_EXPECT(gsg::build_ship(w, "aaa", "aaa_cap", ShipClass::PatrolBoat).error == ForcesError::None);
  GSG_EXPECT(w.forces().fleets().size() == 2 && w.forces().fleets()[0].building());
  const auto id = add_company(w, "aaa", "aaa_cap", 1);
  GSG_EXPECT(gsg::order_move(w, id, "aaa_isle") == ForcesError::NoShip);  // still on the slips
  GSG_EXPECT(days_until(w, 60, [&] {
               const auto& f = w.forces().fleets();
               return f.size() == 1 && !f[0].building() && gsg::ship_count(f[0]) == 2;
             }) > 40);
  GSG_EXPECT(w.forces().fleets()[0].name == "1st Fleet");
  gsg::apply_forces_day(w);
  GSG_EXPECT(w.forces().summary_of("aaa").ships == 2);
  // Warships part from the boats, and come back.
  std::uint32_t part = 0;
  const auto first = w.forces().fleets()[0].id;
  GSG_EXPECT(gsg::split_fleet(w, first, &part) == ForcesError::None && part != 0);
  GSG_EXPECT(gsg::fleet_room(*w.forces().find_fleet(first)) == 6);
  GSG_EXPECT(gsg::fleet_room(*w.forces().find_fleet(part)) == 0);
  GSG_EXPECT(gsg::split_fleet(w, first) == ForcesError::NothingToSplit);
  GSG_EXPECT(gsg::join_fleets(w, first) == ForcesError::None);
  GSG_EXPECT(w.forces().fleets().size() == 1 && gsg::ship_count(w.forces().fleets()[0]) == 2);
  // A port taken by the enemy takes the ship on its slips with it.
  (void)gsg::build_ship(w, "aaa", "aaa_isle", ShipClass::TransportBoat);
  for (auto& reg : w.regions()) {
    if (reg.id == "aaa_isle") reg.country = "ccc";
  }
  gsg::apply_forces_day(w);
  GSG_EXPECT(w.forces().fleets().size() == 1);
}

GSG_TEST(naval_starting_fleets_reach_old_games) {
  auto w = make_world();
  w.forces().set_fleets_seeded(false);
  (void)add_company(w, "aaa", "aaa_cap", 3);
  gsg::apply_forces_day(w);
  GSG_EXPECT(w.forces().fleets_seeded());
  GSG_EXPECT(w.forces().fleets().size() == 3);
  for (const auto& f : w.forces().fleets()) GSG_EXPECT(gsg::fleet_room(f) >= 6);
  w.forces().fleets().clear();
  gsg::apply_forces_day(w);
  GSG_EXPECT(w.forces().fleets().empty());  // only once
}

GSG_TEST(naval_state_survives_a_save) {
  gsg::SimulationConfig cfg;
  gsg::Simulation sim(cfg);
  sim.world() = make_world();
  auto& w = sim.world();
  (void)gsg::declare_war(w, "aaa", "bbb");
  (void)add_fleet(w, "aaa", "aaa_cap", {{ShipClass::LandingCraft, 1}, {ShipClass::Frigate, 1}});
  w.forces().fleets()[0].damage = 1.25;
  const auto id = add_company(w, "aaa", "aaa_cap", 3);
  GSG_EXPECT(gsg::order_move(w, id, "bbb_cap") == ForcesError::None);
  (void)gsg::build_ship(w, "aaa", "aaa_isle", ShipClass::PatrolBoat);
  gsg::apply_forces_day(w);
  gsg::apply_forces_day(w);
  GSG_EXPECT(company(w, id).aboard() && w.forces().fleets()[0].at_sea());
  const auto text = gsg::serialize_simulation(sim);
  gsg::Simulation loaded;
  gsg::deserialize_simulation(loaded, text);
  GSG_EXPECT(loaded.world().forces() == w.forces());
  loaded.world().forces().adopt_runtime(w.forces());
  gsg::apply_forces_day(w);
  gsg::apply_forces_day(loaded.world());
  GSG_EXPECT(loaded.world().forces() == w.forces());
}

GSG_TEST(naval_ai_crosses_the_sea_to_its_enemy) {
  auto w = make_world();
  w.set_player_country("ccc");
  (void)gsg::declare_war(w, "aaa", "bbb");
  (void)add_fleet(w, "aaa", "aaa_cap", {{ShipClass::LandingShip, 1}});
  for (int i = 0; i < 4; ++i) (void)add_company(w, "aaa", "aaa_cap", 6);
  bool landed = false;
  for (int d = 0; d < 120 && !landed; ++d) {
    gsg::apply_forces_day(w);
    for (const auto& e : w.forces().naval_events()) {
      landed = landed || (e.kind == gsg::NavalEvent::Kind::Landed && e.country == "aaa");
    }
  }
  GSG_EXPECT(landed);
}

// The real world: every country with a coast can sail, the Bahamas anywhere,
// and closed canals really are closed.
GSG_TEST(naval_shipped_grid_holds_water) {
  const char* env = std::getenv("GSG_DATA_ROOT");
  if (!env) return;
  const auto dir = fs::path(env) / "world" / "roster";
  if (!fs::exists(dir / "sea_grid.txt")) return;
  const auto map = gsg::load_region_map((dir / "region_geo.csv").string());
  GSG_EXPECT(map->grid != nullptr && map->grid->port_count() > 1300);
  const auto port = [&](const char* region) {
    const auto* p = map->grid->port(map->index(region));
    if (!p) throw std::runtime_error(std::string("no port: ") + region);
    return *p;
  };
  const auto t0 = std::chrono::steady_clock::now();
  const auto nassau = port("BHS_new_providence");
  const auto check = [&](const char* to, double least, double most) {
    const auto way = map->grid->route(nassau, port(to));
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::cout << "    Nassau to " << to << ": " << std::lround(way.km) << " km in "
              << way.points.size() << " points (" << std::lround(ms) << " ms so far)\n";
    GSG_EXPECT(way.found() && way.km > least && way.km < most);
  };
  check("BHS_inagua", 500.0, 900.0);
  check("JAM_saint_andrew", 800.0, 1800.0);
  check("PAN_colon_province", 1500.0, 3000.0);
  const auto canal = [&](const char* strait) {
    for (const auto& s : map->sea->straits) {
      if (map->sea->points[s.point].id == strait) {
        return gsg::SeaSpot{map->sea->points[s.point].lat, map->sea->points[s.point].lon};
      }
    }
    throw std::runtime_error("no strait");
  };
  const auto longer = [&](gsg::SeaSpot a, gsg::SeaSpot b, const char* strait) {
    const auto shut = canal(strait);
    const auto open = map->grid->route(a, b);
    const auto round = map->grid->route(a, b, {&shut, 1});
    std::cout << "    " << strait << ": " << std::lround(open.km) << " km open, "
              << (round.found() ? std::to_string(std::lround(round.km)) : std::string("no way")) << " shut\n";
    return round.found() ? round.km / open.km : 1.0e9;
  };
  GSG_EXPECT(longer({9.8, -79.9}, {7.5, -79.5}, "panama") > 20.0);
  GSG_EXPECT(longer({32.5, 32.5}, {27.0, 34.5}, "suez") > 10.0);
  GSG_EXPECT(longer({38.0, 25.3}, {43.4, 34.0}, "turkish_straits") > 1.0e6);
  GSG_EXPECT(longer({36.1, -3.0}, {36.0, -7.5}, "gibraltar") > 20.0);
}
