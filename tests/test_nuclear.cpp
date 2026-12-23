// Nuclear deterrence, programs and use (nuclear.hpp, D-052).
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/espionage.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/nuclear.hpp"
#include "gsg/sim/reputation.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/settlement.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace {

using gsg::NuclearEventKind;
using gsg::NuclearParams;
using gsg::NuclearPosture;

/// The player (aaa) and three others, four regions each, equal in everything.
gsg::WorldState make_world() {
  gsg::WorldState world;
  std::vector<gsg::CountryState> countries;
  std::vector<gsg::RegionState> regions;
  for (const char* id : {"aaa", "bbb", "ccc", "ddd"}) {
    gsg::CountryState c;
    c.id = id;
    c.name = id;
    c.capital_region = std::string(id) + "_0";
    c.army_strength = 10.0;
    c.treasury = 1.0e9;
    c.government.political_capital = 9.0;
    c.inertia.seeded = true;
    c.inertia.mass = 0.5;
    c.inertia.industrial_depth = 0.6;
    c.inertia.institutional_trust = 0.5;
    c.inertia.doctrine = 0.3;
    c.inertia.anchor = {0.6, 0.5, 0.3};
    countries.push_back(c);
    for (int i = 0; i < 4; ++i) {
      gsg::RegionState r;
      r.id = std::string(id) + "_" + std::to_string(i);
      r.country = id;
      r.name = r.id;
      r.population = i == 1 ? 2.0e6 : 1.0e6;
      r.gdp = 1000.0;
      regions.push_back(r);
    }
  }
  world.set_countries(countries);
  world.set_regions(regions);
  (void)world.set_player_country("aaa");
  world.forces().set_counters(1, 1, 1);
  return world;
}

void arm(gsg::WorldState& world, const char* id, double warheads) {
  gsg::Arsenal a;
  a.country = id;
  a.warheads = warheads;
  world.nuclear().arsenals.push_back(a);
}

/// The nuclear day on its own, so nothing else moves.
void run_days(gsg::WorldState& world, int days) {
  for (int i = 0; i < days; ++i) {
    auto& f = world.forces();
    f.set_counters(f.next_company_id(), f.next_engagement_id(), f.day() + 1);
    gsg::apply_nuclear_day(world);
  }
}

[[nodiscard]] bool deterred(const gsg::WorldState& world, const char* from, const char* to) {
  return gsg::war_readiness(world, *world.find_country(from), *world.find_country(to)).deterred;
}

[[nodiscard]] bool heard(const gsg::WorldState& world, NuclearEventKind kind) {
  const auto& all = world.nuclear().events;
  return std::any_of(all.begin(), all.end(), [&](const auto& e) { return e.kind == kind; });
}

/// `captor` takes `count` regions of `from`.
void overrun(gsg::WorldState& world, const char* captor, const char* from, int count) {
  for (auto& r : world.regions()) {
    if (count > 0 && r.country == from) {
      (void)gsg::capture_region(world, r, captor);
      --count;
    }
  }
}

} // namespace

GSG_TEST(nuclear_weapons_deter_a_far_stronger_army) {
  auto world = make_world();
  world.find_country("bbb")->army_strength = 28.0;
  GSG_EXPECT(!deterred(world, "bbb", "aaa"));
  arm(world, "aaa", 5.0);
  const double few = gsg::nuclear_shield(world, "aaa").strength;
  GSG_EXPECT(deterred(world, "bbb", "aaa"));
  // The first dozens count for most of it.
  world.nuclear().arsenals[0].warheads = 200.0;
  const double many = gsg::nuclear_shield(world, "aaa").strength;
  world.nuclear().arsenals[0].warheads = 4000.0;
  const double most = gsg::nuclear_shield(world, "aaa").strength;
  GSG_EXPECT(few > 0.2 && many > 0.9 && most < 1.0 && most - many < 0.1);
  // Even with no army to speak of.
  world.find_country("aaa")->army_strength = 0.0;
  GSG_EXPECT(deterred(world, "bbb", "aaa"));
  // A country is no safer from the owner of the weapons.
  GSG_EXPECT(!deterred(world, "bbb", "ccc"));
}

GSG_TEST(nuclear_umbrella_covers_allies) {
  auto world = make_world();
  world.find_country("bbb")->army_strength = 60.0;
  arm(world, "ccc", 300.0);
  world.find_country("ccc")->army_strength = 0.0;
  GSG_EXPECT(!deterred(world, "bbb", "aaa"));
  GSG_EXPECT(world.set_alliance("aaa", "ccc", true));
  const auto shield = gsg::nuclear_shield(world, "aaa", "bbb");
  GSG_EXPECT(shield.backer == "ccc" && shield.strength > 0.5 && shield.strength < 0.7);
  GSG_EXPECT(deterred(world, "bbb", "aaa"));
  // An ally of both sides protects neither from the other.
  GSG_EXPECT(world.set_alliance("bbb", "ccc", true));
  GSG_EXPECT(gsg::nuclear_shield(world, "aaa", "bbb").backer.empty());
}

GSG_TEST(nuclear_program_takes_years_and_money) {
  auto world = make_world();
  world.find_country("aaa")->inertia.industrial_depth = 0.2;
  GSG_EXPECT(gsg::program_blocked(world, "aaa") == "Needs a bigger industry");
  world.find_country("aaa")->inertia.industrial_depth = 0.6;
  const double expose = NuclearParams::k_expose_base;
  const double grow = NuclearParams::k_expose_progress;
  NuclearParams::k_expose_base = 0.0;
  NuclearParams::k_expose_progress = 0.0;
  GSG_EXPECT(gsg::start_program(world, "aaa").done);
  GSG_EXPECT(!gsg::start_program(world, "aaa").done);
  const double years = gsg::program_years_left(world, "aaa");
  GSG_EXPECT(years > 5.0 && years < 9.0);
  run_days(world, 3 * 365);
  GSG_EXPECT(!gsg::nuclear_power(world, "aaa"));
  GSG_EXPECT(gsg::nuclear_shield(world, "aaa").strength == 0.0);
  GSG_EXPECT(world.find_country("aaa")->treasury < 1.0e9);
  // No money, no progress.
  const double before = gsg::find_arsenal(world, "aaa")->program;
  world.find_country("aaa")->treasury = 0.0;
  run_days(world, 100);
  GSG_EXPECT(gsg::find_arsenal(world, "aaa")->program == before);
  world.find_country("aaa")->treasury = 1.0e9;
  run_days(world, static_cast<int>((years - 2.9) * 365.0));
  GSG_EXPECT(gsg::nuclear_power(world, "aaa"));
  GSG_EXPECT(heard(world, NuclearEventKind::Armed));
  GSG_EXPECT(gsg::standing_of(world, "aaa") < -0.1);
  NuclearParams::k_expose_base = expose;
  NuclearParams::k_expose_progress = grow;
}

GSG_TEST(nuclear_program_can_be_found_out_and_sabotaged) {
  auto world = make_world();
  arm(world, "ccc", 300.0);
  GSG_EXPECT(gsg::start_program(world, "aaa").done);
  const double alone = gsg::exposure_chance(world, "aaa");
  gsg::SpyNetwork spies;
  spies.owner = "bbb";
  spies.target = "aaa";
  spies.reach = 0.5;
  world.espionage().networks.push_back(spies);
  GSG_EXPECT(gsg::exposure_chance(world, "aaa") > alone + 0.02);
  const double expose = NuclearParams::k_expose_base;
  NuclearParams::k_expose_base = 1.0;
  run_days(world, 30);
  NuclearParams::k_expose_base = expose;
  GSG_EXPECT(gsg::find_arsenal(world, "aaa")->exposed);
  GSG_EXPECT(heard(world, NuclearEventKind::Exposed));
  GSG_EXPECT(world.relation_between("aaa", "ccc") < -0.1);
  GSG_EXPECT(world.relation_between("aaa", "ddd") == 0.0);
  GSG_EXPECT(gsg::exposure_chance(world, "aaa") == 0.0);
  // Stopping lets it slip away.
  world.nuclear().arsenals[1].program = 0.1;
  GSG_EXPECT(gsg::stop_program(world, "aaa").done);
  run_days(world, 365);
  GSG_EXPECT(!gsg::find_arsenal(world, "aaa"));
}

GSG_TEST(nuclear_arsenals_grow_and_shrink_slowly) {
  auto world = make_world();
  arm(world, "aaa", 100.0);
  run_days(world, 365);
  GSG_EXPECT(gsg::warheads_of(world, "aaa") == 100.0);
  GSG_EXPECT(gsg::set_posture(world, "aaa", NuclearPosture::BuildUp).done);
  run_days(world, 365);
  const double more = gsg::warheads_of(world, "aaa");
  GSG_EXPECT(more > 105.0 && more < 115.0);
  GSG_EXPECT(gsg::set_posture(world, "aaa", NuclearPosture::Reduce).done);
  run_days(world, 365);
  GSG_EXPECT(gsg::warheads_of(world, "aaa") < more - 5.0);
  GSG_EXPECT(gsg::standing_of(world, "aaa") > 0.1);
  run_days(world, 365 * 40);
  GSG_EXPECT(!gsg::find_arsenal(world, "aaa") && heard(world, NuclearEventKind::Disarmed));
}

GSG_TEST(nuclear_rivals_answer_the_players_build_up) {
  auto world = make_world();
  arm(world, "aaa", 100.0);
  arm(world, "bbb", 100.0);
  (void)world.set_relation("aaa", "bbb", -0.4);
  (void)world.set_relation("aaa", "ccc", -0.4);
  run_days(world, 60);
  GSG_EXPECT(gsg::find_arsenal(world, "bbb")->posture == NuclearPosture::Hold);
  GSG_EXPECT(!gsg::find_arsenal(world, "ccc"));
  GSG_EXPECT(gsg::set_posture(world, "aaa", NuclearPosture::BuildUp).done);
  run_days(world, 60);
  GSG_EXPECT(gsg::find_arsenal(world, "bbb")->posture == NuclearPosture::BuildUp);
  GSG_EXPECT(gsg::find_arsenal(world, "ccc") && gsg::find_arsenal(world, "ccc")->pursuing);
  GSG_EXPECT(!gsg::find_arsenal(world, "ddd"));  // no quarrel, no bomb
}

GSG_TEST(nuclear_warning_strengthens_the_shield_and_costs_standing) {
  auto world = make_world();
  GSG_EXPECT(gsg::warning_blocked(world, "aaa", "bbb") == "Needs nuclear weapons");
  arm(world, "aaa", 20.0);
  const double before = gsg::nuclear_shield(world, "aaa", "bbb").strength;
  GSG_EXPECT(gsg::issue_warning(world, "aaa", "bbb").done);
  GSG_EXPECT(!gsg::issue_warning(world, "aaa", "bbb").done);
  const auto after = gsg::nuclear_shield(world, "aaa", "bbb");
  GSG_EXPECT(after.warned && after.strength > before + 0.4);
  GSG_EXPECT(gsg::nuclear_shield(world, "aaa", "ccc").strength == before);
  GSG_EXPECT(gsg::standing_of(world, "aaa") < 0.0);
  run_days(world, static_cast<int>(NuclearParams::k_warn_days));
  GSG_EXPECT(!gsg::nuclear_shield(world, "aaa", "bbb").warned);
}

GSG_TEST(nuclear_strike_is_answered_and_turns_the_world_away) {
  auto world = make_world();
  arm(world, "aaa", 100.0);
  arm(world, "ccc", 100.0);
  GSG_EXPECT(world.set_alliance("bbb", "ccc", true));
  GSG_EXPECT(world.set_alliance("aaa", "ddd", true));
  GSG_EXPECT(gsg::strike_blocked(world, "aaa", "bbb") == "Only in war");
  GSG_EXPECT(world.set_war("aaa", "bbb", true));
  GSG_EXPECT(gsg::strike_answer(world, "aaa", "bbb") == "ccc");
  const auto regions = world.regions();
  GSG_EXPECT(gsg::launch_strike(world, "aaa", "bbb").done);
  // The most populous region of each.
  GSG_EXPECT(world.regions()[5].population < regions[5].population);
  GSG_EXPECT(world.regions()[5].war_damage == 1.0);
  GSG_EXPECT(world.regions()[1].population < regions[1].population);
  GSG_EXPECT(world.regions()[9].population == regions[9].population);
  GSG_EXPECT(!world.allied("aaa", "ddd"));
  GSG_EXPECT(world.relation_between("aaa", "ddd") < -0.3);
  GSG_EXPECT(gsg::standing_of(world, "aaa") == -1.0);
  GSG_EXPECT(gsg::standing_of(world, "ccc") == 0.0);
  GSG_EXPECT(world.find_country("bbb")->inertia.war_exhaustion >= 0.4);
  GSG_EXPECT(gsg::warheads_of(world, "aaa") == 95.0);
  GSG_EXPECT(heard(world, NuclearEventKind::Struck) && heard(world, NuclearEventKind::Answered));
  GSG_EXPECT(gsg::nuclear_event_text(world, world.nuclear().events[0], "aaa") ==
             "You used nuclear weapons on bbb_1");
}

GSG_TEST(nuclear_last_resort_is_visible_before_it_happens) {
  auto world = make_world();
  arm(world, "bbb", 100.0);
  GSG_EXPECT(gsg::declare_war(world, "aaa", "bbb"));
  GSG_EXPECT(gsg::strike_risk(world, "bbb") == 0.0);
  overrun(world, "aaa", "bbb", 1);
  GSG_EXPECT(gsg::overrun_share(world, "bbb", "aaa") > 0.15);
  GSG_EXPECT(gsg::strike_risk(world, "bbb") == 0.0);
  run_days(world, 30);
  GSG_EXPECT(heard(world, NuclearEventKind::Warned));  // it says so first
  overrun(world, "aaa", "bbb", 2);
  const double risk = gsg::strike_risk(world, "bbb");
  GSG_EXPECT(risk > 0.1);
  // A player who can answer is a poorer target.
  arm(world, "aaa", 100.0);
  GSG_EXPECT(gsg::strike_risk(world, "bbb") < 0.6 * risk);
  world.nuclear().arsenals.pop_back();
  for (int i = 0; i < 40 && !heard(world, NuclearEventKind::Struck); ++i) run_days(world, 30);
  GSG_EXPECT(heard(world, NuclearEventKind::Struck));
  GSG_EXPECT(gsg::standing_of(world, "bbb") == -1.0);
}

GSG_TEST(nuclear_arsenals_stand_still_without_a_player) {
  auto world = make_world();
  (void)world.set_player_country("");
  arm(world, "bbb", 100.0);
  (void)world.set_relation("bbb", "ccc", -0.9);
  GSG_EXPECT(world.set_war("bbb", "ccc", true));
  overrun(world, "ccc", "bbb", 3);
  const auto before = world.nuclear();
  run_days(world, 1000);
  GSG_EXPECT(world.nuclear() == before);
}

GSG_TEST(nuclear_state_survives_a_save) {
  gsg::Simulation sim{};
  sim.world() = make_world();
  auto& world = sim.world();
  arm(world, "bbb", 100.5);
  GSG_EXPECT(gsg::start_program(world, "aaa").done);
  GSG_EXPECT(gsg::issue_warning(world, "bbb", "aaa").done);
  run_days(world, 40);
  const std::string text = gsg::serialize_simulation(sim);
  gsg::Simulation loaded{};
  gsg::deserialize_simulation(loaded, text);
  GSG_EXPECT(loaded.world().nuclear() == world.nuclear());
  run_days(world, 400);
  run_days(loaded.world(), 400);
  GSG_EXPECT(loaded.world().nuclear() == world.nuclear());

  // A save from before nuclear weapons gets the starting arsenals.
  auto old = make_world();
  auto countries = old.countries();
  countries[1].id = "FRA";
  gsg::Simulation before{};
  before.world().set_countries(countries);
  std::string plain = gsg::serialize_simulation(before);
  plain.resize(plain.find("nuclear_count="));
  gsg::deserialize_simulation(loaded, plain);
  GSG_EXPECT(gsg::warheads_of(loaded.world(), "FRA") == 290.0);
  GSG_EXPECT(loaded.world().nuclear().arsenals.size() == 1);
}
