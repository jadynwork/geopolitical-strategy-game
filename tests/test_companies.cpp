// Company tiers, equipment, favorites, refills and losses (D-055).
#include "gsg/sim/company_quality.hpp"
#include "gsg/sim/equipment.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <sstream>
#include <string>

namespace {

using gsg::CompanyTier;
using gsg::ForcesError;
using gsg::UnitKind;

constexpr const char* k_map_csv =
    "region_id,lat,lon,area_km2,terrain,neighbors,oil,gas,minerals,farmland,timber\n"
    "aaa_cap,10.0,10.0,20000,plains,aaa_2,0,0,0,0,0\n"
    "aaa_2,10.0,10.5,20000,plains,aaa_cap;bbb_cap,0,0,0,0,0\n"
    "bbb_cap,10.0,11.0,20000,plains,aaa_2,0,0,0,0,0\n";

gsg::UnitCounts units(int rifle, int tank = 0) {
  gsg::UnitCounts u{};
  u[static_cast<std::size_t>(UnitKind::Rifle)] = static_cast<std::uint16_t>(rifle);
  u[static_cast<std::size_t>(UnitKind::Tank)] = static_cast<std::uint16_t>(tank);
  return u;
}

/// `sets` is the modern sets aaa's industry supports.
gsg::WorldState make_world(int sets = 0) {
  gsg::WorldState w;
  std::vector<gsg::CountryState> countries;
  for (const char* id : {"aaa", "bbb"}) {
    gsg::CountryState c;
    c.id = id;
    c.name = id;
    c.iso2 = std::string(id).substr(0, 2);
    c.capital_region = std::string(id) + "_cap";
    c.treasury = 1.0e6;
    c.army_strength = 2.0;
    c.readiness = 0.6;
    countries.push_back(c);
  }
  countries[0].inertia.seeded = true;
  countries[0].inertia.mass = 1.0;
  countries[0].inertia.institutional_trust = 0.5;
  countries[0].inertia.industrial_depth = (sets + 0.5) / gsg::CompanyParams::k_modern_sets;
  w.set_countries(std::move(countries));
  std::vector<gsg::RegionState> regions;
  for (const char* id : {"aaa_cap", "aaa_2", "bbb_cap"}) {
    gsg::RegionState r;
    r.id = id;
    r.name = id;
    r.country = std::string(id).substr(0, 3);
    r.population = 1.0e6;
    r.education = 0.5;
    r.infrastructure = 0.5;
    regions.push_back(r);
  }
  w.set_regions(std::move(regions));
  w.forces().set_map(gsg::parse_region_map(k_map_csv));
  w.set_player_country("aaa");
  return w;
}

gsg::Company& raise(gsg::WorldState& w, const gsg::UnitCounts& u, const gsg::GearChoice& gear) {
  const auto r = gsg::purchase_company(w, "aaa", "aaa_cap", u, {}, gear);
  GSG_EXPECT(r.error == ForcesError::None);
  auto& c = *w.forces().find_company(r.company);
  c.training_days = 0;
  return c;
}

gsg::Company& raise(gsg::WorldState& w, gsg::UnitCounts u) {
  const gsg::GearChoice standard{};
  return raise(w, u, standard);
}

void run_days(gsg::WorldState& w, int days) {
  for (int i = 0; i < days; ++i) gsg::apply_forces_day(w);
}

bool close(double a, double b) { return std::abs(a - b) < 1e-9; }

} // namespace

GSG_TEST(companies_training_makes_regulars_and_never_veterans) {
  auto w = make_world();
  const auto id = raise(w, units(3)).id;
  GSG_EXPECT(gsg::company_tier(*w.forces().find_company(id)) == CompanyTier::Militia);
  run_days(w, 365);
  GSG_EXPECT(gsg::company_tier(*w.forces().find_company(id)) == CompanyTier::Regular);
  run_days(w, 3650);
  const auto& c = *w.forces().find_company(id);
  GSG_EXPECT(gsg::company_tier(c) == CompanyTier::Regular);
  GSG_EXPECT(close(c.experience, gsg::training_outlook(w, "aaa").ceiling));
  // Battle goes further.
  GSG_EXPECT(gsg::company_tier(0.5) == CompanyTier::Veteran);
  GSG_EXPECT(gsg::company_tier(0.8) == CompanyTier::Elite);
}

GSG_TEST(companies_schools_and_trust_make_better_recruits) {
  auto w = make_world();
  const auto before = gsg::training_outlook(w, "aaa");
  for (auto& r : w.regions()) r.education = 0.9;
  const auto schooled = gsg::training_outlook(w, "aaa");
  GSG_EXPECT(schooled.recruit > before.recruit);
  GSG_EXPECT(schooled.ceiling > before.ceiling);
  GSG_EXPECT(schooled.ceiling < gsg::CompanyParams::k_veteran);
  w.find_country("aaa")->inertia.institutional_trust = 0.1;
  GSG_EXPECT(gsg::training_outlook(w, "aaa").recruit < schooled.recruit);
}

GSG_TEST(companies_a_favorite_trains_at_the_others_expense) {
  auto even = make_world();
  for (int i = 0; i < 3; ++i) raise(even, units(3));
  auto skewed = even;
  const auto star = skewed.forces().companies()[0].id;
  const auto other = skewed.forces().companies()[1].id;
  GSG_EXPECT(gsg::set_favored(skewed, star, true));
  run_days(even, 60);
  run_days(skewed, 60);
  const auto exp = [](const gsg::WorldState& w, std::uint32_t id) {
    return w.forces().find_company(id)->experience;
  };
  GSG_EXPECT(exp(skewed, star) > exp(even, star));
  GSG_EXPECT(exp(skewed, other) < exp(even, other));
  // The country as a whole trains no faster.
  double a = 0.0;
  double b = 0.0;
  for (const auto& c : even.forces().companies()) a += c.experience;
  for (const auto& c : skewed.forces().companies()) b += c.experience;
  GSG_EXPECT(std::abs(a - b) < 1e-9);
  // And favoring everyone is favoring no one.
  for (const auto& c : skewed.forces().companies()) (void)gsg::set_favored(skewed, c.id, true);
  GSG_EXPECT(close(gsg::training_share(skewed, skewed.forces().companies()[0]), 1.0));
}

GSG_TEST(companies_refill_waters_experience_down) {
  auto w = make_world();
  auto& c = raise(w, units(4)); // 120 men
  GSG_EXPECT(gsg::refill_quote(w, c.id).error == ForcesError::FullStrength);
  c.experience = 0.6;
  c.troops = 50;
  c.wounded = 10;
  const auto q = gsg::refill_quote(w, c.id);
  // The wounded keep their places.
  GSG_EXPECT(q.men == 60);
  GSG_EXPECT(close(q.experience, 0.5 * 0.6 + 0.5 * gsg::recruit_experience(w, c)));
  const double before = w.find_country("aaa")->treasury;
  const auto r = gsg::refill_company(w, c.id);
  GSG_EXPECT(r.error == ForcesError::None);
  GSG_EXPECT(close(before - w.find_country("aaa")->treasury, r.cost_money));
  GSG_EXPECT(c.troops == 110);
  GSG_EXPECT(c.training_days > 0);
  // A Veteran company came out a Regular one.
  GSG_EXPECT(gsg::company_tier(c) == CompanyTier::Regular);
  c.engagement = 1;
  GSG_EXPECT(gsg::refill_company(w, c.id).error == ForcesError::InCombat);
  // New platoons water it down as well.
  c.engagement = 0;
  c.experience = 0.6;
  GSG_EXPECT(gsg::reinforce_company(w, c.id, units(1)).error == ForcesError::None);
  GSG_EXPECT(c.experience < 0.6);
}

GSG_TEST(companies_standard_gear_costs_and_fights_like_the_unit_specs) {
  auto w = make_world();
  const auto u = units(3, 1);
  GSG_EXPECT(close(gsg::raise_quote(w, "aaa", u, {}).cost_musd, gsg::units_cost_musd(u)));
  const auto& c = raise(w, u);
  GSG_EXPECT(close(gsg::company_attack(w, c), 3 * 1.0 + 3.5));
  GSG_EXPECT(close(gsg::company_gear_quality(w, c), 1.0));
}

GSG_TEST(companies_cheap_gear_is_cheap_and_weak) {
  auto w = make_world();
  const auto u = units(3, 1);
  const auto cheap = gsg::gear_of_generation(gsg::k_generation_basic);
  GSG_EXPECT(gsg::raise_quote(w, "aaa", u, cheap).cost_musd < 0.5 * gsg::units_cost_musd(u));
  const auto& c = raise(w, u, cheap);
  GSG_EXPECT(gsg::company_equipment(c, UnitKind::Tank).id == "old_tanks");
  GSG_EXPECT(gsg::company_gear_quality(w, c) < 0.9);
  // No industry: nothing modern.
  const auto modern = gsg::gear_of_generation(gsg::k_generation_modern);
  GSG_EXPECT(gsg::purchase_company(w, "aaa", "aaa_cap", u, {}, modern).error == ForcesError::NoEquipment);
}

GSG_TEST(companies_refit_pays_once_and_old_sets_go_to_the_depots) {
  auto w = make_world(8);
  auto& c = raise(w, units(1, 2));
  const auto q = gsg::refit_quote(w, c.id, UnitKind::Tank, "modern_tanks");
  GSG_EXPECT(q.error == ForcesError::None);
  GSG_EXPECT(q.sets == 2 && q.from_stock == 0 && q.cost_musd > 100.0);
  GSG_EXPECT(gsg::refit_company(w, c.id, UnitKind::Tank, "modern_tanks").error == ForcesError::None);
  GSG_EXPECT(c.training_days > 0);
  GSG_EXPECT(gsg::arsenal_sets(w, "aaa", "tank") == 2);
  GSG_EXPECT(gsg::modern_built(w, "aaa") == 2);
  GSG_EXPECT(gsg::refit_quote(w, c.id, UnitKind::Tank, "modern_tanks").error == ForcesError::SameEquipment);
  GSG_EXPECT(gsg::refit_quote(w, c.id, UnitKind::Tank, "modern_ifv").error == ForcesError::UnknownEquipment);
  GSG_EXPECT(gsg::refit_quote(w, c.id, UnitKind::Recon, "drone_scouts").error == ForcesError::NoUnits);
  // Going back is free: the sets are still there.
  const auto back = gsg::refit_quote(w, c.id, UnitKind::Tank, "tank");
  GSG_EXPECT(back.from_stock == 2 && back.cost_musd == 0.0);
  GSG_EXPECT(gsg::refit_company(w, c.id, UnitKind::Tank, "tank").error == ForcesError::None);
  GSG_EXPECT(c.gear == gsg::GearChoice{});
  GSG_EXPECT(gsg::arsenal_sets(w, "aaa", "modern_tanks") == 2);
  GSG_EXPECT(gsg::arsenal_sets(w, "aaa", "tank") == 0);
}

GSG_TEST(companies_modern_sets_are_limited_and_come_out_of_another_company) {
  auto w = make_world(3);
  const auto old_guard = raise(w, units(0, 3)).id;
  GSG_EXPECT(gsg::refit_company(w, old_guard, UnitKind::Tank, "modern_tanks").error == ForcesError::None);
  const auto star = raise(w, units(0, 2)).id;
  GSG_EXPECT(gsg::refit_quote(w, star, UnitKind::Tank, "modern_tanks").error == ForcesError::NoEquipment);
  const auto q = gsg::refit_quote(w, star, UnitKind::Tank, "modern_tanks", true);
  GSG_EXPECT(q.error == ForcesError::None && q.donor == old_guard);
  const auto r = gsg::refit_company(w, star, UnitKind::Tank, "modern_tanks", true);
  GSG_EXPECT(r.error == ForcesError::None);
  const auto& giver = *w.forces().find_company(old_guard);
  const auto& taker = *w.forces().find_company(star);
  GSG_EXPECT(gsg::company_equipment(taker, UnitKind::Tank).id == "modern_tanks");
  GSG_EXPECT(gsg::company_equipment(giver, UnitKind::Tank).id == "tank");
  GSG_EXPECT(giver.training_days > 0);
  // Nothing appears or disappears: 3 modern sets, 5 standard ones in use.
  GSG_EXPECT(gsg::equipment_held(w, "aaa", "modern_tanks") == 3);
  GSG_EXPECT(gsg::arsenal_sets(w, "aaa", "modern_tanks") == 1);
  GSG_EXPECT(gsg::arsenal_sets(w, "aaa", "tank") == 0);
}

GSG_TEST(companies_bought_sets_and_licences_go_past_the_industry_limit) {
  auto w = make_world(0);
  auto& c = raise(w, units(0, 2));
  GSG_EXPECT(!gsg::can_make(w, "aaa", "modern_tanks"));
  GSG_EXPECT(!gsg::add_to_arsenal(w, "aaa", "warp_drive", 2, true));
  GSG_EXPECT(gsg::add_to_arsenal(w, "aaa", "modern_tanks", 3, true));
  GSG_EXPECT(gsg::modern_built(w, "aaa") == 0);
  GSG_EXPECT(gsg::refit_company(w, c.id, UnitKind::Tank, "modern_tanks").error == ForcesError::None);
  // A lost vehicle comes back only out of the depots.
  c.training_days = 0;
  c.vehicles -= 3;
  run_days(w, 1);
  GSG_EXPECT(c.vehicles == c.full_vehicles());
  GSG_EXPECT(gsg::arsenal_sets(w, "aaa", "modern_tanks") == 0);
  c.vehicles -= 3;
  run_days(w, 5);
  GSG_EXPECT(c.vehicles == c.full_vehicles() - 3);
  GSG_EXPECT(!gsg::take_from_arsenal(w, "aaa", "modern_tanks", 1));
  // Under licence the country builds its own, and repairs from Materials.
  GSG_EXPECT(gsg::grant_licence(w, "aaa", "modern_tanks"));
  GSG_EXPECT(gsg::can_make(w, "aaa", "modern_tanks"));
  GSG_EXPECT(gsg::modern_capacity(w, "aaa") == 4);
  run_days(w, 1);
  GSG_EXPECT(c.vehicles == c.full_vehicles() - 2);
}

GSG_TEST(companies_losing_a_proud_one_hurts_and_is_remembered) {
  auto w = make_world();
  raise(w, units(3));
  auto& star = raise(w, units(3));
  star.experience = 0.85;
  star.battles = 9;
  star.wins = 7;
  star.troops = 5;
  const auto id = star.id;
  const std::string name = star.name;
  const double morale = w.forces().companies()[0].morale;
  run_days(w, 1);
  GSG_EXPECT(w.forces().find_company(id) == nullptr);
  GSG_EXPECT(w.forces().fallen().size() == 1);
  const auto& f = w.forces().fallen()[0];
  GSG_EXPECT(f.name == name && f.owner == "aaa" && f.battles == 9 && f.wins == 7);
  GSG_EXPECT(w.forces().companies()[0].morale < morale - 0.08);
  // The next company raised does not take its name.
  GSG_EXPECT(raise(w, units(3)).name != name);
}

GSG_TEST(companies_battles_go_on_the_record) {
  auto w = make_world();
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  auto& c = raise(w, units(6));
  c.experience = 0.3;
  const auto id = c.id;
  GSG_EXPECT(gsg::order_move(w, id, "bbb_cap") == ForcesError::None);
  for (int day = 0; day < 60 && w.forces().find_company(id)->battles == 0; ++day) run_days(w, 1);
  const auto& after = *w.forces().find_company(id);
  GSG_EXPECT(after.battles == 1);
  GSG_EXPECT(after.wins == static_cast<int>(after.honours.size()));
  GSG_EXPECT(after.experience > 0.3);
}

GSG_TEST(companies_save_keeps_gear_record_depots_and_the_fallen) {
  auto w = make_world(4);
  auto& c = raise(w, units(1, 2));
  GSG_EXPECT(gsg::refit_company(w, c.id, UnitKind::Tank, "modern_tanks").error == ForcesError::None);
  c.favored = true;
  c.battles = 3;
  c.wins = 2;
  c.honours = {"bbb_cap", "aaa_2"};
  GSG_EXPECT(gsg::add_to_arsenal(w, "bbb", "drone_scouts", 5, true));
  GSG_EXPECT(gsg::grant_licence(w, "bbb", "modern_ifv"));
  w.forces().fallen().push_back({12, "aaa", "1st Armored Company", "aaa_2", 0.7, 4, 3});
  gsg::Simulation sim{};
  sim.replace_state(sim.clock(), sim.rng(), w);
  const std::string text = gsg::serialize_simulation(sim);
  gsg::Simulation loaded{};
  gsg::deserialize_simulation(loaded, text);
  GSG_EXPECT(loaded.world().forces() == w.forces());
  GSG_EXPECT(loaded.world().forces().companies()[0].gear[static_cast<std::size_t>(UnitKind::Tank)] ==
             "modern_tanks");
  // A save from before D-055 has none of the keys.
  std::stringstream older;
  std::stringstream lines(text);
  for (std::string line; std::getline(lines, line);) {
    if (line.find("_gear=") == std::string::npos && line.find("_record=") == std::string::npos &&
        line.find("_honours=") == std::string::npos && line.rfind("arsenal", 0) != 0 &&
        line.rfind("licence", 0) != 0 && line.rfind("fallen", 0) != 0) {
      older << line << '\n';
    }
  }
  gsg::Simulation old{};
  gsg::deserialize_simulation(old, older.str());
  GSG_EXPECT(old.world().forces().companies()[0].gear == gsg::GearChoice{});
  GSG_EXPECT(old.world().forces().arsenals().empty() && old.world().forces().fallen().empty());
}

GSG_TEST(companies_ai_refills_and_backs_its_best_one) {
  auto w = make_world(6);
  w.set_player_country("bbb");
  raise(w, units(3));
  auto& star = raise(w, units(3, 1));
  star.experience = 0.4;
  star.troops = 40;
  const auto id = star.id;
  run_days(w, 60);
  const auto& after = *w.forces().find_company(id);
  GSG_EXPECT(after.favored);
  GSG_EXPECT(!w.forces().companies()[0].favored);
  GSG_EXPECT(after.troops == after.full_troops());
  GSG_EXPECT(gsg::company_equipment(after, UnitKind::Tank).id == "modern_tanks");
}
