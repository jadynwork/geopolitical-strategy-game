// Spy networks and world standing (espionage.hpp, reputation.hpp, D-051).
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/espionage.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/reputation.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace {

using gsg::Deed;
using gsg::EspionageParams;
using gsg::SpyEvent;
using gsg::SpyOp;

/// The player (aaa) and two others, two regions each, equal in everything.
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
    c.treasury = 1.0e6;
    c.corruption = 0.3;
    c.government.political_capital = 5.0;
    c.inertia.seeded = true;
    c.inertia.mass = 0.5;
    c.inertia.industrial_depth = 0.3;
    c.inertia.institutional_trust = 0.5;
    c.inertia.doctrine = 0.3;
    c.inertia.anchor = {0.3, 0.5, 0.3};
    countries.push_back(c);
    for (const char* part : {"_cap", "_far"}) {
      gsg::RegionState r;
      r.id = std::string(id) + part;
      r.country = id;
      r.name = r.id;
      r.population = std::string(part) == "_cap" ? 2.0e6 : 1.0e6;
      r.gdp = 1000.0;
      r.unrest = std::string(part) == "_cap" ? 0.1 : 0.2;
      regions.push_back(r);
    }
  }
  world.set_countries(countries);
  world.set_regions(regions);
  (void)world.set_player_country("aaa");
  world.forces().set_counters(1, 1, 1);
  return world;
}

/// The espionage day on its own, so nothing else moves.
void run_days(gsg::WorldState& world, int days) {
  for (int i = 0; i < days; ++i) {
    auto& f = world.forces();
    f.set_counters(f.next_company_id(), f.next_engagement_id(), f.day() + 1);
    gsg::apply_espionage_day(world);
  }
}

const gsg::SpyOpOption option(const gsg::WorldState& world, SpyOp op) {
  for (const auto& o : gsg::spy_options(world, "aaa", "bbb")) {
    if (o.op == op) return o;
  }
  return {};
}

} // namespace

GSG_TEST(espionage_quiet_world_has_no_spies) {
  auto world = make_world();
  run_days(world, 800);
  GSG_EXPECT(world.espionage() == gsg::EspionageState{});
  GSG_EXPECT(world.reputation() == gsg::ReputationState{});
}

GSG_TEST(espionage_reach_builds_over_a_year_and_fades_slowly) {
  auto world = make_world();
  GSG_EXPECT(gsg::start_network(world, "aaa", "bbb").done);
  GSG_EXPECT(!gsg::start_network(world, "aaa", "bbb").done);
  const double before = world.find_country("aaa")->treasury;
  run_days(world, 30);
  const double month = gsg::spy_reach(world, "aaa", "bbb");
  GSG_EXPECT(month > 0.02 && month < EspionageParams::k_reach_warn);
  GSG_EXPECT(world.find_country("aaa")->treasury < before);
  // Watch growth without the guard's luck in it.
  const double found = EspionageParams::k_found_month;
  EspionageParams::k_found_month = 0.0;
  run_days(world, 335);
  const double year = gsg::spy_reach(world, "aaa", "bbb");
  EspionageParams::k_found_month = found;
  GSG_EXPECT(year > EspionageParams::k_reach_steal);
  GSG_EXPECT(year <= gsg::reach_ceiling(world, "aaa", "bbb") + 1e-9);
  GSG_EXPECT(gsg::stop_network(world, "aaa", "bbb").done);
  run_days(world, 180);
  const double later = gsg::spy_reach(world, "aaa", "bbb");
  GSG_EXPECT(later < year && later > 0.5 * year);
  run_days(world, 3650);
  GSG_EXPECT(!gsg::find_network(world, "aaa", "bbb"));
}

GSG_TEST(espionage_size_buys_networks_not_quality) {
  auto world = make_world();
  world.find_country("aaa")->inertia.mass = 1.0;
  world.find_country("bbb")->inertia.mass = 0.0;
  GSG_EXPECT(gsg::max_networks(world, "aaa") == 5);
  GSG_EXPECT(gsg::max_networks(world, "bbb") == 1);
  EspionageParams::k_found_month = 0.0;
  GSG_EXPECT(gsg::start_network(world, "aaa", "ccc").done);
  GSG_EXPECT(gsg::start_network(world, "bbb", "ccc").done);
  GSG_EXPECT(!gsg::start_network(world, "bbb", "aaa").done);
  run_days(world, 1460);
  EspionageParams::k_found_month = 0.05;
  // Same start, same effort: the small country's service is the sharper one.
  GSG_EXPECT(gsg::spy_skill(world, "bbb") > gsg::spy_skill(world, "aaa") + 0.03);
}

GSG_TEST(espionage_guard_rises_with_policing_and_falls_with_corruption) {
  auto world = make_world();
  auto* b = world.find_country("bbb");
  const double base = gsg::spy_guard(world, "bbb");
  b->policing_spending = 1.0;
  const double policed = gsg::spy_guard(world, "bbb");
  GSG_EXPECT(policed > base + 0.2);
  GSG_EXPECT(gsg::reach_ceiling(world, "aaa", "bbb") < gsg::reach_ceiling(world, "aaa", "ccc"));
  b->corruption = 1.0;
  GSG_EXPECT(gsg::spy_guard(world, "bbb") < policed);
}

GSG_TEST(espionage_operations_open_with_reach_and_say_why_not) {
  auto world = make_world();
  GSG_EXPECT(option(world, SpyOp::Sabotage).why_not == "Needs a network");
  GSG_EXPECT(gsg::start_network(world, "aaa", "bbb").done);
  GSG_EXPECT(option(world, SpyOp::Sabotage).why_not == "Needs 45% reach");
  auto& n = world.espionage().networks[0];
  n.reach = 0.4;
  GSG_EXPECT(option(world, SpyOp::StealTechnology).why_not == "Their industry is no better");
  GSG_EXPECT(option(world, SpyOp::LeakPlans).why_not == "They plan nothing against you");
  world.find_country("bbb")->inertia.industrial_depth = 0.7;
  GSG_EXPECT(option(world, SpyOp::StealTechnology).available);
  // Noisy work is traced more often than quiet work.
  GSG_EXPECT(option(world, SpyOp::Sabotage).traced > option(world, SpyOp::StealTechnology).traced);
  const auto o = option(world, SpyOp::StealTechnology);
  const double money = world.find_country("aaa")->treasury;
  const double capital = world.find_country("aaa")->government.political_capital;
  GSG_EXPECT(gsg::start_operation(world, "aaa", "bbb", SpyOp::StealTechnology).done);
  GSG_EXPECT(std::fabs(money - o.money - world.find_country("aaa")->treasury) < 1e-6);
  GSG_EXPECT(std::fabs(capital - o.capital -
                       world.find_country("aaa")->government.political_capital) < 1e-9);
  GSG_EXPECT(option(world, SpyOp::StealTechnology).why_not == "Your agents are busy");
}

GSG_TEST(espionage_operations_do_what_they_say) {
  // Certain to work, certain not to be traced, then the other way round.
  const double works = EspionageParams::k_works_base;
  const double quiet = EspionageParams::k_traced_quiet;
  const double loud = EspionageParams::k_traced_loud;
  const double found = EspionageParams::k_found_month;
  EspionageParams::k_found_month = 0.0;
  EspionageParams::k_works_base = 10.0;
  EspionageParams::k_traced_quiet = -10.0;
  EspionageParams::k_traced_loud = -10.0;
  int worked = 0;
  for (const SpyOp op : {SpyOp::StealTechnology, SpyOp::LeakPlans, SpyOp::Sabotage,
                         SpyOp::StirUnrest}) {
    // The clamp leaves 5% either way, so try a few starting days.
    for (std::uint64_t start = 1; start < 20; ++start) {
      auto world = make_world();
      world.forces().set_counters(1, 1, start);
      world.find_country("bbb")->inertia.industrial_depth = 0.7;
      world.forces().grievances().push_back(
          {"bbb", "aaa", gsg::WarReason::BorderHostility, 0.75});
      GSG_EXPECT(gsg::start_network(world, "aaa", "bbb").done);
      world.espionage().networks[0].reach = 0.6;
      GSG_EXPECT(gsg::start_operation(world, "aaa", "bbb", op).done);
      run_days(world, static_cast<int>(EspionageParams::k_op_days));
      GSG_EXPECT(world.espionage().reports.size() == 1);
      const auto& r = world.espionage().reports[0];
      if (r.event != SpyEvent::Worked || r.traced) continue;
      ++worked;
      const auto far = [&]() -> const gsg::RegionState& { return world.regions()[3]; };
      const auto cap = [&]() -> const gsg::RegionState& { return world.regions()[2]; };
      switch (op) {
        case SpyOp::StealTechnology:
          GSG_EXPECT(std::fabs(world.find_country("aaa")->inertia.industrial_depth - 0.32) < 1e-9);
          break;
        case SpyOp::LeakPlans:
          GSG_EXPECT(std::fabs(world.forces().grievances()[0].value - 0.25) < 1e-9);
          break;
        case SpyOp::Sabotage:
          GSG_EXPECT(cap().war_damage > 0.09 && r.region == "bbb_cap");
          break;
        default:
          GSG_EXPECT(far().unrest > 0.3 && r.region == "bbb_far");
          break;
      }
      GSG_EXPECT(world.relation_between("aaa", "bbb") == 0.0);
      GSG_EXPECT(gsg::standing_of(world, "aaa") == 0.0);
      GSG_EXPECT(!option(world, op).available);  // lying low
      break;
    }
  }
  GSG_EXPECT(worked == 4);

  EspionageParams::k_works_base = -10.0;
  EspionageParams::k_traced_loud = 10.0;
  auto world = make_world();
  GSG_EXPECT(gsg::start_network(world, "aaa", "bbb").done);
  bool traced = false;
  for (int i = 0; i < 10 && !traced; ++i) {
    world.espionage().networks[0].reach = 0.6;
    world.espionage().networks[0].rest_until = 0;
    world.find_country("aaa")->government.political_capital = 5.0;
    GSG_EXPECT(gsg::start_operation(world, "aaa", "bbb", SpyOp::Sabotage).done);
    run_days(world, static_cast<int>(EspionageParams::k_op_days));
    traced = world.espionage().reports.back().traced;
  }
  GSG_EXPECT(traced);
  GSG_EXPECT(gsg::spy_reach(world, "aaa", "bbb") < 0.3);
  GSG_EXPECT(world.relation_between("aaa", "bbb") < -0.2);
  GSG_EXPECT(gsg::standing_of(world, "aaa") < -0.1);
  EspionageParams::k_works_base = works;
  EspionageParams::k_traced_quiet = quiet;
  EspionageParams::k_traced_loud = loud;
  EspionageParams::k_found_month = found;
}

GSG_TEST(espionage_one_theft_at_a_time) {
  auto world = make_world();
  for (const char* id : {"bbb", "ccc"}) {
    world.find_country(id)->inertia.industrial_depth = 0.7;
    gsg::SpyNetwork n;
    n.owner = "aaa";
    n.target = id;
    n.reach = 0.6;
    world.espionage().networks.push_back(n);
  }
  world.find_country("aaa")->government.political_capital = 5.0;
  GSG_EXPECT(option(world, SpyOp::StealTechnology).available);
  // While agents elsewhere are at it.
  world.espionage().networks[1].op = SpyOp::StealTechnology;
  GSG_EXPECT(option(world, SpyOp::StealTechnology).why_not.starts_with("Already stealing"));
  world.espionage().networks[1].op = SpyOp::None;
  // And for a year after one worked, whoever it was taken from.
  const auto day = world.forces().day();
  world.espionage().reports.push_back(
      {day, "aaa", "ccc", SpyEvent::Worked, SpyOp::StealTechnology, false, {}});
  GSG_EXPECT(option(world, SpyOp::StealTechnology).why_not.starts_with("Still learning"));
  GSG_EXPECT(option(world, SpyOp::Sabotage).available);
  world.forces().set_counters(1, 1, day + EspionageParams::k_steal_learn_days);
  GSG_EXPECT(option(world, SpyOp::StealTechnology).available);
}

GSG_TEST(espionage_warns_before_a_crisis) {
  auto world = make_world();
  world.forces().grievances().push_back({"bbb", "aaa", gsg::WarReason::BorderHostility, 0.5});
  GSG_EXPECT(!gsg::spy_insight(world, "aaa", "bbb").sees);
  GSG_EXPECT(gsg::start_network(world, "aaa", "bbb").done);
  world.espionage().networks[0].reach = 0.3;
  auto view = gsg::spy_insight(world, "aaa", "bbb");
  GSG_EXPECT(view.sees && view.case_against == 0.5 && view.days_to_crisis == 60);
  GSG_EXPECT(!view.spies_on_us);
  GSG_EXPECT(gsg::start_network(world, "bbb", "aaa").done);
  GSG_EXPECT(gsg::spy_insight(world, "aaa", "bbb").spies_on_us);
  // Once it is a crisis it is no secret.
  world.forces().crises().push_back({1, "bbb", "aaa", gsg::WarReason::BorderHostility, 1, 61, 1.0});
  GSG_EXPECT(gsg::spy_insight(world, "aaa", "bbb").case_against == 0.0);
}

GSG_TEST(espionage_master_service_is_a_milestone_that_lasts) {
  auto world = make_world();
  GSG_EXPECT(gsg::start_network(world, "aaa", "bbb").done);
  world.espionage().services[0].skill = EspionageParams::k_master_up - 1e-5;
  world.espionage().networks[0].reach = 0.5;
  const double before = option(world, SpyOp::Sabotage).traced;
  run_days(world, 5);
  GSG_EXPECT(gsg::master_service(world, "aaa"));
  GSG_EXPECT(option(world, SpyOp::Sabotage).traced < 0.6 * before);
  const auto& news = world.espionage().reports;
  GSG_EXPECT(std::count_if(news.begin(), news.end(), [](const auto& r) {
               return r.event == SpyEvent::BecameMaster;
             }) == 1);
  // It outlives a few idle years, not neglect for ever.
  GSG_EXPECT(gsg::stop_network(world, "aaa", "bbb").done);
  run_days(world, 4 * 365);
  GSG_EXPECT(gsg::master_service(world, "aaa"));
  run_days(world, 6 * 365);
  GSG_EXPECT(!gsg::master_service(world, "aaa"));
}

GSG_TEST(espionage_hostile_ai_spies_on_the_player_only) {
  auto world = make_world();
  (void)world.set_relation("bbb", "aaa", -0.4);
  (void)world.set_relation("bbb", "ccc", -0.9);
  run_days(world, static_cast<int>(EspionageParams::k_ai_first_day) - 5);
  GSG_EXPECT(world.espionage().networks.empty());
  run_days(world, 40);
  GSG_EXPECT(world.espionage().networks.size() == 1);
  GSG_EXPECT(world.espionage().networks[0].owner == "bbb" &&
             world.espionage().networks[0].target == "aaa");
  // It lets the network go once the quarrel is over.
  (void)world.set_relation("bbb", "aaa", 0.3);
  run_days(world, 31);
  GSG_EXPECT(!world.espionage().networks[0].active);
}

GSG_TEST(reputation_broken_promises_cost_standing_everywhere) {
  auto world = make_world();
  using A = gsg::DiploAction;
  GSG_EXPECT(gsg::form_alliance(world, "aaa", "bbb"));
  GSG_EXPECT(gsg::perform_diplomacy(world, "aaa", "bbb", A::LeaveAlliance).done);
  const double first = gsg::standing_of(world, "aaa");
  GSG_EXPECT(first < -0.1);
  // A country that was never touched trusts it less too.
  const auto view = gsg::assess_pair(world, "ccc", "aaa");
  GSG_EXPECT(view.stance < 0.0 && view.reason == gsg::StanceReason::Reputation);
  // War with no cause at all costs more than walking out.
  GSG_EXPECT(gsg::judge_war(world, "aaa", "ccc") == Deed::AttackedUnprovoked);
  GSG_EXPECT(gsg::perform_diplomacy(world, "aaa", "ccc", A::DeclareWar).done);
  GSG_EXPECT(gsg::standing_of(world, "aaa") < 2.0 * first);
  GSG_EXPECT(gsg::standing_record(world, "aaa")->deed == Deed::AttackedUnprovoked);
  // It comes back, over years.
  const double low = gsg::standing_of(world, "aaa");
  for (int d = 0; d < 365; ++d) gsg::apply_reputation_day(world);
  GSG_EXPECT(gsg::standing_of(world, "aaa") > low && gsg::standing_of(world, "aaa") < 0.8 * low);
  for (int d = 0; d < 365 * 20; ++d) gsg::apply_reputation_day(world);
  GSG_EXPECT(world.reputation().records.empty());
}

GSG_TEST(reputation_war_with_cause_is_not_held_against_anyone) {
  auto world = make_world();
  world.forces().crises().push_back({1, "bbb", "aaa", gsg::WarReason::BorderHostility, 1, 61, 1.0});
  GSG_EXPECT(gsg::judge_war(world, "aaa", "bbb") == Deed::Count);
  (void)world.set_relation("aaa", "ccc", -0.6);
  GSG_EXPECT(gsg::judge_war(world, "aaa", "ccc") == Deed::Count);
  (void)world.set_relation("aaa", "ccc", 0.4);
  GSG_EXPECT(world.set_trade_pact("aaa", "ccc", true));
  GSG_EXPECT(gsg::judge_war(world, "aaa", "ccc") == Deed::AttackedPartner);
}

GSG_TEST(espionage_and_reputation_survive_a_save) {
  gsg::Simulation sim{};
  sim.world() = make_world();
  auto& world = sim.world();
  GSG_EXPECT(gsg::start_network(world, "aaa", "bbb").done);
  world.espionage().networks[0].reach = 0.5;
  GSG_EXPECT(gsg::start_operation(world, "aaa", "bbb", SpyOp::StirUnrest).done);
  gsg::record_deed(world, "aaa", Deed::BrokeAlliance, "ccc");
  run_days(world, 20);
  const std::string text = gsg::serialize_simulation(sim);
  gsg::Simulation loaded{};
  gsg::deserialize_simulation(loaded, text);
  GSG_EXPECT(loaded.world().espionage() == world.espionage());
  GSG_EXPECT(loaded.world().reputation() == world.reputation());
  // And both play on alike, rolls included.
  run_days(world, 100);
  run_days(loaded.world(), 100);
  GSG_EXPECT(!world.espionage().reports.empty());
  GSG_EXPECT(loaded.world().espionage() == world.espionage());
}
