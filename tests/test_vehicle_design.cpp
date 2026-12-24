// Vehicle designs (D-062).
#include "gsg/sim/vehicle_design.hpp"
#include "gsg/sim/equipment.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace {

using gsg::DesignChoice;
using gsg::ForcesError;
using gsg::UnitKind;
using P = gsg::DesignParams;

constexpr const char* k_map_csv =
    "region_id,lat,lon,area_km2,terrain,neighbors,oil,gas,minerals,farmland,timber\n"
    "aaa_cap,10.0,10.0,20000,plains,bbb_cap,0,0,0,0,0\n"
    "bbb_cap,10.0,11.0,20000,plains,aaa_cap,0,0,0,0,0\n";

/// Both countries with this much weapons research (at least what their size and
/// industry give).
gsg::WorldState make_world(double tech) {
  gsg::WorldState w;
  std::vector<gsg::CountryState> countries;
  std::vector<gsg::RegionState> regions;
  for (const char* id : {"aaa", "bbb"}) {
    gsg::CountryState c;
    c.id = id;
    c.name = id;
    c.iso2 = std::string(id).substr(0, 2);
    c.capital_region = std::string(id) + "_cap";
    c.treasury = 1.0e9;
    c.army_strength = 2.0;
    c.inertia.seeded = true;
    c.inertia.mass = 0.5;
    c.inertia.industrial_depth = 0.5;
    c.research_level = std::max(0.0, tech - 0.5 * P::k_tech_industry - 0.25 * P::k_tech_size);
    countries.push_back(c);
    gsg::RegionState r;
    r.id = c.capital_region;
    r.name = r.id;
    r.country = id;
    r.population = 1.0e6;
    regions.push_back(r);
  }
  w.set_countries(std::move(countries));
  w.set_regions(std::move(regions));
  w.forces().set_map(gsg::parse_region_map(k_map_csv));
  w.set_player_country("aaa");
  return w;
}

DesignChoice tank(int generation, int firepower, int armor, int speed) {
  return {UnitKind::Tank, generation, firepower, armor, speed};
}

/// Develops the choice to the end and returns its id.
std::string develop(gsg::WorldState& w, const DesignChoice& c) {
  GSG_EXPECT(gsg::start_design(w, "aaa", c).error == ForcesError::None);
  const std::string id = w.forces().designs().back().id;
  for (int i = 0; i < 2000 && !gsg::design_ready(w, id); ++i) gsg::advance_designs(w);
  GSG_EXPECT(gsg::design_ready(w, id));
  return id;
}

bool close(double a, double b) { return std::abs(a - b) < 1e-9; }

} // namespace

GSG_TEST(design_an_ordinary_one_equals_its_generation) {
  for (int g = gsg::k_generation_basic; g <= gsg::k_generation_modern; ++g) {
    const auto s = gsg::design_spec("aaa", tank(g, 3, 3, 3), 1);
    const auto& base = gsg::equipment_of(UnitKind::Tank, g);
    GSG_EXPECT(close(s.attack, base.attack) && close(s.defense, base.defense));
    GSG_EXPECT(close(s.cost_musd, base.cost_musd) && close(s.speed_km_day, base.speed_km_day));
  }
  const auto next = gsg::design_spec("aaa", tank(gsg::k_generation_next, 3, 3, 3), 1);
  GSG_EXPECT(next.attack > gsg::equipment_of(UnitKind::Tank, gsg::k_generation_modern).attack);
}

GSG_TEST(design_points_move_strength_between_traits) {
  const auto even = gsg::design_spec("aaa", tank(2, 3, 3, 3), 1);
  const auto gun = gsg::design_spec("aaa", tank(2, 5, 3, 1), 1);
  GSG_EXPECT(gun.attack > even.attack);
  GSG_EXPECT(close(gun.defense, even.defense));
  GSG_EXPECT(gun.speed_km_day < even.speed_km_day);
  GSG_EXPECT(close(gun.cost_musd, even.cost_musd)); // as many points, as much money
  const auto plain = gsg::design_spec("aaa", tank(2, 2, 2, 2), 1);
  GSG_EXPECT(plain.cost_musd < even.cost_musd);
  GSG_EXPECT(gun.name != plain.name);
}

GSG_TEST(design_cheap_ones_are_not_a_bargain) {
  // Stripped down as far as it goes, a design gives no more strength for the
  // money than the ordinary vehicle, and a newer one costs more than an older.
  for (int g = gsg::k_generation_basic; g <= gsg::k_generation_next; ++g) {
    const auto even = gsg::design_spec("aaa", tank(g, 3, 3, 3), 1);
    const auto bare = gsg::design_spec("aaa", tank(g, 1, 1, 1), 1);
    GSG_EXPECT((bare.attack + bare.defense) / bare.cost_musd <=
               (even.attack + even.defense) / even.cost_musd + 1e-9);
    if (g > gsg::k_generation_basic && g < gsg::k_generation_next) {
      GSG_EXPECT(bare.cost_musd > gsg::equipment_of(UnitKind::Tank, g - 1).cost_musd);
    }
  }
}

GSG_TEST(design_next_generation_takes_longer_to_build) {
  const auto next = gsg::design_spec("aaa", tank(gsg::k_generation_next, 3, 3, 3), 1);
  GSG_EXPECT(next.build_days > gsg::equipment_of(UnitKind::Tank, gsg::k_generation_modern).build_days);
}

GSG_TEST(design_ids_say_everything) {
  const auto s = gsg::design_spec("breakaway:1", tank(4, 5, 2, 4), 7);
  const auto* found = gsg::find_equipment(s.id);
  GSG_EXPECT(found && *found == s);
  GSG_EXPECT(found == gsg::find_equipment(s.id)); // one spec per id
  GSG_EXPECT(found && found->maker == "breakaway:1");
  for (const char* bad : {"", ":", "aaa:tank:4:524", "aaa:tank:9:333:1", "aaa:tank:2:363:1", "aaa:tank:2:303:1",
                          "aaa:rifle:2:333:1", "aaa:boat:2:333:1", "aaa:tank:2:333:x", ":tank:2:333:1"}) {
    GSG_EXPECT(gsg::find_equipment(bad) == nullptr);
  }
}

GSG_TEST(design_research_opens_generations_and_points) {
  auto w = make_world(0.0);
  w.find_country("aaa")->inertia.industrial_depth = 0.0;
  GSG_EXPECT(gsg::best_generation(w, "aaa") == gsg::k_generation_standard);
  GSG_EXPECT(gsg::design_points(w, "aaa", gsg::k_generation_modern) == 0);
  GSG_EXPECT(gsg::design_quote(w, "aaa", tank(3, 3, 3, 3)).error == ForcesError::NoEquipment);
  GSG_EXPECT(gsg::design_quote(w, "aaa", tank(2, 4, 3, 3)).error == ForcesError::NoEquipment);
  GSG_EXPECT(gsg::design_quote(w, "aaa", tank(2, 3, 3, 3)).error == ForcesError::None);
  w = make_world(P::k_modern_tech + 1.01 * P::k_point_tech);
  GSG_EXPECT(gsg::best_generation(w, "aaa") == gsg::k_generation_modern);
  GSG_EXPECT(gsg::design_points(w, "aaa", gsg::k_generation_modern) == 10);
  GSG_EXPECT(gsg::design_quote(w, "aaa", tank(3, 4, 3, 3)).error == ForcesError::None);
  w = make_world(10.0);
  GSG_EXPECT(gsg::best_generation(w, "aaa") == gsg::k_generation_next);
  GSG_EXPECT(gsg::design_points(w, "aaa", gsg::k_generation_next) == 12);
}

GSG_TEST(design_takes_money_and_time_one_at_a_time) {
  auto w = make_world(P::k_modern_tech);
  const auto q = gsg::design_quote(w, "aaa", tank(3, 4, 4, 1));
  const double before = w.find_country("aaa")->treasury;
  const auto r = gsg::start_design(w, "aaa", tank(3, 4, 4, 1));
  GSG_EXPECT(r.error == ForcesError::None && r.cost_money > 0.0);
  GSG_EXPECT(close(w.find_country("aaa")->treasury, before - r.cost_money));
  GSG_EXPECT(gsg::start_design(w, "aaa", tank(2, 3, 3, 3)).error == ForcesError::DesignersBusy);
  GSG_EXPECT(gsg::start_design(w, "bbb", tank(2, 3, 3, 3)).error == ForcesError::None);
  const auto* d = gsg::current_design(w, "aaa");
  GSG_EXPECT(d && gsg::design_days_left(w, *d) == q.days);
  const std::string id = d->id;
  GSG_EXPECT(!gsg::can_make(w, "aaa", id)); // still on the drawing board
  for (int i = 0; i < q.days; ++i) gsg::apply_forces_day(w);
  GSG_EXPECT(gsg::design_ready(w, id));
  GSG_EXPECT(gsg::can_make(w, "aaa", id));
  GSG_EXPECT(!gsg::can_make(w, "bbb", id));
  // Research spending makes it quicker.
  w.find_country("aaa")->research_spending = 1.0;
  GSG_EXPECT(gsg::design_quote(w, "aaa", tank(3, 4, 4, 1)).days < q.days);
}

GSG_TEST(design_equips_companies_and_uses_modern_sets) {
  auto w = make_world(P::k_modern_tech);
  const auto id = develop(w, tank(3, 5, 3, 1));
  gsg::UnitCounts u{};
  u[static_cast<std::size_t>(UnitKind::Tank)] = 2;
  const auto r = gsg::purchase_company(w, "aaa", "aaa_cap", u);
  w.forces().find_company(r.company)->training_days = 0;
  const auto choices = gsg::equipment_choices(w, "aaa", UnitKind::Tank);
  GSG_EXPECT(choices.size() == 4);
  GSG_EXPECT(gsg::equipment_choices(w, "bbb", UnitKind::Tank).size() == 3);
  GSG_EXPECT(gsg::modern_built(w, "aaa") == 0);
  GSG_EXPECT(gsg::refit_company(w, r.company, UnitKind::Tank, id).error == ForcesError::None);
  GSG_EXPECT(gsg::modern_built(w, "aaa") == 2);
  const auto& c = *w.forces().find_company(r.company);
  GSG_EXPECT(close(gsg::company_attack(w, c), 2.0 * gsg::find_equipment(id)->attack));
  // A licence lets another country build it; sets sold to it are its own.
  GSG_EXPECT(gsg::grant_licence(w, "bbb", id));
  GSG_EXPECT(gsg::can_make(w, "bbb", id));
  GSG_EXPECT(gsg::equipment_choices(w, "bbb", UnitKind::Tank).size() == 4);
}

GSG_TEST(design_retiring_makes_room_and_keeps_what_was_built) {
  auto w = make_world(P::k_modern_tech);
  const auto first = develop(w, tank(2, 5, 3, 1));
  for (int i = 1; i < gsg::k_designs_per_unit; ++i) (void)develop(w, tank(2, 1, 5, 3));
  GSG_EXPECT(gsg::start_design(w, "aaa", tank(2, 3, 3, 3)).error == ForcesError::TooManyDesigns);
  GSG_EXPECT(gsg::add_to_arsenal(w, "aaa", first, 2));
  GSG_EXPECT(gsg::retire_design(w, first));
  GSG_EXPECT(!gsg::retire_design(w, first));
  GSG_EXPECT(!gsg::can_make(w, "aaa", first));
  GSG_EXPECT(gsg::arsenal_sets(w, "aaa", first) == 2);
  // A number is never used twice.
  const auto next = develop(w, tank(2, 5, 3, 1));
  GSG_EXPECT(next != first);
}

GSG_TEST(design_save_keeps_them) {
  auto w = make_world(P::k_modern_tech);
  (void)develop(w, tank(3, 4, 2, 3));
  GSG_EXPECT(gsg::start_design(w, "aaa", tank(2, 4, 2, 3)).error == ForcesError::None);
  gsg::advance_designs(w);
  gsg::Simulation sim{};
  sim.replace_state(sim.clock(), sim.rng(), w);
  gsg::Simulation loaded{};
  gsg::deserialize_simulation(loaded, gsg::serialize_simulation(sim));
  GSG_EXPECT(loaded.world().forces().designs() == w.forces().designs());
}

GSG_TEST(design_ai_countries_hand_spare_sets_to_other_companies) {
  auto w = make_world(0.0);
  w.find_country("bbb")->inertia.industrial_depth = 0.0; // it builds nothing modern itself
  gsg::UnitCounts rifles{};
  rifles[static_cast<std::size_t>(UnitKind::Rifle)] = 3;
  const auto best = gsg::purchase_company(w, "bbb", "bbb_cap", rifles).company;
  gsg::UnitCounts tanks{};
  tanks[static_cast<std::size_t>(UnitKind::Tank)] = 2;
  const auto other = gsg::purchase_company(w, "bbb", "bbb_cap", tanks).company;
  w.forces().find_company(best)->experience = 0.6;
  GSG_EXPECT(gsg::add_to_arsenal(w, "bbb", "modern_tanks", 2, true));
  for (int i = 0; i < 90; ++i) gsg::apply_forces_day(w);
  GSG_EXPECT(gsg::company_equipment(*w.forces().find_company(other), UnitKind::Tank).id == "modern_tanks");
  GSG_EXPECT(gsg::arsenal_sets(w, "bbb", "modern_tanks") == 0);
}

GSG_TEST(design_ai_countries_develop_and_use_theirs) {
  auto w = make_world(P::k_next_tech);
  gsg::UnitCounts u{};
  u[static_cast<std::size_t>(UnitKind::Tank)] = 1;
  const auto r = gsg::purchase_company(w, "bbb", "bbb_cap", u);
  GSG_EXPECT(r.error == ForcesError::None);
  for (int i = 0; i < 1200; ++i) gsg::apply_forces_day(w);
  GSG_EXPECT(!w.forces().designs().empty());
  for (const auto& d : w.forces().designs()) GSG_EXPECT(d.owner == "bbb"); // the player decides for itself
  const auto& used = gsg::company_equipment(*w.forces().find_company(r.company), UnitKind::Tank);
  GSG_EXPECT(used.maker == "bbb");
  GSG_EXPECT(used.generation == gsg::k_generation_next);
}
