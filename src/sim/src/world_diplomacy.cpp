// Relations, alliances, aid, sanctions and war between countries.
#include "gsg/sim/world_state.hpp"
#include "world_state_detail.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg {
using namespace detail;

bool WorldState::set_stance(std::string_view from_id, std::string_view toward_id,
                            double stance) noexcept {
  if (from_id == toward_id) {
    return false;
  }
  const std::size_t from = find_country_index(from_id);
  const std::size_t toward = find_country_index(toward_id);
  const std::size_t n = countries_.size();
  if (from >= n || toward >= n || stances_.size() != n * n) {
    return false;
  }
  stances_[from * n + toward] = clamp11(stance);
  return true;
}

bool WorldState::set_relation(std::string_view a_id, std::string_view b_id,
                              double score) noexcept {
  if (a_id == b_id) {
    return false;
  }
  const std::size_t a = find_country_index(a_id);
  const std::size_t b = find_country_index(b_id);
  const std::size_t n = countries_.size();
  if (a >= n || b >= n) {
    return false;
  }
  const std::size_t idx = pair_index(a, b, n);
  if (idx >= relations_.size()) {
    return false;
  }
  relations_[idx] = clamp11(score);
  // Wartime relations cannot rise above the hostile threshold.
  if (idx < wars_.size() && wars_[idx] != 0 &&
      relations_[idx] > EconomyParams::k_relation_hostile_threshold) {
    relations_[idx] = EconomyParams::k_relation_hostile_threshold;
  }
  // Hostile pairs cannot remain allied.
  if (idx < alliances_.size() &&
      relations_[idx] <= EconomyParams::k_relation_hostile_threshold) {
    alliances_[idx] = 0;
  }
  return true;
}

bool WorldState::set_alliance(std::string_view a_id, std::string_view b_id,
                              bool allied_flag) noexcept {
  if (a_id == b_id) {
    return false;
  }
  const std::size_t a = find_country_index(a_id);
  const std::size_t b = find_country_index(b_id);
  const std::size_t n = countries_.size();
  if (a >= n || b >= n) {
    return false;
  }
  const std::size_t idx = pair_index(a, b, n);
  if (idx >= alliances_.size()) {
    return false;
  }
  alliances_[idx] = allied_flag ? 1 : 0;
  return true;
}

double WorldState::relation_between(std::string_view a_id,
                                    std::string_view b_id) const noexcept {
  if (a_id == b_id) {
    return EconomyParams::k_default_relation;
  }
  const std::size_t a = find_country_index(a_id);
  const std::size_t b = find_country_index(b_id);
  const std::size_t n = countries_.size();
  if (a >= n || b >= n) {
    return EconomyParams::k_default_relation;
  }
  const std::size_t idx = pair_index(a, b, n);
  if (idx >= relations_.size()) {
    return EconomyParams::k_default_relation;
  }
  return relations_[idx];
}

double WorldState::stance_toward(std::string_view from_id,
                                 std::string_view toward_id) const noexcept {
  if (from_id == toward_id) {
    return EconomyParams::k_default_stance;
  }
  const std::size_t from = find_country_index(from_id);
  const std::size_t toward = find_country_index(toward_id);
  const std::size_t n = countries_.size();
  if (from >= n || toward >= n || stances_.size() != n * n) {
    return EconomyParams::k_default_stance;
  }
  return stances_[from * n + toward];
}

bool WorldState::allied(std::string_view a_id, std::string_view b_id) const noexcept {
  if (a_id == b_id) {
    return false;
  }
  const std::size_t a = find_country_index(a_id);
  const std::size_t b = find_country_index(b_id);
  const std::size_t n = countries_.size();
  if (a >= n || b >= n) {
    return false;
  }
  const std::size_t idx = pair_index(a, b, n);
  if (idx >= alliances_.size()) {
    return false;
  }
  return alliances_[idx] != 0;
}

bool WorldState::send_aid(std::string_view from_id, std::string_view to_id,
                          double amount) noexcept {
  if (amount < 0.0 || from_id == to_id) {
    return false;
  }
  const std::size_t from = find_country_index(from_id);
  const std::size_t to = find_country_index(to_id);
  const std::size_t n = countries_.size();
  if (from >= n || to >= n) {
    return false;
  }
  auto& donor = countries_[from];
  auto& recipient = countries_[to];
  const double available = clamp_low_zero(donor.treasury);
  const double sent = amount < available ? amount : available;
  donor.treasury = clamp_low_zero(donor.treasury - sent);
  recipient.treasury = clamp_low_zero(recipient.treasury + sent);
  donor.last_aid_sent += sent;
  recipient.last_aid_received += sent;
  if (sent > 0.0) {
    const std::size_t idx = pair_index(from, to, n);
    if (idx < relations_.size()) {
      relations_[idx] = clamp11(
          relations_[idx] + sent * EconomyParams::k_aid_relation_per_treasury_unit);
      if (idx < wars_.size() && wars_[idx] != 0 &&
          relations_[idx] > EconomyParams::k_relation_hostile_threshold) {
        relations_[idx] = EconomyParams::k_relation_hostile_threshold;
      }
    }
  }
  return true;
}

bool WorldState::set_sanction(std::string_view from_id, std::string_view toward_id,
                              bool active) noexcept {
  if (from_id == toward_id) {
    return false;
  }
  const std::size_t from = find_country_index(from_id);
  const std::size_t toward = find_country_index(toward_id);
  const std::size_t n = countries_.size();
  if (from >= n || toward >= n || sanctions_.size() != n * n) {
    return false;
  }
  sanctions_[from * n + toward] = active ? 1 : 0;
  if (active) {
    const std::size_t idx = pair_index(from, toward, n);
    if (idx < alliances_.size()) {
      alliances_[idx] = 0;
    }
  }
  return true;
}

bool WorldState::sanctioning(std::string_view from_id,
                             std::string_view toward_id) const noexcept {
  if (from_id == toward_id) {
    return false;
  }
  const std::size_t from = find_country_index(from_id);
  const std::size_t toward = find_country_index(toward_id);
  const std::size_t n = countries_.size();
  if (from >= n || toward >= n || sanctions_.size() != n * n) {
    return false;
  }
  return sanctions_[from * n + toward] != 0;
}

bool WorldState::set_war(std::string_view a_id, std::string_view b_id,
                         bool at_war_flag) noexcept {
  if (a_id == b_id) {
    return false;
  }
  const std::size_t a = find_country_index(a_id);
  const std::size_t b = find_country_index(b_id);
  const std::size_t n = countries_.size();
  if (a >= n || b >= n) {
    return false;
  }
  const std::size_t idx = pair_index(a, b, n);
  if (idx >= wars_.size()) {
    return false;
  }
  wars_[idx] = at_war_flag ? 1 : 0;
  if (at_war_flag) {
    if (idx < alliances_.size()) {
      alliances_[idx] = 0;
    }
    if (idx < relations_.size() &&
        relations_[idx] > EconomyParams::k_relation_hostile_threshold) {
      relations_[idx] = EconomyParams::k_relation_hostile_threshold;
    }
    // Sanctions between the pair are left unchanged (trade already blocked).
  }
  return true;
}

bool WorldState::at_war(std::string_view a_id, std::string_view b_id) const noexcept {
  if (a_id == b_id) {
    return false;
  }
  const std::size_t a = find_country_index(a_id);
  const std::size_t b = find_country_index(b_id);
  const std::size_t n = countries_.size();
  if (a >= n || b >= n) {
    return false;
  }
  const std::size_t idx = pair_index(a, b, n);
  if (idx >= wars_.size()) {
    return false;
  }
  return wars_[idx] != 0;
}

bool WorldState::trade_blocked_between(std::size_t a, std::size_t b) const noexcept {
  const std::size_t n = countries_.size();
  if (a >= n || b >= n || a == b) {
    return true;
  }
  const std::size_t idx = pair_index(a, b, n);
  if (idx < relations_.size() &&
      relations_[idx] <= EconomyParams::k_relation_hostile_threshold) {
    return true;
  }
  if (idx < wars_.size() && wars_[idx] != 0) {
    return true;
  }
  if (sanctions_.size() == n * n &&
      (sanctions_[a * n + b] != 0 || sanctions_[b * n + a] != 0)) {
    return true;
  }
  return false;
}

namespace {
/// How far below the friendly threshold a trusted alliance survives
/// (× the lower of the two countries' institutional trust).
constexpr double k_alliance_durability = 0.3;
} // namespace

void WorldState::apply_relations_day() noexcept {
  const std::size_t n = countries_.size();
  const std::size_t pairs = n < 2 ? 0 : (n * (n - 1)) / 2;
  if (n < 2 || relations_.size() != pairs || stances_.size() != n * n ||
      alliances_.size() != pairs || sanctions_.size() != n * n ||
      wars_.size() != pairs) {
    rebuild_relations();
  }
  for (std::size_t i = 0; i < n; ++i) {
    for (std::size_t j = i + 1; j < n; ++j) {
      const double stance_ij = stances_[i * n + j];
      const double stance_ji = stances_[j * n + i];
      const bool pushed = stance_ij != 0.0 || stance_ji != 0.0;
      const double target =
          pushed ? 0.5 * (stance_ij + stance_ji) : EconomyParams::k_default_relation;
      const double step = pushed ? EconomyParams::k_relation_stance_step
                                 : EconomyParams::k_relation_decay_step;
      const std::size_t idx = pair_index(i, j, n);
      relations_[idx] = clamp11(move_toward(relations_[idx], target, step));

      const bool either_sanctions =
          sanctions_[i * n + j] != 0 || sanctions_[j * n + i] != 0;
      if (either_sanctions) {
        relations_[idx] = clamp11(relations_[idx] -
                                  EconomyParams::k_sanction_relation_step);
      }

      const bool wartime = wars_[idx] != 0;
      // Wartime relations cannot drift above the hostile threshold.
      if (wartime &&
          relations_[idx] > EconomyParams::k_relation_hostile_threshold) {
        relations_[idx] = EconomyParams::k_relation_hostile_threshold;
      }

      const bool stances_friendly =
          stance_ij >= EconomyParams::k_relation_friendly_threshold &&
          stance_ji >= EconomyParams::k_relation_friendly_threshold;
      // P2f durable alliances: once formed, an alliance between trusted
      // states holds until the stances fall further than they had to rise.
      const double trust = std::min(
          countries_[i].inertia.seeded ? countries_[i].inertia.institutional_trust : 0.0,
          countries_[j].inertia.seeded ? countries_[j].inertia.institutional_trust : 0.0);
      const double keep_threshold = EconomyParams::k_relation_friendly_threshold -
                                    k_alliance_durability * clamp01(trust);
      const bool stances_keep = stance_ij >= keep_threshold && stance_ji >= keep_threshold;
      const bool not_hostile =
          relations_[idx] > EconomyParams::k_relation_hostile_threshold;
      if (alliances_[idx] != 0) {
        if (!stances_keep || !not_hostile || either_sanctions || wartime) {
          alliances_[idx] = 0;
        }
      } else if (stances_friendly && not_hostile && !either_sanctions &&
                 !wartime) {
        alliances_[idx] = 1;
      }
      // Improve toward the friendly level when below it (do not pull down).
      if (alliances_[idx] != 0 &&
          relations_[idx] < EconomyParams::k_alliance_relation_target) {
        relations_[idx] = clamp11(move_toward(
            relations_[idx], EconomyParams::k_alliance_relation_target,
            EconomyParams::k_alliance_relation_step));
      }
    }
  }
}

} // namespace gsg
