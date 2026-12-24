// Relations, alliances, aid, sanctions and war between countries.
#include "gsg/sim/world_state.hpp"
#include "world_state_detail.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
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
  // Hostile pairs cannot remain allied or keep a trade agreement.
  if (relations_[idx] <= EconomyParams::k_relation_hostile_threshold) {
    if (idx < alliances_.size()) {
      alliances_[idx] = 0;
    }
    if (idx < trade_pacts_.size()) {
      trade_pacts_[idx] = 0;
    }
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
  const double received = convert_treasury(from_id, to_id, sent);
  donor.treasury = clamp_low_zero(donor.treasury - sent);
  recipient.treasury = clamp_low_zero(recipient.treasury + received);
  donor.last_aid_sent += sent;
  recipient.last_aid_received += received;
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
    if (idx < trade_pacts_.size()) {
      trade_pacts_[idx] = 0;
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
    if (idx < trade_pacts_.size()) {
      trade_pacts_[idx] = 0;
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

bool WorldState::at_war_at(std::size_t country_index) const noexcept {
  const std::size_t n = countries_.size();
  for (std::size_t other = 0; other < n; ++other) {
    if (other == country_index) {
      continue;
    }
    const std::size_t pair = pair_index(country_index, other, n);
    if (pair < wars_.size() && wars_[pair] != 0) {
      return true;
    }
  }
  return false;
}

bool WorldState::at_war_with_anyone(std::string_view country_id) const noexcept {
  const std::size_t i = find_country_index(country_id);
  return i < countries_.size() && at_war_at(i);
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

double pact_relation_target(double stance_target) noexcept {
  const double lifted = std::min(stance_target + EconomyParams::k_pact_relation_lift,
                                 EconomyParams::k_pact_relation_target);
  return std::max(stance_target, lifted);
}

bool WorldState::set_trade_pact(std::string_view a_id, std::string_view b_id,
                                bool active) noexcept {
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
  if (idx >= trade_pacts_.size()) {
    return false;
  }
  if (active && trade_blocked_between(a, b)) {
    return false;
  }
  trade_pacts_[idx] = active ? 1 : 0;
  return true;
}

bool WorldState::trade_pact(std::string_view a_id, std::string_view b_id) const noexcept {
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
  return idx < trade_pacts_.size() && trade_pacts_[idx] != 0;
}

bool WorldState::can_trade(std::string_view a_id, std::string_view b_id) const noexcept {
  if (a_id == b_id) {
    return false;
  }
  const std::size_t a = find_country_index(a_id);
  const std::size_t b = find_country_index(b_id);
  return !trade_blocked_between(a, b);
}

double WorldState::national_gdp(std::string_view country_id) const noexcept {
  return national_gdp_of(regions_, country_id);
}

double WorldState::usd_per_gdp_unit(std::string_view country_id) const noexcept {
  const auto* c = find_country(country_id);
  return c ? c->usd_per_unit : 0.0;
}

double WorldState::convert_treasury(std::string_view from_id, std::string_view to_id,
                                    double amount) const noexcept {
  const double from_rate = usd_per_gdp_unit(from_id);
  const double to_rate = usd_per_gdp_unit(to_id);
  if (from_rate > 0.0 && to_rate > 0.0) {
    return amount * from_rate / to_rate;
  }
  return amount;
}

namespace {
/// A year's income from agreements that would each bring `incomes` alone: the
/// best counts in full, each further one k_pact_next_share of the one before.
[[nodiscard]] double overlapping_income(std::vector<double> incomes) {
  std::sort(incomes.begin(), incomes.end(), std::greater<>());
  double total = 0.0;
  double share = 1.0;
  for (const double income : incomes) {
    total += share * income;
    share *= clamp01(EconomyParams::k_pact_next_share);
  }
  return total;
}
} // namespace

double WorldState::trade_pact_yearly_income(std::string_view a_id,
                                            std::string_view b_id) const noexcept {
  const double ga = national_gdp(a_id);
  const auto alone = [&](std::string_view other) {
    // Their GDP in a's units, so "smaller" compares like with like.
    return EconomyParams::k_pact_income_rate *
           std::min(ga, convert_treasury(other, a_id, national_gdp(other)));
  };
  std::vector<double> incomes;
  for (const auto& c : countries_) {
    if (c.id != b_id && trade_pact(a_id, c.id)) {
      incomes.push_back(alone(c.id));
    }
  }
  const double without = overlapping_income(incomes);
  incomes.push_back(alone(b_id));
  return overlapping_income(std::move(incomes)) - without;
}

void WorldState::apply_trade_pacts_day() noexcept {
  const std::size_t n = countries_.size();
  for (auto& country : countries_) {
    country.last_pact_income = 0.0;
    country.trade_pact_count = 0;
  }
  if (n < 2 || trade_pacts_.size() != (n * (n - 1)) / 2) {
    return;
  }
  // Income depends on GDP only, which paying the treasury does not move, so
  // the pair order cannot change the result.
  std::vector<std::vector<double>> incomes(n);
  std::vector<double> gdp(n, -1.0);
  const auto gdp_of = [&](std::size_t i) {
    if (gdp[i] < 0.0) gdp[i] = national_gdp(countries_[i].id);
    return gdp[i];
  };
  const auto alone = [&](std::size_t i, std::size_t j) {
    return EconomyParams::k_pact_income_rate *
           std::min(gdp_of(i), convert_treasury(countries_[j].id, countries_[i].id, gdp_of(j)));
  };
  for (std::size_t i = 0; i < n; ++i) {
    for (std::size_t j = i + 1; j < n; ++j) {
      if (trade_pacts_[pair_index(i, j, n)] == 0) {
        continue;
      }
      incomes[i].push_back(alone(i, j));
      incomes[j].push_back(alone(j, i));
    }
  }
  for (std::size_t i = 0; i < n; ++i) {
    if (incomes[i].empty()) {
      continue;
    }
    auto& c = countries_[i];
    c.trade_pact_count = static_cast<int>(incomes[i].size());
    const double daily = overlapping_income(std::move(incomes[i])) / MacroParams::k_days_per_year;
    c.treasury = clamp_low_zero(c.treasury + daily);
    c.period.trade += daily;
    c.last_pact_income = daily;
  }
}

void WorldState::apply_relations_day() noexcept {
  const std::size_t n = countries_.size();
  const std::size_t pairs = n < 2 ? 0 : (n * (n - 1)) / 2;
  if (n < 2 || relations_.size() != pairs || stances_.size() != n * n ||
      alliances_.size() != pairs || sanctions_.size() != n * n ||
      wars_.size() != pairs) {
    rebuild_relations();
  }
  if (trade_pacts_.size() != pairs) {
    trade_pacts_.assign(pairs, 0);
  }
  for (std::size_t i = 0; i < n; ++i) {
    for (std::size_t j = i + 1; j < n; ++j) {
      const double stance_ij = stances_[i * n + j];
      const double stance_ji = stances_[j * n + i];
      const std::size_t pair = pair_index(i, j, n);
      const bool pact = trade_pacts_[pair] != 0;
      const bool pushed = stance_ij != 0.0 || stance_ji != 0.0 || pact;
      // A trade agreement lifts the pair's target by k_pact_relation_lift,
      // up to k_pact_relation_target (never lowers a warmer target).
      const double stance_target = 0.5 * (stance_ij + stance_ji);
      const double target =
          !pushed ? EconomyParams::k_default_relation
          : pact  ? pact_relation_target(stance_target)
                  : stance_target;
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
      // Trade agreements end once the pair cannot trade.
      if (trade_pacts_[idx] != 0 && (wartime || either_sanctions || !not_hostile)) {
        trade_pacts_[idx] = 0;
      }
    }
  }
}

} // namespace gsg
