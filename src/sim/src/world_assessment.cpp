// How AI countries read each other's strength (assessment.hpp, phase P2f).
#include "gsg/sim/assessment.hpp"

#include "gsg/sim/crisis.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/nuclear.hpp"
#include "gsg/sim/reputation.hpp"
#include "gsg/sim/world_state.hpp"
#include "world_state_detail.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <unordered_map>

namespace gsg {
using namespace detail;

std::string_view stance_reason_name(StanceReason reason) noexcept {
  switch (reason) {
  case StanceReason::None: return "";
  case StanceReason::Trade: return "trade";
  case StanceReason::Security: return "security";
  case StanceReason::Trust: return "trust";
  case StanceReason::Threat: return "threat";
  case StanceReason::RisingPower: return "rising power";
  case StanceReason::Reputation: return "reputation";
  }
  return "";
}

double national_gravity(const InertiaState& n) noexcept {
  if (!n.seeded) {
    return 0.0;
  }
  return clamp01(n.mass) * (AssessmentParams::k_gravity_economy * clamp01(n.industrial_depth) +
                            AssessmentParams::k_gravity_legitimacy *
                                clamp01(n.institutional_trust) +
                            AssessmentParams::k_gravity_military * clamp01(n.doctrine));
}

std::vector<std::vector<std::size_t>> land_neighbours(const WorldState& world) {
  const auto& countries = world.countries();
  std::vector<std::vector<std::size_t>> out(countries.size());
  const auto& map = world.forces().map();
  if (!map) {
    return out;
  }
  std::unordered_map<std::string_view, std::size_t> country_index;
  for (std::size_t i = 0; i < countries.size(); ++i) {
    country_index.emplace(countries[i].id, i);
  }
  std::unordered_map<std::string_view, std::size_t> region_owner;
  for (const auto& r : world.regions()) {
    if (const auto it = country_index.find(r.country); it != country_index.end()) {
      region_owner.emplace(r.id, it->second);
    }
  }
  for (const auto& r : world.regions()) {
    const auto own = country_index.find(r.country);
    if (own == country_index.end()) {
      continue;
    }
    const auto* g = map->find(r.id);
    if (g == nullptr) {
      continue;
    }
    for (const auto n : g->neighbors) {
      if (n >= map->regions.size()) {
        continue;
      }
      const auto it = region_owner.find(map->regions[n].id);
      if (it == region_owner.end() || it->second == own->second) {
        continue;
      }
      out[own->second].push_back(it->second);
    }
  }
  for (auto& list : out) {
    std::sort(list.begin(), list.end());
    list.erase(std::unique(list.begin(), list.end()), list.end());
  }
  return out;
}

namespace {

[[nodiscard]] bool rising(const InertiaState& n) noexcept {
  const double g = national_gravity(n);
  return n.gravity_slow > 0.0 &&
         g - n.gravity_slow > AssessmentParams::k_rising_gravity * n.gravity_slow;
}

[[nodiscard]] double world_share(const WorldState& world, const CountryState& toward) noexcept {
  double total = 0.0;
  for (const auto& c : world.countries()) {
    total += std::max(0.0, c.external.world_weight);
  }
  return total > 0.0 ? std::max(0.0, toward.external.world_weight) / total : 0.0;
}

} // namespace

PairAssessment assess_pair(const WorldState& world, const CountryState& from,
                           const CountryState& toward, bool neighbour, double share) noexcept {
  PairAssessment a;
  a.neighbour = neighbour;
  const InertiaState& f = from.inertia;
  const InertiaState& t = toward.inertia;
  if (!f.seeded || !t.seeded || from.id == toward.id) {
    return a;
  }
  const bool allied = world.allied(from.id, toward.id);
  // Dependency: how much more the other's industry matters to it than at the
  // start (the other's depth against its own).
  a.dependency = share * (t.industrial_depth * (1.0 - f.industrial_depth) -
                          t.anchor[0] * (1.0 - f.anchor[0]));
  if (a.dependency > 0.0) {
    a.dependency *= 1.0 + AssessmentParams::k_indispensable_dependency *
                              ratchet_tier(toward, Ratchet::IndispensableSupplier);
  }
  a.trust = t.institutional_trust - t.anchor[1];
  const double doctrine_gain = std::max(0.0, t.doctrine - t.anchor[2]);
  const bool projects = projects_power(toward);
  const double proximity =
      neighbour ? 1.0 : (projects ? AssessmentParams::k_far_projection : 0.0);
  a.threat = allied ? 0.0 : proximity * doctrine_gain;
  if (!neighbour) {
    a.security = doctrine_gain * clamp01(t.institutional_trust) *
                 (projects ? 1.0 : AssessmentParams::k_security_unprojected) *
                 (allied ? AssessmentParams::k_security_allied : 1.0);
  }
  a.rising = neighbour && a.threat > 0.0 && rising(t);
  const double dep_term = AssessmentParams::k_dependency * a.dependency;
  const double sec_term = AssessmentParams::k_security * a.security;
  const double trust_term = AssessmentParams::k_trust * a.trust;
  const double threat_term = AssessmentParams::k_threat * a.threat;
  const double pact_term =
      world.trade_pact(from.id, toward.id) ? AssessmentParams::k_trade_pact : 0.0;
  const double name_term = AssessmentParams::k_reputation * standing_of(world, toward.id);
  const double stance = std::clamp(dep_term + sec_term + trust_term + pact_term + name_term -
                                       threat_term,
                                   -AssessmentParams::k_stance_max,
                                   AssessmentParams::k_stance_max);
  if (std::fabs(stance) < AssessmentParams::k_stance_deadband) {
    return a;
  }
  a.stance = stance;
  // The reason is the term that moved it most, in the direction it moved.
  double best = 0.0;
  const auto consider = [&](double term, StanceReason reason) {
    if ((term > 0.0) == (stance > 0.0) && std::fabs(term) > best) {
      best = std::fabs(term);
      a.reason = reason;
    }
  };
  consider(dep_term + pact_term, StanceReason::Trade);
  consider(sec_term, StanceReason::Security);
  consider(trust_term, StanceReason::Trust);
  consider(name_term, StanceReason::Reputation);
  consider(-threat_term, a.rising ? StanceReason::RisingPower : StanceReason::Threat);
  return a;
}

PairAssessment assess_pair(const WorldState& world, std::string_view from_id,
                           std::string_view toward_id) {
  const auto& countries = world.countries();
  std::size_t fi = countries.size();
  std::size_t ti = countries.size();
  for (std::size_t i = 0; i < countries.size(); ++i) {
    if (countries[i].id == from_id) fi = i;
    if (countries[i].id == toward_id) ti = i;
  }
  if (fi >= countries.size() || ti >= countries.size()) {
    return {};
  }
  const auto neighbours = land_neighbours(world);
  const bool next_door =
      std::binary_search(neighbours[fi].begin(), neighbours[fi].end(), ti);
  return assess_pair(world, countries[fi], countries[ti], next_door,
                     world_share(world, countries[ti]));
}

double rising_power_military(const WorldState& world, std::size_t country_index,
                             const std::vector<std::vector<std::size_t>>& neighbours) {
  const auto& countries = world.countries();
  if (country_index >= countries.size() || country_index >= neighbours.size()) {
    return 0.0;
  }
  const CountryState& self = countries[country_index];
  double pressure = 0.0;
  for (const auto j : neighbours[country_index]) {
    const CountryState& other = countries[j];
    const PairAssessment a = assess_pair(world, self, other, true, 0.0);
    if (!a.rising) {
      continue;
    }
    const double lead = national_gravity(other.inertia) / other.inertia.gravity_slow - 1.0;
    pressure = std::max(pressure, std::min(1.0, lead / AssessmentParams::k_rising_full));
  }
  return AssessmentParams::k_rising_military * pressure;
}

double credible_defence(const WorldState& world, const CountryState& target,
                        std::string_view attacker) noexcept {
  double credibility = 1.0;
  if (target.inertia.seeded) {
    credibility += std::max(0.0, target.inertia.doctrine - target.inertia.anchor[2]);
  }
  double defence = std::max(0.0, target.army_strength) * credibility;
  for (const auto& ally : world.countries()) {
    if (ally.id != target.id && ally.id != attacker && world.allied(target.id, ally.id)) {
      defence += (projects_power(ally) ? AssessmentParams::k_allied_projection_far
                                       : AssessmentParams::k_allied_projection) *
                 std::max(0.0, ally.army_strength);
    }
  }
  return defence;
}

WarReadiness war_readiness(const WorldState& world, const CountryState& aggressor,
                           const CountryState& target) noexcept {
  for (const auto& c : world.forces().crises()) {
    if (c.aggressor == aggressor.id && c.target == target.id) {
      return war_readiness(world, aggressor, target, &c);
    }
  }
  return war_readiness(world, aggressor, target, nullptr);
}

WarReadiness war_readiness(const WorldState& world, const CountryState& aggressor,
                           const CountryState& target, const Crisis* crisis) noexcept {
  WarReadiness r;
  r.own = std::max(0.0, aggressor.army_strength);
  r.defence = credible_defence(world, target, aggressor.id);
  // A crisis between the two: the target's mobilised army counts for more, and
  // so does a country that has promised to fight beside it (crisis.hpp).
  if (crisis && crisis->stood_firm) {
    r.defence += CrisisParams::k_firm_boost * std::max(0.0, target.army_strength);
  }
  if (crisis && !crisis->guarantor.empty()) {
    if (const auto* backer = world.find_country(crisis->guarantor)) {
      r.defence += CrisisParams::k_guarantee_share * std::max(0.0, backer->army_strength);
    }
  }
  r.ratio_needed = ratchet_tier(target, Ratchet::CredibleDeterrent) > 0
                       ? InertiaParams::k_deterrent_ratio
                       : ForcesParams::k_ai_war_strength_ratio;
  // A country the world can't do without is costly to attack, unless trade
  // with it is cut anyway (2.4, 2.7).
  if (ratchet_tier(target, Ratchet::IndispensableSupplier) > 0 &&
      !world.sanctioning(aggressor.id, target.id) && !world.sanctioning(target.id, aggressor.id)) {
    r.ratio_needed = std::max(r.ratio_needed, AssessmentParams::k_supplier_ratio);
  }
  // Nuclear weapons behind the target, its own or an ally's (D-052).
  r.nuclear = nuclear_shield(world, target.id, aggressor.id).strength;
  if (r.nuclear > 0.0) {
    r.ratio_needed *= 1.0 + NuclearParams::k_shield_ratio * r.nuclear;
    r.defence = std::max(r.defence, NuclearParams::k_shield_floor * r.nuclear * r.own);
  }
  r.deterred = !(r.own > 0.0 && r.own >= r.ratio_needed * r.defence);
  return r;
}

void WorldState::apply_ai_assessment(
    const std::vector<std::vector<std::size_t>>& neighbours) noexcept {
  const std::size_t n = countries_.size();
  if (n < 2 || stances_.size() != n * n) {
    return;
  }
  double total = 0.0;
  for (const auto& c : countries_) {
    total += std::max(0.0, c.external.world_weight);
  }
  // The highest-gravity countries, ties by index (deterministic).
  std::vector<std::size_t> order(n);
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::vector<double> gravity(n);
  for (std::size_t i = 0; i < n; ++i) {
    gravity[i] = national_gravity(countries_[i].inertia);
  }
  const std::size_t top = std::min(AssessmentParams::k_salient_top, n);
  std::partial_sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(top), order.end(),
                    [&](std::size_t a, std::size_t b) {
                      return gravity[a] != gravity[b] ? gravity[a] > gravity[b] : a < b;
                    });
  order.resize(top);
  std::vector<std::size_t> salient;
  for (std::size_t i = 0; i < n; ++i) {
    const CountryState& self = countries_[i];
    if (!self.inertia.seeded ||
        (!player_country_id_.empty() && self.id == player_country_id_)) {
      continue;
    }
    salient.assign(order.begin(), order.end());
    if (i < neighbours.size()) {
      salient.insert(salient.end(), neighbours[i].begin(), neighbours[i].end());
    }
    // Allies and trade partners are always on the AI's mind.
    for (std::size_t j = 0; j < n; ++j) {
      const std::size_t pair = pair_index(i, j, n);
      if (j != i && (alliances_[pair] != 0 ||
                     (pair < trade_pacts_.size() && trade_pacts_[pair] != 0))) {
        salient.push_back(j);
      }
    }
    std::sort(salient.begin(), salient.end());
    salient.erase(std::unique(salient.begin(), salient.end()), salient.end());
    for (const auto j : salient) {
      if (j == i) {
        continue;
      }
      const bool next_door = i < neighbours.size() &&
                             std::binary_search(neighbours[i].begin(), neighbours[i].end(), j);
      const double share =
          total > 0.0 ? std::max(0.0, countries_[j].external.world_weight) / total : 0.0;
      double stance = assess_pair(*this, self, countries_[j], next_door, share).stance;
      // An alliance the player signed binds the AI: it keeps the friendly
      // stance the treaty needs unless its reading of the player turns hostile.
      if (!player_country_id_.empty() && countries_[j].id == player_country_id_ &&
          alliances_[pair_index(i, j, n)] != 0 && stance >= 0.0) {
        stance = std::max(stance, EconomyParams::k_relation_friendly_threshold);
      }
      stances_[i * n + j] = stance;
    }
  }
}

} // namespace gsg
