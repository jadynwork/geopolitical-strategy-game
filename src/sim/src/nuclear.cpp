// Nuclear weapons: arsenals, programs, deterrence and use (nuclear.hpp, D-052).
#include "gsg/sim/nuclear.hpp"

#include "gsg/sim/espionage.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/reputation.hpp"
#include "gsg/sim/settlement.hpp"
#include "gsg/sim/world_state.hpp"
#include "world_state_detail.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace gsg {

using namespace detail;

namespace {

using NP = NuclearParams;
using Kind = NuclearEventKind;

[[nodiscard]] std::string name_of(const WorldState& world, std::string_view id) {
  const auto* c = world.find_country(id);
  return c && !c->name.empty() ? c->name : std::string(id);
}

[[nodiscard]] Arsenal* arsenal_ptr(WorldState& world, std::string_view country) noexcept {
  for (auto& a : world.nuclear().arsenals) {
    if (a.country == country) return &a;
  }
  return nullptr;
}

Arsenal& arsenal_of(WorldState& world, std::string_view country) {
  if (auto* a = arsenal_ptr(world, country)) return *a;
  Arsenal fresh;
  fresh.country = std::string(country);
  world.nuclear().arsenals.push_back(std::move(fresh));
  return world.nuclear().arsenals.back();
}

void tell(WorldState& world, Kind kind, std::string_view country, std::string_view target = {},
          std::string_view region = {}) {
  auto& all = world.nuclear().events;
  all.push_back({world.forces().day(), kind, std::string(country), std::string(target),
                 std::string(region)});
  if (all.size() > NP::k_event_keep) all.erase(all.begin());
}

void sour(WorldState& world, std::string_view a, std::string_view b, double by) {
  (void)world.set_relation(a, b, world.relation_between(a, b) - by);
}

/// Nuclear powers and hostile countries take a new weapon badly.
void alarm(WorldState& world, std::string_view country) {
  std::vector<std::string> wary;
  for (const auto& c : world.countries()) {
    if (c.id == country || world.allied(c.id, country)) continue;
    if (nuclear_power(world, c.id) || world.relation_between(c.id, country) <= NP::k_ai_relation) {
      wary.push_back(c.id);
    }
  }
  for (const auto& id : wary) sour(world, id, country, NP::k_alarm_relation);
}

[[nodiscard]] double shield_from(double warheads) noexcept {
  return warheads < 1.0 ? 0.0 : warheads / (warheads + std::max(1e-6, NP::k_shield_half));
}

[[nodiscard]] double depth_of(const CountryState& c) noexcept {
  return clamp01(c.inertia.industrial_depth);
}

/// What a country can put behind a program: its industry and its size alike, so
/// neither a small rich country nor a big poor one is shut out.
[[nodiscard]] double base_of(const CountryState& c) noexcept {
  return 0.5 * (depth_of(c) + clamp01(c.inertia.mass));
}

[[nodiscard]] double program_rate(const CountryState& c) noexcept {
  return std::max(0.0, NP::k_program_rate) * (0.5 + base_of(c));
}

/// Take a day's share of a yearly cost. False when the treasury can't.
[[nodiscard]] bool pay(CountryState& c, double yearly) noexcept {
  const double cost = std::max(0.0, yearly) / 365.0;
  if (c.treasury < cost) return false;
  c.treasury -= cost;
  return true;
}

/// Use weapons on the target's largest industrial region. Returns its id.
std::string hit(WorldState& world, std::string_view from, std::string_view to) {
  auto* a = arsenal_ptr(world, from);
  auto* enemy = world.find_country(to);
  if (!a || !enemy) return {};
  a->warheads = std::max(0.0, a->warheads - NP::k_strike_warheads);
  if (a->warheads < 1.0) a->warheads = 0.0;
  RegionState* mark = nullptr;
  double most = -1.0;
  for (auto& r : world.regions()) {
    // Never the same ruins twice while anything else stands.
    const double value = r.gdp * std::max(0.0, r.population) * (1.05 - clamp01(r.war_damage));
    if (r.country == to && value > most) {
      most = value;
      mark = &r;
    }
  }
  enemy->army_strength *= 1.0 - clamp01(NP::k_strike_army);
  enemy->inertia.war_exhaustion =
      clamp01(enemy->inertia.war_exhaustion + NP::k_strike_exhaustion);
  if (!mark) return {};
  mark->population *= 1.0 - clamp01(NP::k_strike_people);
  mark->war_damage = 1.0;
  mark->unrest = clamp01(std::max(mark->unrest, 0.6));
  return mark->id;
}

void ai_month(WorldState& world) {
  const std::string player = world.player_country();
  if (player.empty()) return;
  const std::uint64_t day = world.forces().day();
  const auto* mine = find_arsenal(world, player);
  // What the player has shown the world: weapons of its own making or use.
  const bool feared =
      std::any_of(world.nuclear().events.begin(), world.nuclear().events.end(),
                  [&](const NuclearEvent& e) { return e.country == player && e.kind != Kind::Disarmed; }) ||
      (mine && mine->posture == NuclearPosture::BuildUp);
  std::size_t programs = 0;
  for (const auto& a : world.nuclear().arsenals) {
    if (a.pursuing && a.country != player) ++programs;
  }
  std::string next;
  double deepest = -1.0;
  std::vector<std::string> warn;
  std::vector<std::string> strike;
  std::vector<std::pair<std::string, NuclearPosture>> posture;
  for (const auto& c : world.countries()) {
    if (c.id == player) continue;
    const auto* a = find_arsenal(world, c.id);
    const bool hostile = !world.allied(c.id, player) &&
                         (world.at_war(c.id, player) ||
                          world.relation_between(c.id, player) <= NP::k_ai_relation);
    if (a && a->warheads >= 1.0) {
      const bool race = hostile && mine && mine->posture == NuclearPosture::BuildUp;
      const auto want = race ? NuclearPosture::BuildUp : NuclearPosture::Hold;
      if (a->posture != want) posture.emplace_back(c.id, want);
      if (world.at_war(c.id, player)) {
        if (seeded_roll({c.id, player, "last resort"}, day) < strike_risk(world, c.id)) {
          strike.push_back(c.id);
        } else if (overrun_share(world, c.id, player) >= NP::k_last_warn &&
                   warning_blocked(world, c.id, player).empty()) {
          warn.push_back(c.id);
        }
      }
      continue;
    }
    if (hostile && feared && !(a && a->pursuing) && base_of(c) > deepest &&
        program_blocked(world, c.id).empty()) {
      deepest = base_of(c);
      next = c.id;
    }
  }
  for (const auto& [id, want] : posture) arsenal_of(world, id).posture = want;
  for (const auto& id : warn) (void)issue_warning(world, id, player);
  for (const auto& id : strike) (void)launch_strike(world, id, player);
  if (!next.empty() && programs < NP::k_ai_max_programs) (void)start_program(world, next);
}

} // namespace

std::vector<StartingArsenal> default_starting_arsenals() {
  // Military stockpiles in 2026: data/world/rules/arsenals.csv has the source.
  return {{"RUS", 4400.0}, {"USA", 3700.0}, {"CHN", 620.0}, {"FRA", 290.0}, {"GBR", 225.0},
          {"IND", 190.0},  {"PAK", 170.0},  {"ISR", 90.0},  {"PRK", 60.0}};
}

void seed_arsenals(WorldState& world) {
  world.nuclear() = {};
  for (const auto& s : starting_arsenals()) {
    if (world.find_country(s.country)) arsenal_of(world, s.country).warheads = s.warheads;
  }
}

const Arsenal* find_arsenal(const WorldState& world, std::string_view country) noexcept {
  for (const auto& a : world.nuclear().arsenals) {
    if (a.country == country) return &a;
  }
  return nullptr;
}

double warheads_of(const WorldState& world, std::string_view country) noexcept {
  const auto* a = find_arsenal(world, country);
  return a ? a->warheads : 0.0;
}

bool nuclear_power(const WorldState& world, std::string_view country) noexcept {
  return warheads_of(world, country) >= 1.0;
}

NuclearShield nuclear_shield(const WorldState& world, std::string_view country,
                             std::string_view attacker) noexcept {
  NuclearShield best;
  for (const auto& a : world.nuclear().arsenals) {
    if (a.warheads < 1.0 || a.country == attacker) continue;
    const bool own = a.country == country;
    // An ally of both sides protects neither from the other.
    if (!own && (!world.allied(a.country, country) || world.allied(a.country, attacker))) continue;
    const bool warned = !attacker.empty() &&
                        std::any_of(world.nuclear().warnings.begin(), world.nuclear().warnings.end(),
                                    [&](const NuclearWarning& w) {
                                      return w.from == a.country && w.to == attacker;
                                    });
    const double s = shield_from(a.warheads) * (own ? 1.0 : clamp01(NP::k_umbrella)) +
                     (warned ? NP::k_warning_shield : 0.0);
    if (s > best.strength) best = {s, a.country, warned};
  }
  return best;
}

std::string program_blocked(const WorldState& world, std::string_view country) {
  const auto* c = world.find_country(country);
  if (!c) return "Not possible right now";
  const auto* a = find_arsenal(world, country);
  if (a && a->warheads >= 1.0) return "You already have nuclear weapons";
  if (a && a->pursuing) return "The program is under way";
  if (base_of(*c) < NP::k_program_base) return "Needs a bigger industry";
  if (c->government.political_capital < NP::k_program_capital) {
    return "Not enough political capital";
  }
  if (c->treasury < program_cost(world, country)) return "Your treasury is too low";
  return {};
}

NuclearResult start_program(WorldState& world, std::string_view country) {
  NuclearResult res;
  res.message = program_blocked(world, country);
  if (!res.message.empty()) return res;
  world.find_country(country)->government.political_capital -= NP::k_program_capital;
  arsenal_of(world, country).pursuing = true;
  res.done = true;
  res.message = "Work on a nuclear weapon has begun in secret";
  return res;
}

NuclearResult stop_program(WorldState& world, std::string_view country) {
  NuclearResult res;
  auto* a = arsenal_ptr(world, country);
  if (!a || !a->pursuing) {
    res.message = "There is no program to stop";
    return res;
  }
  a->pursuing = false;
  res.done = true;
  res.message = "The nuclear program has stopped";
  return res;
}

double program_cost(const WorldState& world, std::string_view country) {
  return NP::k_program_gdp_share * std::max(0.0, world.national_gdp(country));
}

double program_years_left(const WorldState& world, std::string_view country) {
  const auto* c = world.find_country(country);
  const auto* a = find_arsenal(world, country);
  if (!c || !a || !a->pursuing) return 0.0;
  const double rate = program_rate(*c);
  return rate > 0.0 ? (1.0 - a->program) / rate : 0.0;
}

double build_up_cost(const WorldState& world, std::string_view country) {
  return NP::k_build_gdp_share * std::max(0.0, world.national_gdp(country));
}

double build_up_rate(const WorldState& world, std::string_view country) {
  const auto* c = world.find_country(country);
  return c ? NP::k_build_rate * depth_of(*c) * (0.1 + 0.9 * clamp01(c->inertia.mass)) : 0.0;
}

double exposure_chance(const WorldState& world, std::string_view country) {
  const auto* a = find_arsenal(world, country);
  if (!a || !a->pursuing || a->exposed) return 0.0;
  double chance = NP::k_expose_base + NP::k_expose_progress * clamp01(a->program);
  for (const auto& n : world.espionage().networks) {
    if (n.target == country && n.reach >= EspionageParams::k_reach_warn) {
      chance += NP::k_expose_spies;
    }
  }
  return clamp01(chance);
}

NuclearResult set_posture(WorldState& world, std::string_view country, NuclearPosture posture) {
  NuclearResult res;
  auto* a = arsenal_ptr(world, country);
  auto* c = world.find_country(country);
  if (!a || !c || a->warheads < 1.0 || posture >= NuclearPosture::Count || a->posture == posture) {
    res.message = "Not possible right now";
    return res;
  }
  if (posture == NuclearPosture::Reduce) {
    if (c->government.political_capital < NP::k_reduce_capital) {
      res.message = "Not enough political capital";
      return res;
    }
    c->government.political_capital -= NP::k_reduce_capital;
  }
  a->posture = posture;
  res.done = true;
  res.message = posture == NuclearPosture::BuildUp  ? "New warheads are being built"
                : posture == NuclearPosture::Reduce ? "The arsenal is being cut"
                                                    : "The arsenal stays as it is";
  return res;
}

std::string warning_blocked(const WorldState& world, std::string_view from, std::string_view to) {
  const auto* me = world.find_country(from);
  if (!me || !world.find_country(to) || from == to) return "Not possible right now";
  if (!nuclear_power(world, from)) return "Needs nuclear weapons";
  if (world.allied(from, to)) return "They are your ally";
  for (const auto& w : world.nuclear().warnings) {
    if (w.from == from && w.to == to) {
      const auto day = world.forces().day();
      const auto left = w.until > day ? w.until - day : 0;
      return "They are warned for " + std::to_string(left) + (left == 1 ? " day" : " days");
    }
  }
  if (me->government.political_capital < NP::k_warn_capital) return "Not enough political capital";
  return {};
}

NuclearResult issue_warning(WorldState& world, std::string_view from, std::string_view to) {
  NuclearResult res;
  res.message = warning_blocked(world, from, to);
  if (!res.message.empty()) return res;
  world.find_country(from)->government.political_capital -= NP::k_warn_capital;
  world.nuclear().warnings.push_back(
      {std::string(from), std::string(to), world.forces().day() + NP::k_warn_days});
  sour(world, from, to, NP::k_warn_relation);
  if (world.at_war(from, to)) {
    auto& tired = world.find_country(to)->inertia.war_exhaustion;
    tired = clamp01(tired + NP::k_warn_exhaustion);
  }
  record_deed(world, from, Deed::NuclearThreat, to);
  tell(world, Kind::Warned, from, to);
  res.done = true;
  res.message = name_of(world, to) + " has been warned";
  return res;
}

std::string strike_blocked(const WorldState& world, std::string_view from, std::string_view to) {
  if (!world.find_country(from) || !world.find_country(to) || from == to) {
    return "Not possible right now";
  }
  if (!nuclear_power(world, from)) return "Needs nuclear weapons";
  if (!world.at_war(from, to)) return "Only in war";
  return {};
}

std::string_view strike_answer(const WorldState& world, std::string_view from,
                               std::string_view to) noexcept {
  if (nuclear_power(world, to)) return find_arsenal(world, to)->country;
  const auto cover = nuclear_shield(world, to, from);
  // The player decides for itself whether to go to nuclear war for an ally.
  return cover.backer == world.player_country() ? std::string_view{} : cover.backer;
}

NuclearResult launch_strike(WorldState& world, std::string_view from, std::string_view to) {
  NuclearResult res;
  res.message = strike_blocked(world, from, to);
  if (!res.message.empty()) return res;
  const std::string first(from);
  const std::string victim(to);
  const std::string answer(strike_answer(world, from, to));

  const std::string region = hit(world, first, victim);
  tell(world, Kind::Struck, first, victim, region);
  if (!answer.empty()) {
    const std::string ruin = hit(world, answer, first);
    tell(world, Kind::Answered, answer, first, ruin);
  }

  // Nobody stands by whoever went first.
  std::vector<std::string> all;
  for (const auto& c : world.countries()) {
    if (c.id != first) all.push_back(c.id);
  }
  for (const auto& id : all) {
    (void)world.set_alliance(first, id, false);
    (void)world.set_trade_pact(first, id, false);
    sour(world, first, id, NP::k_strike_relation);
  }
  record_deed(world, first, Deed::NuclearUse, victim);
  if (auto* a = arsenal_ptr(world, first)) a->exposed = true;
  std::string place;
  for (const auto& r : world.regions()) {
    if (r.id == region) place = r.name.empty() ? r.id : r.name;
  }
  res.done = true;
  res.message = answer.empty() ? place + " has been destroyed"
                               : place + " has been destroyed, and " + name_of(world, answer) +
                                     " has answered";
  return res;
}

double overrun_share(const WorldState& world, std::string_view country,
                     std::string_view occupier) {
  double lost = 0.0;
  double kept = 0.0;
  std::vector<std::string> taken;
  for (const auto& o : occupied_between(world, country, occupier)) {
    if (o.owner == country) taken.push_back(o.region);
  }
  for (const auto& r : world.regions()) {
    const double people = std::max(0.0, r.population);
    if (std::binary_search(taken.begin(), taken.end(), r.id)) lost += people;
    else if (r.country == country) kept += people;
  }
  return lost + kept > 0.0 ? lost / (lost + kept) : 0.0;
}

double strike_risk(const WorldState& world, std::string_view country) {
  const std::string& player = world.player_country();
  if (player.empty() || country == player || !nuclear_power(world, country) ||
      !world.at_war(country, player)) {
    return 0.0;
  }
  const double share = overrun_share(world, country, player);
  double risk = NP::k_last_chance *
                clamp01((share - NP::k_last_from) / std::max(1e-6, NP::k_last_span));
  if (nuclear_shield(world, player, country).strength >= 0.5) risk *= NP::k_last_deterred;
  return clamp01(risk);
}

void apply_nuclear_day(WorldState& world) noexcept {
  try {
    auto& state = world.nuclear();
    const std::uint64_t day = world.forces().day();
    std::erase_if(state.warnings, [&](const NuclearWarning& w) { return day >= w.until; });
    const bool month = day % NP::k_month_days == 0;
    if (month) ai_month(world);

    // Events change relations and records, not this list, but read by index:
    // the AI may have added to it.
    for (std::size_t i = 0; i < state.arsenals.size(); ++i) {
      auto& a = state.arsenals[i];
      auto* c = world.find_country(a.country);
      if (!c) {
        a = {a.country, 0.0, NuclearPosture::Hold, 0.0, false, false};
        continue;
      }
      if (a.warheads >= 1.0) {
        if (a.posture == NuclearPosture::BuildUp && pay(*c, build_up_cost(world, a.country))) {
          a.warheads += build_up_rate(world, a.country) / 365.0;
        } else if (a.posture == NuclearPosture::Reduce) {
          a.warheads -= (NP::k_reduce_rate * a.warheads + 1.0) / 365.0;
          if (month && standing_of(world, a.country) < NP::k_reduce_standing_cap) {
            record_deed(world, a.country, Deed::CutArsenal, {});
          }
          if (a.warheads < 1.0) {
            a = {a.country, 0.0, NuclearPosture::Hold, 0.0, false, false};
            tell(world, Kind::Disarmed, a.country);
          }
        }
        continue;
      }
      if (!a.pursuing) {
        a.program = std::max(0.0, a.program - NP::k_program_fade / 365.0);
        continue;
      }
      if (pay(*c, program_cost(world, a.country))) {
        a.program = clamp01(a.program + program_rate(*c) / 365.0);
      }
      if (month && seeded_roll({a.country, "exposed"}, day) < exposure_chance(world, a.country)) {
        a.exposed = true;
        alarm(world, a.country);
        record_deed(world, a.country, Deed::SecretWeapons, {});
        tell(world, Kind::Exposed, a.country);
      }
      if (a.program >= 1.0) {
        a.pursuing = false;
        a.program = 0.0;
        a.exposed = true;
        a.warheads = NP::k_first_warheads;
        a.posture = NuclearPosture::BuildUp;
        alarm(world, a.country);
        record_deed(world, a.country, Deed::BuiltWeapons, {});
        tell(world, Kind::Armed, a.country);
      }
    }
    std::erase_if(state.arsenals, [](const Arsenal& a) {
      return a.warheads < 1.0 && !a.pursuing && !(a.program > 0.0);
    });
  } catch (...) {
    // Out of memory: keep the day, lose the news.
  }
}

std::string nuclear_event_text(const WorldState& world, const NuclearEvent& e,
                               std::string_view viewer) {
  const bool mine = e.country == viewer;
  const std::string who = mine ? "You" : name_of(world, e.country);
  const std::string whom = e.target == viewer ? "you" : name_of(world, e.target);
  std::string place;
  for (const auto& r : world.regions()) {
    if (r.id == e.region) place = r.name.empty() ? r.id : r.name;
  }
  if (place.empty()) place = whom;
  switch (e.kind) {
    case Kind::Exposed:
      return mine ? "The world has found out about your nuclear program"
                  : who + " is building a nuclear weapon in secret";
    case Kind::Armed: return who + (mine ? " now have" : " now has") + " nuclear weapons";
    case Kind::Warned: return who + " threatened " + whom + " with nuclear weapons";
    case Kind::Struck: return who + " used nuclear weapons on " + place;
    case Kind::Answered: return who + " answered with nuclear weapons on " + place;
    case Kind::Disarmed: return who + " gave up " + (mine ? "your" : "its") + " nuclear weapons";
    case Kind::Count: break;
  }
  return {};
}

} // namespace gsg
