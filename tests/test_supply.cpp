// Fix log item 17: HQ, supply depots, the supply trace and what supply does
// to a company (healing, refit with Materials, morale, attrition).
#include "gsg/sim/forces.hpp"
#include "gsg/sim/supply.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <string>

namespace {

// A line of regions along the equator, 2 degrees (about 222 km) apart:
// aaa_cap - aaa_1 | bbb_1 - bbb_2 - bbb_3 - bbb_cap
constexpr const char* k_line_csv =
    "region_id,lat,lon,area_km2,terrain,neighbors,oil,gas,minerals,farmland,timber\n"
    "aaa_cap,0.0,0.0,20000,plains,aaa_1,0,0,0,0,0\n"
    "aaa_1,0.0,2.0,20000,plains,aaa_cap;bbb_1,0,0,0,0,0\n"
    "bbb_1,0.0,4.0,20000,plains,aaa_1;bbb_2,0,0,0,0,0\n"
    "bbb_2,0.0,6.0,20000,plains,bbb_1;bbb_3,0,0,0,0,0\n"
    "bbb_3,0.0,8.0,20000,plains,bbb_2;bbb_cap,0,0,0,0,0\n"
    "bbb_cap,0.0,10.0,20000,plains,bbb_3,0,0,0,0,0\n";

gsg::WorldState make_line() {
  gsg::WorldState world;
  auto country = [](const char* id, const char* cap) {
    gsg::CountryState c;
    c.id = id;
    c.name = id;
    c.iso2 = std::string(id).substr(0, 2);
    c.capital_region = cap;
    c.treasury = 100.0;
    c.army_strength = 2.0;
    c.readiness = 0.6;
    return c;
  };
  auto region = [](const char* id, const char* owner) {
    gsg::RegionState r;
    r.id = id;
    r.country = owner;
    r.name = id;
    r.population = 1.0e6;
    r.infrastructure = 0.5;
    return r;
  };
  world.set_countries({country("aaa", "aaa_cap"), country("bbb", "bbb_cap")});
  world.set_regions({region("aaa_cap", "aaa"), region("aaa_1", "aaa"), region("bbb_1", "bbb"),
                     region("bbb_2", "bbb"), region("bbb_3", "bbb"), region("bbb_cap", "bbb")});
  world.forces().set_map(gsg::parse_region_map(k_line_csv));
  world.set_player_country("aaa");
  return world;
}

gsg::RegionState* region(gsg::WorldState& w, const char* id) {
  for (auto& r : w.regions()) {
    if (r.id == id) return &r;
  }
  return nullptr;
}

double supply(const gsg::WorldState& w, const char* country, const char* where) {
  return gsg::trace_supply(w, country).at(*w.forces().map(), where);
}

gsg::Company& add_company(gsg::WorldState& w, const char* owner, const char* where) {
  gsg::UnitCounts u{};
  u[static_cast<std::size_t>(gsg::UnitKind::Rifle)] = 2;
  u[static_cast<std::size_t>(gsg::UnitKind::Tank)] = 2;
  const auto r = gsg::purchase_company(w, owner, owner == std::string("aaa") ? "aaa_cap" : "bbb_cap", u);
  GSG_EXPECT(r.error == gsg::ForcesError::None);
  auto* c = w.forces().find_company(r.company);
  c->training_days = 0;
  c->region = where;
  return *c;
}

} // namespace

GSG_TEST(supply_runs_through_held_ground_and_fades_past_it) {
  auto w = make_line();
  // Held and connected to the capital: full supply.
  GSG_EXPECT(supply(w, "aaa", "aaa_cap") == 1.0);
  GSG_EXPECT(supply(w, "aaa", "aaa_1") == 1.0);
  // Into enemy ground: reach 300 km · (0.5 + 0.5) from aaa_1, 222 km
  // travelled, 78 left of a 200 km fade.
  const double one = supply(w, "aaa", "bbb_1");
  GSG_EXPECT(one > 0.3 && one < 0.5);
  GSG_EXPECT(supply(w, "aaa", "bbb_2") == 0.0);
  // Better roads carry it further.
  region(w, "aaa_1")->infrastructure = 1.0;
  GSG_EXPECT(supply(w, "aaa", "bbb_1") == 1.0);
}

GSG_TEST(supply_depot_extends_reach_and_feeds_a_cut_off_pocket) {
  auto w = make_line();
  const double before = supply(w, "aaa", "bbb_2");
  w.find_country("aaa")->treasury = 1.0e9;
  const auto r = gsg::build_depot(w, "aaa", "aaa_1");
  GSG_EXPECT(r.error == gsg::ForcesError::None);
  GSG_EXPECT(r.cost_money > 0.0);
  GSG_EXPECT(w.forces().has_depot("aaa_1"));
  // 800 km reach from the depot: bbb_2 (444 km) in full, bbb_3 (666 km)
  // partly.
  GSG_EXPECT(before == 0.0);
  GSG_EXPECT(supply(w, "aaa", "bbb_2") == 1.0);
  const double three = supply(w, "aaa", "bbb_3");
  GSG_EXPECT(three > 0.5 && three < 0.8);

  // The capital falls: the depot keeps aaa_1 supplied, and without it the
  // government runs the war from its most populous region left.
  region(w, "aaa_cap")->country = "bbb";
  GSG_EXPECT(supply(w, "aaa", "aaa_1") == 1.0);
  w.forces().depots().clear();
  GSG_EXPECT(supply(w, "aaa", "aaa_1") == 1.0);
  GSG_EXPECT(gsg::trace_supply(w, "aaa").has_source);
}

GSG_TEST(supply_pocket_cut_off_from_the_capital_at_war) {
  auto w = make_line();
  // aaa holds bbb_2 deep inside bbb's ground, at war: no route home.
  region(w, "bbb_2")->country = "aaa";
  w.set_war("aaa", "bbb", true);
  GSG_EXPECT(supply(w, "aaa", "bbb_2") == 0.0);
  // A depot in the pocket supplies it again.
  w.find_country("aaa")->treasury = 1.0e9;
  GSG_EXPECT(gsg::build_depot(w, "aaa", "bbb_2").error == gsg::ForcesError::None);
  GSG_EXPECT(supply(w, "aaa", "bbb_2") == 1.0);
}

GSG_TEST(supply_reaches_islands_by_sea_but_not_a_pocket_at_the_front) {
  auto w = make_line();
  // bbb_2 held by aaa with no overland route home: an exclave.
  region(w, "bbb_2")->country = "aaa";
  GSG_EXPECT(supply(w, "aaa", "bbb_2") == 1.0); // at peace: by sea
  w.set_war("aaa", "bbb", true);
  GSG_EXPECT(supply(w, "aaa", "bbb_2") == 0.0); // surrounded at war: cut off
}

GSG_TEST(supply_rebellion_cuts_the_network) {
  auto w = make_line();
  w.set_war("aaa", "bbb", true);
  region(w, "aaa_1")->rebelling = true;
  // Supply can't pass the rebelling region: bbb_1 is out of reach.
  GSG_EXPECT(supply(w, "aaa", "aaa_cap") == 1.0);
  GSG_EXPECT(supply(w, "aaa", "aaa_1") > 0.0); // next to the network
  GSG_EXPECT(supply(w, "aaa", "bbb_1") == 0.0);
}

GSG_TEST(supply_depot_refusals_and_upkeep) {
  auto w = make_line();
  w.find_country("aaa")->treasury = 0.0;
  GSG_EXPECT(gsg::build_depot(w, "aaa", "aaa_1").error == gsg::ForcesError::NotEnoughMoney);
  w.find_country("aaa")->treasury = 1.0e9;
  GSG_EXPECT(gsg::build_depot(w, "aaa", "bbb_1").error == gsg::ForcesError::NotOwnRegion);
  GSG_EXPECT(gsg::build_depot(w, "aaa", "nowhere").error == gsg::ForcesError::UnknownRegion);
  GSG_EXPECT(gsg::build_depot(w, "aaa", "aaa_1").error == gsg::ForcesError::None);
  GSG_EXPECT(gsg::build_depot(w, "aaa", "aaa_1").error == gsg::ForcesError::DepotExists);
  GSG_EXPECT(gsg::depots_held(w, "aaa") == 1);
  // A captured depot serves its new holder.
  region(w, "aaa_1")->country = "bbb";
  GSG_EXPECT(gsg::depots_held(w, "aaa") == 0);
  GSG_EXPECT(gsg::depots_held(w, "bbb") == 1);
  // Its holder pays the upkeep.
  const double t = w.find_country("bbb")->treasury;
  gsg::apply_forces_day(w);
  GSG_EXPECT(w.find_country("bbb")->treasury < t);
}

GSG_TEST(supply_cut_off_company_loses_morale_and_men_and_cannot_heal) {
  auto w = make_line();
  w.set_war("aaa", "bbb", true);
  region(w, "bbb_2")->country = "aaa"; // a pocket at the front
  w.find_country("bbb")->treasury = 0.0; // bbb raises nobody to attack it
  auto& c = add_company(w, "aaa", "bbb_2");
  const std::uint32_t id = c.id;
  c.wounded = 20;
  c.troops -= 20;
  c.morale = 0.7;
  const int troops = c.troops;
  for (int i = 0; i < 120; ++i) gsg::apply_forces_day(w);
  const auto* after = w.forces().find_company(id);
  GSG_EXPECT(after != nullptr);
  if (!after) return;
  GSG_EXPECT(after->troops < troops); // attrition, and no wounded came back
  GSG_EXPECT(after->wounded > 0);
  GSG_EXPECT(after->morale < 0.5);    // resting toward 0.7 · 0.4
}

GSG_TEST(supply_refit_rebuilds_vehicles_from_materials_in_the_rear) {
  auto w = make_line();
  auto& c = add_company(w, "aaa", "aaa_cap");
  const std::uint32_t id = c.id;
  const int full = c.full_vehicles();
  GSG_EXPECT(full >= 4);
  c.vehicles = full - 3;
  double stock = 0.0;
  for (const auto& r : w.regions()) {
    if (r.country == "aaa") stock += r.materials;
  }
  for (int i = 0; i < 2; ++i) gsg::apply_forces_day(w);
  const auto* after = w.forces().find_company(id);
  GSG_EXPECT(after->vehicles == full - 1); // one a day
  double now = 0.0;
  for (const auto& r : w.regions()) {
    if (r.country == "aaa") now += r.materials;
  }
  GSG_EXPECT(std::fabs((stock - now) - 2 * gsg::ForcesParams::k_materials_per_vehicle) < 1e-6);
  for (int i = 0; i < 5; ++i) gsg::apply_forces_day(w);
  GSG_EXPECT(w.forces().find_company(id)->vehicles == full); // and stops there
}

GSG_TEST(supply_no_refit_at_the_front_or_without_materials) {
  auto w = make_line();
  w.set_war("aaa", "bbb", true);
  auto& front = add_company(w, "aaa", "aaa_1"); // next to enemy ground
  const std::uint32_t front_id = front.id;
  front.vehicles = front.full_vehicles() - 2;
  const int fv = front.vehicles;
  gsg::apply_forces_day(w);
  GSG_EXPECT(w.forces().find_company(front_id)->vehicles == fv);

  auto w2 = make_line();
  for (auto& r : w2.regions()) r.materials = 0.0;
  auto& rear = add_company(w2, "aaa", "aaa_cap");
  const std::uint32_t rear_id = rear.id;
  rear.vehicles = rear.full_vehicles() - 2;
  const int rv = rear.vehicles;
  gsg::apply_forces_day(w2);
  GSG_EXPECT(w2.forces().find_company(rear_id)->vehicles == rv);
}

GSG_TEST(supply_ai_at_war_builds_a_depot_for_a_short_company) {
  auto w = make_line();
  w.set_player_country("bbb");
  w.set_war("aaa", "bbb", true);
  w.find_country("aaa")->treasury = 1.0e9;
  (void)add_company(w, "aaa", "bbb_2");
  gsg::ai_build_depot(w, "aaa");
  GSG_EXPECT(w.forces().has_depot("aaa_1")); // nearest held region on the network
  // Once supplied it builds no more.
  gsg::ai_build_depot(w, "aaa");
  GSG_EXPECT(w.forces().depots().size() == 1);
}
