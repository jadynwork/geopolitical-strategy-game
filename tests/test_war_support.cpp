// Fix log item 19: war support (built on war exhaustion) and armies living
// on national Food, Energy (fuel) and Materials (ammunition).
#include "gsg/sim/forces.hpp"
#include "gsg/sim/settlement.hpp"
#include "gsg/sim/supply.hpp"
#include "gsg/sim/war_support.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <string>

namespace {

// aaa_cap - aaa_2 - bbb_2 - bbb_cap
constexpr const char* k_map_csv =
    "region_id,lat,lon,area_km2,terrain,neighbors,oil,gas,minerals,farmland,timber\n"
    "aaa_cap,10.0,10.0,20000,plains,aaa_2,0,0,0,0,0\n"
    "aaa_2,10.0,10.5,20000,plains,aaa_cap;bbb_2,0,0,0,0,0\n"
    "bbb_2,10.0,11.0,20000,plains,aaa_2;bbb_cap,0,0,0,0,0\n"
    "bbb_cap,10.0,11.5,20000,plains,bbb_2,0,0,0,0,0\n";

gsg::WorldState make_world() {
  gsg::WorldState world;
  auto country = [](const char* id, const char* cap) {
    gsg::CountryState c;
    c.id = id;
    c.name = id;
    c.iso2 = std::string(id).substr(0, 2);
    c.capital_region = cap;
    c.treasury = 1.0e6;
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
  world.set_regions({region("aaa_cap", "aaa"), region("aaa_2", "aaa"), region("bbb_2", "bbb"),
                     region("bbb_cap", "bbb")});
  world.forces().set_map(gsg::parse_region_map(k_map_csv));
  world.set_player_country("aaa");
  return world;
}

double stock(const gsg::WorldState& w, const char* country, double gsg::RegionState::*member) {
  double s = 0.0;
  for (const auto& r : w.regions()) {
    if (r.country == country) s += r.*member;
  }
  return s;
}

gsg::Company& raise(gsg::WorldState& w, const char* owner, const char* where, int rifle, int tank) {
  gsg::UnitCounts u{};
  u[static_cast<std::size_t>(gsg::UnitKind::Rifle)] = static_cast<std::uint16_t>(rifle);
  u[static_cast<std::size_t>(gsg::UnitKind::Tank)] = static_cast<std::uint16_t>(tank);
  const auto r = gsg::purchase_company(w, owner, where, u);
  GSG_EXPECT(r.error == gsg::ForcesError::None);
  auto* c = w.forces().find_company(r.company);
  c->training_days = 0;
  return *c;
}

} // namespace

GSG_TEST(war_support_falls_with_exhaustion_and_rallies_a_defender) {
  auto w = make_world();
  auto* a = w.find_country("aaa");
  a->inertia.seeded = true;
  a->inertia.institutional_trust = 0.5;
  const double calm = gsg::war_support(w, "aaa");
  GSG_EXPECT(std::fabs(calm - 0.7) < 1e-9); // 0.6 + 0.2 · 0.5
  a->inertia.war_exhaustion = 0.2;
  GSG_EXPECT(std::fabs(gsg::war_support(w, "aaa") - 0.4) < 1e-9);
  // Attacked: the public rallies.
  GSG_EXPECT(w.set_war("bbb", "aaa", true));
  w.forces().war_goals().push_back({"bbb", "aaa", gsg::WarReason::BorderHostility, 0, {}});
  GSG_EXPECT(gsg::defending_war(w, "aaa"));
  GSG_EXPECT(!gsg::defending_war(w, "bbb"));
  GSG_EXPECT(std::fabs(gsg::war_support(w, "aaa") - 0.65) < 1e-9);
}

GSG_TEST(war_support_low_at_war_raises_unrest_and_ends_wars) {
  auto w = make_world();
  auto* a = w.find_country("aaa");
  a->inertia.seeded = true;
  a->inertia.institutional_trust = 0.0;
  a->inertia.war_exhaustion = 0.29; // support 0.6 − 0.435 = 0.165
  GSG_EXPECT(gsg::war_support(w, "aaa") < gsg::WarSupportParams::k_peace);
  // At peace low support does nothing.
  gsg::apply_war_support_day(w);
  for (const auto& r : w.regions()) GSG_EXPECT(r.unrest == 0.0);
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  gsg::apply_war_support_day(w);
  for (const auto& r : w.regions()) {
    if (r.country == "aaa") GSG_EXPECT(r.unrest > 0.0);
    else GSG_EXPECT(r.unrest == 0.0);
  }
  // A country whose public has given up takes a peace offer, though its
  // exhaustion is under the old threshold.
  GSG_EXPECT(a->inertia.war_exhaustion < gsg::ForcesParams::k_peace_exhaustion);
  GSG_EXPECT(gsg::peace_answer(w, "bbb", "aaa") == gsg::PeaceAnswer::AcceptExhausted);
}

GSG_TEST(army_food_and_fuel_come_from_national_stocks) {
  auto w = make_world();
  auto& c = raise(w, "aaa", "aaa_cap", 2, 2);
  const std::uint32_t id = c.id;
  const int troops = c.troops;
  const double food0 = stock(w, "aaa", &gsg::RegionState::food);
  const double energy0 = stock(w, "aaa", &gsg::RegionState::energy);
  gsg::apply_forces_day(w);
  // Holding: eats, burns no fuel.
  GSG_EXPECT(std::fabs((food0 - stock(w, "aaa", &gsg::RegionState::food)) -
                       troops * gsg::ForcesParams::k_food_per_soldier_day) < 1e-9);
  GSG_EXPECT(stock(w, "aaa", &gsg::RegionState::energy) == energy0);
  // Marching: burns fuel for every vehicle.
  GSG_EXPECT(gsg::order_move(w, id, "aaa_2") == gsg::ForcesError::None);
  const auto* co = w.forces().find_company(id);
  const int vehicles = co->vehicles;
  GSG_EXPECT(vehicles > 0);
  const double energy1 = stock(w, "aaa", &gsg::RegionState::energy);
  gsg::apply_forces_day(w);
  GSG_EXPECT(std::fabs((energy1 - stock(w, "aaa", &gsg::RegionState::energy)) -
                       vehicles * gsg::ForcesParams::k_fuel_per_vehicle_march) < 1e-9);
  // bbb pays nothing.
  GSG_EXPECT(stock(w, "bbb", &gsg::RegionState::food) == 200.0);
}

GSG_TEST(army_hungry_troops_lose_morale_and_men) {
  auto w = make_world();
  auto& c = raise(w, "aaa", "aaa_cap", 3, 0);
  const std::uint32_t id = c.id;
  for (auto& r : w.regions()) {
    if (r.country == "aaa") r.food = 0.0;
  }
  const int troops = c.troops;
  for (int i = 0; i < 120; ++i) gsg::apply_forces_day(w);
  const auto* after = w.forces().find_company(id);
  GSG_EXPECT(after != nullptr);
  if (!after) return;
  GSG_EXPECT(after->morale < 0.5);
  GSG_EXPECT(after->troops < troops);
}

GSG_TEST(army_short_of_ammunition_fights_below_strength) {
  auto w = make_world();
  GSG_EXPECT(gsg::army_goods_cover(w, "aaa", &gsg::RegionState::materials) == 1.0);
  for (auto& r : w.regions()) {
    if (r.country == "aaa") r.materials = 10.0; // 20 of the 50 wanted
  }
  GSG_EXPECT(std::fabs(gsg::army_goods_cover(w, "aaa", &gsg::RegionState::materials) - 0.4) < 1e-9);

  // Two identical attacks into bbb, one with full Materials, one with none.
  const auto attack_power = [](double materials) {
    auto w2 = make_world();
    for (auto& r : w2.regions()) {
      if (r.country == "aaa") r.materials = materials;
    }
    double seen = -1.0;
    w2.forces().set_resolver([&seen](const gsg::EngagementInput& in) {
      seen = in.attacker.attack;
      gsg::EngagementOutcome o;
      o.winner = gsg::EngagementWinner::Defender;
      return o;
    });
    auto& c = raise(w2, "aaa", "aaa_2", 3, 0);
    GSG_EXPECT(w2.set_war("aaa", "bbb", true));
    GSG_EXPECT(gsg::order_move(w2, c.id, "bbb_2") == gsg::ForcesError::None);
    for (int i = 0; i < 10 && seen < 0.0; ++i) gsg::apply_forces_day(w2);
    return seen;
  };
  const double full = attack_power(100.0);
  const double none = attack_power(0.0);
  GSG_EXPECT(full > 0.0);
  GSG_EXPECT(std::fabs(none - full * gsg::ForcesParams::k_ammo_floor) < 1e-9);
}
