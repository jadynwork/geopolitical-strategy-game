// How wars end: occupied land, peace terms and what they do (D-046).
#include "gsg/sim/settlement.hpp"

#include "gsg/sim/forces.hpp"
#include "gsg/sim/war_support.hpp"
#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <cstddef>
#include <unordered_map>
#include <utility>

namespace gsg {

namespace {

using SP = SettlementParams;

double clamp01(double v) noexcept { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

const Occupation* find_occupation(const ForcesState& f, std::string_view region) noexcept {
  for (const auto& o : f.occupations()) {
    if (o.region == region) return &o;
  }
  return nullptr;
}

void drop_occupation(ForcesState& f, std::string_view region) {
  std::erase_if(f.occupations(), [&](const Occupation& o) { return o.region == region; });
}

const RegionState* region_of(const WorldState& world, std::string_view id) noexcept {
  for (const auto& r : world.regions()) {
    if (r.id == id) return &r;
  }
  return nullptr;
}

bool has(const std::vector<std::string>& ids, std::string_view id) {
  return std::find(ids.begin(), ids.end(), id) != ids.end();
}

/// Everything about a pair at war that weighing terms needs, gathered once.
struct PairView {
  const CountryState* us{nullptr};
  const CountryState* them{nullptr};
  std::vector<OccupiedRegion> occupied;
  double gdp{0.0};        ///< of everything rightfully theirs
  double population{0.0};
  double lost_gdp{0.0};   ///< the part of it under anyone's occupation
  double lost_population{0.0};
  bool landless{false};       ///< they hold nothing that is theirs
  bool capital_lost{false};
  std::unordered_map<std::string, const RegionState*> regions;  ///< of `occupied`

  /// How much a region is worth to them, as a share of their country.
  [[nodiscard]] double worth(const std::string& id) const {
    const auto it = regions.find(id);
    if (it == regions.end()) return 0.0;
    const double g = gdp > 0.0 ? std::max(0.0, it->second->gdp) / gdp : 0.0;
    const double p = population > 0.0 ? std::max(0.0, it->second->population) / population : 0.0;
    return clamp01(0.5 * (g + p));
  }
  [[nodiscard]] double occupied_share() const {
    const double g = gdp > 0.0 ? lost_gdp / gdp : 0.0;
    const double p = population > 0.0 ? lost_population / population : 0.0;
    return clamp01(0.5 * (g + p));
  }
};

PairView view_pair(const WorldState& world, std::string_view from, std::string_view to) {
  PairView v;
  v.us = world.find_country(from);
  v.them = world.find_country(to);
  if (!v.us || !v.them) return v;
  v.occupied = occupied_between(world, v.us->id, v.them->id);
  std::unordered_map<std::string_view, const Occupation*> taken;
  for (const auto& o : world.forces().occupations()) taken.emplace(o.region, &o);
  v.landless = true;
  for (const auto& r : world.regions()) {
    const auto it = taken.find(r.id);
    const bool occupied = it != taken.end() && it->second->holder == r.country;
    const std::string& owner = occupied ? it->second->owner : r.country;
    if (owner == v.them->id) {
      v.gdp += std::max(0.0, r.gdp);
      v.population += std::max(0.0, r.population);
      if (occupied) {
        v.lost_gdp += std::max(0.0, r.gdp);
        v.lost_population += std::max(0.0, r.population);
      } else {
        v.landless = false;
      }
    }
    if (r.id == v.them->capital_region) v.capital_lost = r.country != v.them->id;
    if (occupied) {
      const auto& pair = v.occupied;
      if (std::any_of(pair.begin(), pair.end(), [&](const auto& o) { return o.region == r.id; })) {
        v.regions.emplace(r.id, &r);
      }
    }
  }
  return v;
}

bool exhausted(const WorldState& world, const CountryState& c) {
  return c.inertia.war_exhaustion >= ForcesParams::k_peace_exhaustion ||
         war_support(world, c.id) < WarSupportParams::k_peace;
}

/// The most they would give up today, as a share of their country.
double yield_of(const WorldState& world, const PairView& v) {
  if (v.landless) return 1.0;
  const double limit = ForcesParams::k_peace_exhaustion;
  const double tired = exhausted(world, *v.them) || !(limit > 0.0)
                           ? 1.0
                           : clamp01(v.them->inertia.war_exhaustion / limit);
  return clamp01(SP::k_yield_base + SP::k_yield_exhausted * tired +
                 (v.capital_lost ? SP::k_yield_capital : 0.0) +
                 SP::k_yield_occupied * v.occupied_share());
}

struct Cost {
  double lost{0.0};      ///< their own land signed away
  double returned{0.0};  ///< land they took and hand back
  double kept{0.0};      ///< land they took and keep
  [[nodiscard]] double net() const {
    return std::max(0.0, lost + SP::k_captured_weight * (returned - kept));
  }
};

Cost cost_of(const PairView& v, const PeaceTerms& terms) {
  Cost c;
  for (const auto& o : v.occupied) {
    const double w = v.worth(o.region);
    const bool ceded = has(terms.ceded, o.region);
    if (o.owner == v.them->id) {
      if (ceded) c.lost += w;
    } else {
      (ceded ? c.kept : c.returned) += w;
    }
  }
  return c;
}

/// The goal regions they hold that the terms would hand back to us.
bool keeps_goal(const PairView& v, const WarGoal& goal, const PeaceTerms& terms) {
  for (const auto& o : v.occupied) {
    if (o.holder == v.them->id && has(goal.regions, o.region) && !has(terms.ceded, o.region)) {
      return false;
    }
  }
  return true;
}

PeaceBalance weigh(const WorldState& world, const PairView& v, const PeaceTerms& terms) {
  PeaceBalance b;
  if (!v.us || !v.them || !world.at_war(v.us->id, v.them->id)) return b;
  const Cost cost = cost_of(v, terms);
  b.cost = cost.net();
  b.yield = yield_of(world, v);
  if (v.landless) {
    b.answer = PeaceAnswer::AcceptBeaten;
    return b;
  }
  if (has(terms.ceded, v.them->capital_region) && v.capital_lost) {
    b.answer = PeaceAnswer::RefuseCapital;
    return b;
  }
  const auto reason = [&] {
    if (v.capital_lost) return PeaceAnswer::AcceptCapitalLost;
    if (exhausted(world, *v.them)) return PeaceAnswer::AcceptExhausted;
    const std::uint64_t day = world.forces().day();
    const bool gains = cost.kept > 0.0 && !(cost.returned > 0.0) && !(cost.lost > 0.0);
    for (const auto& g : world.forces().war_goals()) {
      const bool theirs = g.aggressor == v.them->id && g.target == v.us->id;
      const bool ours = g.aggressor == v.us->id && g.target == v.them->id;
      if (!theirs && !ours) continue;
      if (day >= g.day + ForcesParams::k_ai_war_exhaustion_days) return PeaceAnswer::AcceptLongWar;
      if (theirs) {
        return goal_achieved(world, v.them->id, v.us->id) && keeps_goal(v, g, terms)
                   ? PeaceAnswer::AcceptGoalHeld
                   : PeaceAnswer::RefuseGoal;
      }
      if (gains) return PeaceAnswer::AcceptGains;
      if (day < g.day + ForcesParams::k_peace_min_war_days) return PeaceAnswer::RefuseTooSoon;
    }
    if (gains) return PeaceAnswer::AcceptGains;
    if (v.them->army_strength > 0.0 &&
        v.them->army_strength >= ForcesParams::k_peace_winning_ratio * v.us->army_strength) {
      return PeaceAnswer::RefuseWinning;
    }
    return PeaceAnswer::AcceptDefender;
  };
  b.answer = reason();
  if (accepts(b.answer) && b.cost > b.yield + 1e-9) b.answer = PeaceAnswer::RefuseTooMuch;
  return b;
}

void drop_war_goal(ForcesState& f, const std::string& aggressor, const std::string& target) {
  std::erase_if(f.war_goals(), [&](const WarGoal& g) {
    return g.aggressor == aggressor && g.target == target;
  });
}

/// Regions of `v.them` that `v.us` holds, dearest first, that fit in `budget`.
void take_worth(const PairView& v, double budget, PeaceTerms& terms) {
  std::vector<std::pair<double, std::string>> spoils;
  for (const auto& o : v.occupied) {
    if (o.owner != v.them->id || has(terms.ceded, o.region)) continue;
    if (o.region == v.them->capital_region && !v.landless) continue;
    spoils.emplace_back(v.worth(o.region), o.region);
  }
  std::stable_sort(spoils.begin(), spoils.end(),
                   [](const auto& a, const auto& b) { return a.first > b.first; });
  for (auto& [worth, id] : spoils) {
    if (worth > budget + 1e-9) continue;
    budget -= worth;
    terms.ceded.push_back(std::move(id));
  }
}

std::string region_names(const WorldState& world, const std::vector<std::string>& ids) {
  constexpr std::size_t k_named = 2;
  std::string out;
  const std::size_t shown = ids.size() <= k_named + 1 ? ids.size() : k_named;
  for (std::size_t i = 0; i < shown; ++i) {
    const auto* r = region_of(world, ids[i]);
    out += i == 0 ? "" : (i + 1 == ids.size() ? " and " : ", ");
    out += r && !r->name.empty() ? r->name : ids[i];
  }
  if (shown < ids.size()) out += " and " + std::to_string(ids.size() - shown) + " more";
  return out;
}

} // namespace

std::string_view peace_answer_text(PeaceAnswer answer) noexcept {
  switch (answer) {
  case PeaceAnswer::NotAtWar: return "you are not at war";
  case PeaceAnswer::AcceptBeaten: return "it has no land left";
  case PeaceAnswer::AcceptCapitalLost: return "its capital has fallen";
  case PeaceAnswer::AcceptExhausted: return "it is exhausted";
  case PeaceAnswer::AcceptGoalHeld: return "it gets what it wanted";
  case PeaceAnswer::AcceptGains: return "it keeps all it took";
  case PeaceAnswer::AcceptLongWar: return "the war has gone on too long";
  case PeaceAnswer::AcceptDefender: return "it never wanted this war";
  case PeaceAnswer::RefuseGoal: return "it still wants its war goal";
  case PeaceAnswer::RefuseWinning: return "it expects to win";
  case PeaceAnswer::RefuseTooSoon: return "it is still defending itself";
  case PeaceAnswer::RefuseCapital: return "it will not give up its capital";
  case PeaceAnswer::RefuseTooMuch: return "you ask for too much";
  }
  return "";
}

std::vector<OccupiedRegion> occupied_between(const WorldState& world, std::string_view a,
                                             std::string_view b) {
  std::vector<OccupiedRegion> out;
  for (const auto& o : world.forces().occupations()) {
    if ((o.owner == a && o.holder == b) || (o.owner == b && o.holder == a)) {
      out.push_back({o.region, o.owner, o.holder});
    }
  }
  return out;  // occupations are kept sorted by region
}

std::string_view occupied_from(const WorldState& world, std::string_view region) {
  const auto* o = find_occupation(world.forces(), region);
  return o ? std::string_view(o->owner) : std::string_view();
}

PeaceBalance weigh_peace(const WorldState& world, std::string_view from, std::string_view to,
                         const PeaceTerms& terms) {
  return weigh(world, view_pair(world, from, to), terms);
}

PeaceAnswer peace_answer(const WorldState& world, std::string_view from, std::string_view to,
                         const PeaceTerms& terms) {
  return weigh_peace(world, from, to, terms).answer;
}

PeaceAnswer offer_peace(WorldState& world, std::string_view from, std::string_view to,
                        const PeaceTerms& terms) {
  const PeaceAnswer answer = peace_answer(world, from, to, terms);
  if (accepts(answer) && !apply_settlement(world, from, to, terms)) return PeaceAnswer::NotAtWar;
  return answer;
}

PeaceTerms best_terms(const WorldState& world, std::string_view from, std::string_view to) {
  const PairView v = view_pair(world, from, to);
  PeaceTerms terms;
  if (!v.us || !v.them) return terms;
  const auto keep_theirs = [&](const auto& wanted) {
    for (const auto& o : v.occupied) {
      if (o.holder == v.them->id && !has(terms.ceded, o.region) && wanted(o)) {
        terms.ceded.push_back(o.region);
      }
    }
  };
  // What they insist on: their war goal, or all they took while they feel
  // they are winning, or as much of it as makes the deal worth their while.
  if (weigh(world, v, terms).answer == PeaceAnswer::RefuseGoal) {
    for (const auto& g : world.forces().war_goals()) {
      if (g.aggressor != v.them->id || g.target != v.us->id) continue;
      keep_theirs([&](const OccupiedRegion& o) { return has(g.regions, o.region); });
    }
  }
  if (!accepts(weigh(world, v, terms).answer)) {
    PeaceTerms all = terms;
    std::swap(all, terms);
    keep_theirs([](const OccupiedRegion&) { return true; });
    const PeaceBalance everything = weigh(world, v, terms);
    if (!accepts(everything.answer)) {
      std::swap(all, terms);  // no terms would do: ask as if they were willing
    } else if (weigh(world, v, all).answer == PeaceAnswer::RefuseTooMuch) {
      // Give up our cheapest regions first, only as many as it takes.
      std::vector<std::pair<double, std::string>> ours;
      for (const auto& o : v.occupied) {
        if (o.holder == v.them->id && !has(all.ceded, o.region)) {
          ours.emplace_back(v.worth(o.region), o.region);
        }
      }
      std::stable_sort(ours.begin(), ours.end(),
                       [](const auto& a, const auto& b) { return a.first < b.first; });
      terms = all;
      for (auto& [worth, id] : ours) {
        terms.ceded.push_back(std::move(id));
        if (accepts(weigh(world, v, terms).answer)) break;
      }
    }
  }
  // Then keep the dearest of what we took that still fits.
  const PeaceBalance base = weigh(world, v, terms);
  const PeaceTerms before = terms;
  if (base.answer != PeaceAnswer::AcceptGains) {
    take_worth(v, std::max(0.0, base.yield - base.cost), terms);
  }
  if (accepts(base.answer) && !accepts(weigh(world, v, terms).answer)) terms = before;
  std::sort(terms.ceded.begin(), terms.ceded.end());
  return terms;
}

int regions_lost(const WorldState& world, std::string_view loser, std::string_view taker,
                 const PeaceTerms& terms) {
  int n = 0;
  for (const auto& o : occupied_between(world, loser, taker)) {
    if (o.owner == loser && has(terms.ceded, o.region)) ++n;
  }
  return n;
}

PeaceTerms settlement_terms(const WorldState& world, std::string_view from, std::string_view to) {
  PeaceTerms terms;
  for (const auto& [taker, giver] : {std::pair{from, to}, std::pair{to, from}}) {
    const PairView v = view_pair(world, taker, giver);
    if (!v.us || !v.them) return {};
    // War goals held change hands.
    for (const auto& g : world.forces().war_goals()) {
      if (g.aggressor != v.us->id || g.target != v.them->id) continue;
      for (const auto& o : v.occupied) {
        if (o.holder != v.us->id || !has(g.regions, o.region)) continue;
        const bool capital = o.region == v.them->capital_region;
        if (!capital || (v.landless && g.reason == WarReason::ReclaimBreakaway)) {
          terms.ceded.push_back(o.region);
        }
      }
    }
    // Against the player there is more to bargain over: a losing side also
    // yields part of what it would. Two AI countries settle on the goals.
    const auto& player = world.player_country();
    if (from != player && to != player) continue;
    if (!v.landless && !v.capital_lost && !exhausted(world, *v.them) &&
        v.occupied_share() < SP::k_losing_occupied) {
      continue;
    }
    double budget = SP::k_opening_offer * yield_of(world, v);
    for (const auto& id : terms.ceded) {
      const auto it = std::find_if(v.occupied.begin(), v.occupied.end(),
                                   [&](const auto& o) { return o.region == id; });
      if (it != v.occupied.end() && it->owner == v.them->id) budget -= v.worth(id);
    }
    // Even with nothing left, no AI deal erases a country: its capital stays.
    PairView spared = v;
    spared.landless = false;
    if (budget > 0.0) take_worth(spared, budget, terms);
  }
  std::sort(terms.ceded.begin(), terms.ceded.end());
  return terms;
}

bool apply_settlement(WorldState& world, std::string_view from, std::string_view to,
                      const PeaceTerms& terms) {
  const auto* us = world.find_country(from);
  const auto* them = world.find_country(to);
  if (!us || !them || !world.at_war(us->id, them->id)) return false;
  const std::string a = us->id;
  const std::string b = them->id;
  const auto occupied = occupied_between(world, a, b);
  for (const auto& id : terms.ceded) {
    if (std::none_of(occupied.begin(), occupied.end(),
                     [&](const auto& o) { return o.region == id; })) {
      return false;
    }
  }
  auto& f = world.forces();
  PeaceSigned news;
  news.day = f.day();
  news.a = a;
  news.b = b;
  for (const auto& o : occupied) {
    if (has(terms.ceded, o.region)) {
      ++(o.holder == a ? news.a_gained : news.b_gained);
      drop_occupation(f, o.region);
    }
  }
  for (auto& r : world.regions()) {
    if (std::any_of(occupied.begin(), occupied.end(),
                    [&](const auto& o) { return o.region == r.id; })) {
      (void)restore_region(world, r);  // ceded regions are no longer occupied
    }
  }
  world.set_war(a, b, false);
  drop_war_goal(f, a, b);
  drop_war_goal(f, b, a);
  // Battles between the two stop where they stand.
  std::erase_if(f.engagements(), [&](const Engagement& e) {
    const bool pair = (e.attacker_country == a && e.defender_country == b) ||
                      (e.attacker_country == b && e.defender_country == a);
    if (!pair || e.rebels) return false;
    for (auto& c : f.companies()) {
      if (c.engagement == e.id) c.engagement = 0;
    }
    return true;
  });
  auto& log = f.peaces();
  log.push_back(std::move(news));
  if (log.size() > ForcesState::k_report_keep) log.erase(log.begin());
  return true;
}

std::string peace_terms_text(const WorldState& world, std::string_view viewer,
                             std::string_view other, const PeaceTerms& terms) {
  std::vector<std::string> parts[4];  // we keep, they keep, they return, we return
  for (const auto& o : occupied_between(world, viewer, other)) {
    const bool ours = o.holder == viewer;
    const bool ceded = has(terms.ceded, o.region);
    parts[ceded ? (ours ? 0 : 1) : (ours ? 3 : 2)].push_back(o.region);
  }
  static constexpr const char* k_verbs[] = {"you keep ", "they keep ", "they give back ",
                                            "you give back "};
  std::string out;
  for (std::size_t i = 0; i < 4; ++i) {
    if (parts[i].empty()) continue;
    out += (out.empty() ? "" : "; ") + std::string(k_verbs[i]) + region_names(world, parts[i]);
  }
  if (out.empty()) return "The war ends and no land changes hands";
  out[0] = static_cast<char>(out[0] - 'a' + 'A');
  return out;
}

std::string peace_terms_to_string(const PeaceTerms& terms) {
  std::string out;
  for (const auto& id : terms.ceded) out += (out.empty() ? "" : ";") + id;
  return out;
}

PeaceTerms peace_terms_from_string(std::string_view text) {
  PeaceTerms terms;
  while (!text.empty()) {
    const auto end = text.find(';');
    if (end != 0) terms.ceded.emplace_back(text.substr(0, end));
    text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
  }
  std::sort(terms.ceded.begin(), terms.ceded.end());
  return terms;
}

bool capture_region(WorldState& world, RegionState& region, const std::string& captor) {
  auto& f = world.forces();
  const auto* old = find_occupation(f, region.id);
  const std::string owner = old && old->holder == region.country ? old->owner : region.country;
  if (owner == captor || (owner != region.country && !world.at_war(captor, owner))) {
    return restore_region(world, region);
  }
  drop_occupation(f, region.id);
  region.country = captor;
  region.unrest = clamp01(region.unrest + ForcesParams::k_capture_unrest);
  auto& all = f.occupations();
  const auto at = std::lower_bound(all.begin(), all.end(), region.id,
                                   [](const Occupation& o, const std::string& id) {
                                     return o.region < id;
                                   });
  all.insert(at, Occupation{region.id, owner, captor, f.day()});
  return false;
}

bool restore_region(WorldState& world, RegionState& region) {
  auto& f = world.forces();
  const auto* o = find_occupation(f, region.id);
  if (!o) return false;
  if (o->holder != region.country || !world.find_country(o->owner)) {
    drop_occupation(f, region.id);
    return false;
  }
  region.country = o->owner;
  region.unrest = clamp01(region.unrest - ForcesParams::k_capture_unrest);
  region.rebelling = false;
  region.rebel_strength = 0.0;
  region.rebelling_days = 0;
  region.high_unrest_days = 0;
  drop_occupation(f, region.id);
  return true;
}

void sweep_occupations(WorldState& world) {
  if (world.forces().occupations().empty()) return;
  for (auto& r : world.regions()) {
    const auto* o = find_occupation(world.forces(), r.id);
    if (o && (o->holder != r.country || !world.at_war(o->owner, o->holder))) {
      (void)restore_region(world, r);
    }
  }
}

std::uint64_t truce_between(const WorldState& world, std::string_view a,
                            std::string_view b) noexcept {
  const std::uint64_t day = world.forces().day();
  std::uint64_t left = 0;
  for (const auto& p : world.forces().peaces()) {
    const bool pair = (p.a == a && p.b == b) || (p.a == b && p.b == a);
    if (pair && day < p.day + SP::k_truce_days) {
      left = std::max(left, p.day + SP::k_truce_days - day);
    }
  }
  return left;
}

bool goal_achieved(const WorldState& world, std::string_view aggressor, std::string_view target) {
  for (const auto& g : world.forces().war_goals()) {
    if (g.aggressor != aggressor || g.target != target) continue;
    if (g.regions.empty()) return false;
    for (const auto& id : g.regions) {
      const auto* r = region_of(world, id);
      // An ally's region is won back when the ally holds it again.
      if (!r || (r->country != aggressor && !world.allied(aggressor, r->country))) return false;
    }
    return true;
  }
  return false;
}

} // namespace gsg
