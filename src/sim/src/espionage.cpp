// Spy networks, what they see and do (espionage.hpp, D-051).
#include "gsg/sim/espionage.hpp"

#include "gsg/sim/forces.hpp"
#include "gsg/sim/reputation.hpp"
#include "gsg/sim/world_state.hpp"
#include "world_state_detail.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace gsg {

using namespace detail;

namespace {

using SP = EspionageParams;
using FP = ForcesParams;

[[nodiscard]] std::string name_of(const WorldState& world, std::string_view id) {
  const auto* c = world.find_country(id);
  return c && !c->name.empty() ? c->name : std::string(id);
}

/// "Russia's", "the United States'".
[[nodiscard]] std::string possessive(const std::string& name) {
  return name + (name.ends_with('s') ? "'" : "'s");
}

[[nodiscard]] SpyNetwork* network_ptr(WorldState& world, std::string_view owner,
                                      std::string_view target) noexcept {
  for (auto& n : world.espionage().networks) {
    if (n.owner == owner && n.target == target) return &n;
  }
  return nullptr;
}

[[nodiscard]] double starting_skill(const CountryState& c) noexcept {
  const double trust = c.inertia.seeded ? c.inertia.institutional_trust : c.approval;
  return clamp01(SP::k_skill_base + SP::k_skill_trust * clamp01(trust));
}

/// The level an idle service never falls under.
[[nodiscard]] double skill_floor(const CountryState& c) noexcept {
  const double trust = c.inertia.seeded ? c.inertia.anchor[1] : c.approval;
  return clamp01(SP::k_skill_base + SP::k_skill_trust * clamp01(trust));
}

[[nodiscard]] SpyService& service_of(WorldState& world, const CountryState& c) {
  auto& all = world.espionage().services;
  for (auto& s : all) {
    if (s.country == c.id) return s;
  }
  all.push_back({c.id, starting_skill(c), false});
  return all.back();
}

void report(WorldState& world, SpyReport r) {
  auto& all = world.espionage().reports;
  r.day = world.forces().day();
  all.push_back(std::move(r));
  if (all.size() > SP::k_report_keep) all.erase(all.begin());
}

void gain_skill(WorldState& world, const CountryState& c, double gain) {
  auto& s = service_of(world, c);
  s.skill = clamp01(s.skill + gain);
  if (!s.master && s.skill >= SP::k_master_up) {
    s.master = true;
    report(world, {0, c.id, {}, SpyEvent::BecameMaster, SpyOp::None, false, {}});
  } else if (s.master && s.skill < SP::k_master_down) {
    s.master = false;
  }
}

[[nodiscard]] bool loud(SpyOp op) noexcept {
  return op == SpyOp::Sabotage || op == SpyOp::StirUnrest;
}

/// The region an operation goes for: the biggest industry, or the angriest
/// people. Null when the target holds no ground of its own.
[[nodiscard]] RegionState* mark_of(WorldState& world, std::string_view target, SpyOp op) {
  RegionState* best = nullptr;
  double most = -1.0;
  for (auto& r : world.regions()) {
    if (r.country != target || r.rebelling) continue;
    const double value =
        op == SpyOp::Sabotage ? r.gdp * std::max(0.0, r.population) : r.unrest;
    if (value > most) {
      most = value;
      best = &r;
    }
  }
  return best;
}

/// What `target` holds against `owner`, open crisis or not.
[[nodiscard]] double case_of(const WorldState& world, std::string_view target,
                             std::string_view owner) noexcept {
  double most = 0.0;
  for (const auto& g : world.forces().grievances()) {
    if (g.aggressor == target && g.target == owner) most = std::max(most, g.value);
  }
  for (const auto& c : world.forces().crises()) {
    if (c.aggressor == target && c.target == owner) most = std::max(most, c.grievance);
  }
  return most;
}

/// Why `owner` has no use for another theft yet. Empty when it has.
[[nodiscard]] std::string theft_blocked(const WorldState& world, std::string_view owner,
                                        std::string_view target) {
  const std::uint64_t day = world.forces().day();
  for (const auto& n : world.espionage().networks) {
    if (n.owner == owner && n.target != target && n.op == SpyOp::StealTechnology) {
      return "Already stealing from " + name_of(world, n.target);
    }
  }
  for (const auto& r : world.espionage().reports) {
    if (r.owner == owner && r.op == SpyOp::StealTechnology && r.event == SpyEvent::Worked &&
        day < r.day + SP::k_steal_learn_days) {
      const auto left = r.day + SP::k_steal_learn_days - day;
      return "Still learning from the last theft, " + std::to_string(left) +
             (left == 1 ? " day" : " days");
    }
  }
  return {};
}

[[nodiscard]] double technology_gap(const CountryState& me, const CountryState& them) noexcept {
  return them.inertia.industrial_depth - me.inertia.industrial_depth;
}

void sour(WorldState& world, std::string_view a, std::string_view b, double by) {
  (void)world.set_relation(a, b, world.relation_between(a, b) - by);
}

/// The operation is over: roll, apply, and count the cost of being traced.
void finish_operation(WorldState& world, SpyNetwork& n) {
  const SpyOp op = std::exchange(n.op, SpyOp::None);
  const std::uint64_t day = world.forces().day();
  n.op_ends = 0;
  n.rest_until = day + SP::k_op_rest_days;
  auto* me = world.find_country(n.owner);
  auto* them = world.find_country(n.target);
  if (!me || !them) return;
  SpyOpOption odds;
  for (const auto& o : spy_options(world, n.owner, n.target)) {
    if (o.op == op) odds = o;
  }
  SpyReport r{0, n.owner, n.target, SpyEvent::Failed, op, false, {}};
  if (seeded_roll({n.owner, n.target, "works"}, day) < odds.works) {
    r.event = SpyEvent::Worked;
    switch (op) {
      case SpyOp::StealTechnology:
        me->inertia.industrial_depth = clamp01(
            me->inertia.industrial_depth +
            std::min(SP::k_steal_max, SP::k_steal_share * std::max(0.0, technology_gap(*me, *them))));
        break;
      case SpyOp::LeakPlans: {
        auto& f = world.forces();
        for (auto& g : f.grievances()) {
          if (g.aggressor == n.target && g.target == n.owner) {
            g.value = std::max(0.0, g.value - SP::k_leak_relief);
          }
        }
        for (auto& c : f.crises()) {
          if (c.aggressor == n.target && c.target == n.owner) {
            c.grievance = std::max(0.0, c.grievance - SP::k_leak_relief);
          }
        }
        std::erase_if(f.grievances(), [](const Grievance& g) { return !(g.value > 0.0); });
        break;
      }
      case SpyOp::Sabotage:
        // A weapons program is the first thing to go for (nuclear.hpp).
        for (auto& a : world.nuclear().arsenals) {
          if (a.country == n.target && a.pursuing) {
            a.program = std::max(0.0, a.program - NuclearParams::k_sabotage_setback);
          }
        }
        if (auto* region = mark_of(world, n.target, op)) {
          region->war_damage = clamp01(region->war_damage + SP::k_sabotage_damage);
          region->materials *= 1.0 - clamp01(SP::k_sabotage_stock);
          r.region = region->id;
        }
        break;
      case SpyOp::StirUnrest:
        if (auto* region = mark_of(world, n.target, op)) {
          region->unrest = clamp01(region->unrest + SP::k_unrest_push);
          r.region = region->id;
        }
        break;
      case SpyOp::None:
      case SpyOp::Count: break;
    }
    gain_skill(world, *me, SP::k_skill_per_success);
  }
  if (seeded_roll({n.owner, n.target, "traced"}, day) < odds.traced) {
    r.traced = true;
    n.reach *= SP::k_caught_reach;
    sour(world, n.owner, n.target,
         loud(op) ? SP::k_traced_relation_loud : SP::k_traced_relation_quiet);
    record_deed(world, n.owner, loud(op) ? Deed::SabotageCaught : Deed::SpiesCaught, n.target);
  }
  report(world, std::move(r));
}

/// Hostile AI countries turn their eyes on the player, by the player's rules.
void ai_month(WorldState& world) {
  const std::string player = world.player_country();
  const std::uint64_t day = world.forces().day();
  if (player.empty() || day < SP::k_ai_first_day) return;
  const auto wants = [&](const CountryState& c) {
    return world.at_war(c.id, player) || case_of(world, c.id, player) > 0.0 ||
           (!world.allied(c.id, player) &&
            world.relation_between(c.id, player) <= SP::k_ai_relation);
  };
  std::size_t open = 0;
  for (const auto& n : world.espionage().networks) {
    if (n.target == player && n.active) ++open;
  }
  // The biggest rival first.
  const CountryState* next = nullptr;
  for (const auto& c : world.countries()) {
    if (c.id == player) continue;
    const auto* n = find_network(world, c.id, player);
    if (n && n->active) {
      if (!wants(c)) {
        (void)stop_network(world, c.id, player);
        continue;
      }
      // The harshest thing its quarrel calls for.
      std::vector<SpyOp> plan;
      if (world.at_war(c.id, player)) plan = {SpyOp::Sabotage, SpyOp::StirUnrest};
      else if (country_personality(c) == GovernmentPersonality::militarist) {
        plan = {SpyOp::StirUnrest, SpyOp::StealTechnology};
      } else {
        plan = {SpyOp::StealTechnology};
      }
      for (const SpyOp op : plan) {
        if (start_operation(world, c.id, player, op).done) break;
      }
    } else if (wants(c) && (!next || c.inertia.mass > next->inertia.mass)) {
      next = &c;
    }
  }
  if (next && open < SP::k_ai_max_on_player) {
    (void)start_network(world, next->id, player);
  }
}

} // namespace

std::string_view spy_op_name(SpyOp op) noexcept {
  switch (op) {
    case SpyOp::StealTechnology: return "Steal technology";
    case SpyOp::LeakPlans: return "Leak their war plans";
    case SpyOp::Sabotage: return "Sabotage industry";
    case SpyOp::StirUnrest: return "Stir up unrest";
    case SpyOp::None:
    case SpyOp::Count: break;
  }
  return "";
}

double spy_skill(const WorldState& world, std::string_view country) {
  for (const auto& s : world.espionage().services) {
    if (s.country == country) return s.skill;
  }
  const auto* c = world.find_country(country);
  return c ? starting_skill(*c) : 0.0;
}

bool master_service(const WorldState& world, std::string_view country) noexcept {
  for (const auto& s : world.espionage().services) {
    if (s.country == country) return s.master;
  }
  return false;
}

double spy_guard(const WorldState& world, std::string_view country) {
  const auto* c = world.find_country(country);
  if (!c) return 0.05;
  const double trust = c->inertia.seeded ? c->inertia.institutional_trust : c->approval;
  const double watch = c->politics.regime == Regime::Autocracy ? 1.0
                       : c->politics.regime == Regime::Hybrid  ? 0.5
                                                               : 0.0;
  return std::clamp(SP::k_guard_base + SP::k_guard_autocracy * watch +
                        SP::k_guard_policing * clamp01(c->policing_spending) +
                        SP::k_guard_trust * clamp01(trust) +
                        SP::k_guard_skill * spy_skill(world, country) -
                        SP::k_guard_corruption * clamp01(c->corruption),
                    0.05, 0.95);
}

int max_networks(const WorldState& world, std::string_view country) noexcept {
  const auto* c = world.find_country(country);
  return c ? 1 + static_cast<int>(std::lround(SP::k_slots_mass * clamp01(c->inertia.mass))) : 0;
}

int running_networks(const WorldState& world, std::string_view country) noexcept {
  int count = 0;
  for (const auto& n : world.espionage().networks) {
    if (n.owner == country && n.active) ++count;
  }
  return count;
}

const SpyNetwork* find_network(const WorldState& world, std::string_view owner,
                               std::string_view target) noexcept {
  for (const auto& n : world.espionage().networks) {
    if (n.owner == owner && n.target == target) return &n;
  }
  return nullptr;
}

double spy_reach(const WorldState& world, std::string_view owner,
                 std::string_view target) noexcept {
  const auto* n = find_network(world, owner, target);
  return n ? n->reach : 0.0;
}

double reach_ceiling(const WorldState& world, std::string_view owner, std::string_view target) {
  return std::clamp(SP::k_ceiling_base + SP::k_ceiling_skill * spy_skill(world, owner) -
                        SP::k_ceiling_guard * spy_guard(world, target),
                    0.05, 1.0);
}

double network_cost(const WorldState& world, std::string_view owner) {
  return SP::k_network_gdp_share * std::max(0.0, world.national_gdp(owner));
}

SpyResult start_network(WorldState& world, std::string_view owner, std::string_view target) {
  SpyResult res;
  const auto* me = world.find_country(owner);
  const auto* them = world.find_country(target);
  if (!me || !them || me == them) {
    res.message = "Not possible right now";
    return res;
  }
  auto* n = network_ptr(world, owner, target);
  if (n && n->active) {
    res.message = "You already have a network there";
    return res;
  }
  if (running_networks(world, owner) >= max_networks(world, owner)) {
    res.message = "Your service cannot run another network";
    return res;
  }
  if (n) {
    n->active = true;
  } else {
    SpyNetwork fresh;
    fresh.owner = me->id;
    fresh.target = them->id;
    world.espionage().networks.push_back(std::move(fresh));
  }
  (void)service_of(world, *me);
  res.done = true;
  res.message = "Building a network in " + name_of(world, target);
  return res;
}

SpyResult stop_network(WorldState& world, std::string_view owner, std::string_view target) {
  SpyResult res;
  auto* n = network_ptr(world, owner, target);
  if (!n || !n->active) {
    res.message = "You have no network there";
    return res;
  }
  n->active = false;
  n->op = SpyOp::None;
  n->op_ends = 0;
  res.done = true;
  res.message = "The network in " + name_of(world, target) + " will fade";
  return res;
}

std::vector<SpyOpOption> spy_options(const WorldState& world, std::string_view owner,
                                     std::string_view target) {
  std::vector<SpyOpOption> out;
  const auto* me = world.find_country(owner);
  const auto* them = world.find_country(target);
  if (!me || !them || me == them) return out;
  const auto* n = find_network(world, owner, target);
  const double reach = n ? n->reach : 0.0;
  const double skill = spy_skill(world, owner);
  const double guard = spy_guard(world, target);
  const std::uint64_t day = world.forces().day();
  for (const SpyOp op :
       {SpyOp::StealTechnology, SpyOp::LeakPlans, SpyOp::Sabotage, SpyOp::StirUnrest}) {
    SpyOpOption o;
    o.op = op;
    o.capital = SP::k_op_capital;
    o.money = SP::k_op_gdp_share * std::max(0.0, world.national_gdp(owner));
    o.works = std::clamp(SP::k_works_base + SP::k_works_reach * reach + SP::k_works_skill * skill -
                             SP::k_works_guard * guard,
                         0.05, 0.95);
    o.traced = std::clamp((loud(op) ? SP::k_traced_loud : SP::k_traced_quiet) +
                              SP::k_traced_guard * guard - SP::k_traced_skill * skill,
                          0.05, 0.95);
    if (master_service(world, owner)) o.traced *= SP::k_master_caught;
    const double need = loud(op) ? SP::k_reach_damage : SP::k_reach_steal;
    const std::string theft =
        op == SpyOp::StealTechnology ? theft_blocked(world, owner, target) : std::string();
    if (!n || !n->active) {
      o.why_not = "Needs a network";
    } else if (reach < need) {
      o.why_not = "Needs " + std::to_string(std::lround(need * 100.0)) + "% reach";
    } else if (op == SpyOp::StealTechnology && technology_gap(*me, *them) < SP::k_steal_min_gap) {
      o.why_not = "Their industry is no better";
    } else if (op == SpyOp::LeakPlans && !(case_of(world, target, owner) > 0.0)) {
      o.why_not = "They plan nothing against you";
    } else if (n->op != SpyOp::None) {
      o.why_not = "Your agents are busy";
    } else if (!theft.empty()) {
      o.why_not = theft;
    } else if (day < n->rest_until) {
      const auto left = n->rest_until - day;
      o.why_not = "Lying low, " + std::to_string(left) + (left == 1 ? " day" : " days");
    } else if (me->government.political_capital < o.capital) {
      o.why_not = "Not enough political capital";
    } else if (me->treasury < o.money) {
      o.why_not = "Your treasury is too low";
    }
    o.available = o.why_not.empty();
    out.push_back(std::move(o));
  }
  return out;
}

SpyResult start_operation(WorldState& world, std::string_view owner, std::string_view target,
                          SpyOp op) {
  SpyResult res;
  const auto options = spy_options(world, owner, target);
  const auto it = std::find_if(options.begin(), options.end(),
                               [&](const SpyOpOption& o) { return o.op == op; });
  if (it == options.end() || !it->available) {
    res.message = it == options.end() ? "Not possible right now" : it->why_not;
    return res;
  }
  auto* me = world.find_country(owner);
  auto* n = network_ptr(world, owner, target);
  me->government.political_capital -= it->capital;
  me->treasury -= it->money;
  n->op = op;
  n->op_ends = world.forces().day() + SP::k_op_days;
  res.done = true;
  res.message = "Your agents in " + name_of(world, target) + " are at work";
  return res;
}

SpyInsight spy_insight(const WorldState& world, std::string_view owner, std::string_view target) {
  SpyInsight s;
  if (spy_reach(world, owner, target) < SP::k_reach_warn) return s;
  s.sees = true;
  const auto* theirs = find_network(world, target, owner);
  s.spies_on_us = theirs && theirs->active;
  const auto& crises = world.forces().crises();
  if (std::any_of(crises.begin(), crises.end(), [&](const Crisis& c) {
        return c.aggressor == target && c.target == owner;
      })) {
    return s;
  }
  const double value = case_of(world, target, owner);
  if (!(value > 0.0)) return s;
  s.case_against = clamp01(value / FP::k_crisis_threshold);
  const double steps =
      std::ceil(std::max(0.0, FP::k_crisis_threshold - value) / FP::k_grievance_step);
  s.days_to_crisis = static_cast<std::uint64_t>(std::max(1.0, steps)) * FP::k_ai_period_days;
  return s;
}

void apply_espionage_day(WorldState& world) noexcept {
  try {
    const std::uint64_t day = world.forces().day();
    if (day % SP::k_month_days == 0) ai_month(world);
    auto& state = world.espionage();
    if (state.networks.empty() && state.services.empty()) return;

    for (auto& n : state.networks) {
      auto* me = world.find_country(n.owner);
      if (!me || !world.find_country(n.target)) {
        n.reach = 0.0;
        n.active = false;
        continue;
      }
      if (!n.active) {
        n.reach -= n.reach * SP::k_reach_fade / 365.0;
        continue;
      }
      const double cost = network_cost(world, n.owner) / 365.0;
      if (me->treasury >= cost) {
        me->treasury -= cost;
        const double gap = reach_ceiling(world, n.owner, n.target) - n.reach;
        n.reach = clamp01(n.reach + gap * SP::k_reach_rate / 365.0);
        gain_skill(world, *me,
                   SP::k_skill_gain / 365.0 * (1.0 - spy_skill(world, n.owner)) *
                       (1.5 - clamp01(me->inertia.mass)));
      } else {
        n.reach -= n.reach * SP::k_reach_fade / 365.0;  // unpaid agents drift off
      }
      if (n.op != SpyOp::None && day >= n.op_ends) finish_operation(world, n);
      // Checked on the network's own day of the month, so they do not all
      // fall together.
      if (day % SP::k_month_days ==
          static_cast<std::uint64_t>(seeded_roll({n.owner, n.target}, 0) * SP::k_month_days)) {
        double chance = SP::k_found_month * spy_guard(world, n.target) /
                        (0.5 + spy_skill(world, n.owner));
        if (master_service(world, n.owner)) chance *= SP::k_master_caught;
        if (n.reach > SP::k_reach_gone && seeded_roll({n.owner, n.target, "found"}, day) < chance) {
          n.reach *= SP::k_caught_reach;
          sour(world, n.owner, n.target, SP::k_found_relation);
          record_deed(world, n.owner, Deed::SpiesCaught, n.target);
          report(world, {0, n.owner, n.target, SpyEvent::NetworkFound, SpyOp::None, true, {}});
        }
      }
    }
    std::erase_if(state.networks, [](const SpyNetwork& n) {
      return !n.active && n.reach < SP::k_reach_gone;
    });

    for (auto& s : state.services) {
      const auto* c = world.find_country(s.country);
      if (!c || running_networks(world, s.country) > 0) continue;
      const double floor = std::min(s.skill, skill_floor(*c));
      s.skill = std::max(floor, s.skill - SP::k_skill_decay / 365.0);
      if (s.master && s.skill < SP::k_master_down) s.master = false;
    }
  } catch (...) {
    // Out of memory: the spies take the day off.
  }
}

std::string spy_report_text(const WorldState& world, const SpyReport& r,
                            std::string_view viewer) {
  const std::string owner = name_of(world, r.owner);
  const std::string target = name_of(world, r.target);
  std::string place;
  for (const auto& region : world.regions()) {
    if (region.id == r.region) place = region.name.empty() ? region.id : region.name;
  }
  if (viewer == r.owner) {
    switch (r.event) {
      case SpyEvent::BecameMaster: return "Yours is now a master intelligence service";
      case SpyEvent::NetworkFound: return target + " found your spy network";
      case SpyEvent::Failed:
        return "Your operation in " + target + " failed" + (r.traced ? " and was traced to you" : "");
      case SpyEvent::Worked: {
        std::string text;
        switch (r.op) {
          case SpyOp::StealTechnology: text = "Your agents stole technology from " + target; break;
          case SpyOp::LeakPlans: text = "Your agents leaked " + possessive(target) + " war plans"; break;
          case SpyOp::Sabotage: text = "Your agents sabotaged industry in " + place; break;
          case SpyOp::StirUnrest: text = "Your agents stirred up unrest in " + place; break;
          default: break;
        }
        return text + (r.traced ? ", but it was traced to you" : "");
      }
      case SpyEvent::Count: break;
    }
    return {};
  }
  if (viewer != r.target) return {};
  const std::string who = r.traced ? possessive(owner) + " agents" : "Unknown agents";
  switch (r.event) {
    case SpyEvent::NetworkFound: return "You found " + possessive(owner) + " spy network";
    case SpyEvent::Failed:
      return r.traced ? "You stopped an operation by " + possessive(owner) + " agents" : "";
    case SpyEvent::Worked:
      switch (r.op) {
        // A clean theft leaves no trace to report.
        case SpyOp::StealTechnology: return r.traced ? who + " stole your technology" : "";
        case SpyOp::LeakPlans: return "Your war plans were leaked" + (r.traced ? " by " + possessive(owner) + " agents" : std::string());
        case SpyOp::Sabotage: return who + " sabotaged industry in " + place;
        case SpyOp::StirUnrest: return who + " stirred up unrest in " + place;
        default: return {};
      }
    default: return {};
  }
}

} // namespace gsg
