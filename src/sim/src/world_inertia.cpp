// Effort pipelines and national stocks (docs/INERTIA_ARCHITECTURE.md, phase
// P2a). The maths is in inertia.hpp; this file applies it to every seeded
// country once a day, and seeds new games from the statistics pack.
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/world_state.hpp"
#include "world_state_detail.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

namespace gsg {
using namespace detail;

EngineArray inertia_engine_inputs(const CountryState& c) noexcept {
  EngineArray in{};
  in[static_cast<std::size_t>(Engine::Economy)] =
      (clamp01(c.energy_spending) + clamp01(c.materials_spending) +
       clamp01(c.agriculture_spending) + clamp01(c.infrastructure_investment) +
       clamp01(c.research_spending)) /
      5.0;
  in[static_cast<std::size_t>(Engine::Legitimacy)] =
      (clamp01(c.stability_spending) + clamp01(c.education_investment) +
       clamp01(c.healthcare_investment) + clamp01(c.anti_corruption_spending) +
       clamp01(c.welfare_spending)) /
      5.0;
  in[static_cast<std::size_t>(Engine::Military)] = clamp01(c.military_spending);
  return in;
}

void WorldState::apply_inertia_day() noexcept {
  constexpr double dt_days = 1.0;
  constexpr double dt_years = dt_days / InertiaParams::k_days_per_year;
  const std::size_t count = countries_.size();
  // Who is at war with anyone today.
  std::vector<char> at_war_any(count, 0);
  if (count >= 2 && wars_.size() == count * (count - 1) / 2) {
    for (std::size_t i = 0; i < count; ++i) {
      for (std::size_t j = i + 1; j < count; ++j) {
        if (wars_[pair_index(i, j, count)] != 0) {
          at_war_any[i] = 1;
          at_war_any[j] = 1;
        }
      }
    }
  }
  // Veteran experience of each army, troop-weighted (P2d: doctrine follows
  // the companies' experience, a mean, so a small army of veterans counts as
  // much as a large one).
  std::unordered_map<std::string, std::pair<double, double>> veterans;
  for (const auto& co : forces_.companies()) {
    if (co.troops <= 0) {
      continue;
    }
    auto& v = veterans[co.owner];
    v.first += clamp01(co.experience) * co.troops;
    v.second += co.troops;
  }
  for (std::size_t ci = 0; ci < count; ++ci) {
    CountryState& country = countries_[ci];
    InertiaState& n = country.inertia;
    InertiaExplain e;
    if (!n.seeded) {
      country.inertia_explain = e;
      continue;
    }
    const double before = inertia_level_factor(n);
    const LawTotals laws = law_totals(country.government);
    e.input = inertia_engine_inputs(country);
    for (std::size_t k = 0; k < k_engine_count; ++k) {
      n.effort[k] = pipeline_step(n.effort[k], e.input[k], dt_days,
                                  build_lag_days(static_cast<Engine>(k), n.mass) * laws.lag);
    }
    const auto eco = static_cast<std::size_t>(Engine::Economy);
    const auto leg = static_cast<std::size_t>(Engine::Legitimacy);
    const auto mil = static_cast<std::size_t>(Engine::Military);
    // Ratchet floors arrive with P2e; until then a stock can wear down to 0.
    e.depth_target = stock_target(n.anchor[0], n.effort[eco], n.input_start[eco],
                                  InertiaParams::k_target_slope, InertiaParams::k_target_slope_down, 0.0);
    e.trust_target = stock_target(n.anchor[1], n.effort[leg], n.input_start[leg],
                                  InertiaParams::k_target_slope, InertiaParams::k_target_slope_down, 0.0);
    e.doctrine_target = stock_target(n.anchor[2], n.effort[mil], n.input_start[mil],
                                     InertiaParams::k_target_slope, InertiaParams::k_target_slope_down, 0.0);
    if (const auto v = veterans.find(country.id); v != veterans.end() && v->second.second > 0.0) {
      e.doctrine_target = std::max(e.doctrine_target, v->second.first / v->second.second);
    }
    n.industrial_depth = stock_approach(
        n.industrial_depth, e.depth_target,
        InertiaParams::k_rate_up_industrial_depth * laws.gain[eco], InertiaParams::k_rate_down,
        dt_years);
    n.institutional_trust = stock_approach(
        n.institutional_trust, e.trust_target, InertiaParams::k_rate_up_trust * laws.gain[leg],
        InertiaParams::k_rate_down, dt_years);
    if (country.government.pending_trust_hit > 0.0) {
      // An early repeal (laws.hpp): broken commitments cost trust at once.
      n.institutional_trust = clamp01(n.institutional_trust - country.government.pending_trust_hit);
      country.government.pending_trust_hit = 0.0;
    }
    n.doctrine = stock_approach(n.doctrine, e.doctrine_target,
                                InertiaParams::k_rate_up_doctrine * laws.gain[mil],
                                InertiaParams::k_rate_down, dt_years);
    if (at_war_any[ci] != 0) {
      // War weariness (P2d); trust absorbs some of it.
      n.war_exhaustion = clamp01(n.war_exhaustion + ForcesParams::k_exhaustion_per_war_day *
                                                        (1.0 - 0.5 * n.institutional_trust));
    } else {
      n.war_exhaustion = clamp01(n.war_exhaustion *
                                 (1.0 - InertiaParams::k_decay_war_exhaustion * dt_years));
    }
    if (n.war_exhaustion > 0.0) {
      country.approval =
          clamp01(country.approval - InertiaParams::k_exhaustion_approval * n.war_exhaustion);
    }
    e.level_factor = inertia_level_factor(n);
    e.level_change = before > 0.0 ? e.level_factor / before - 1.0 : 0.0;
    country.inertia_explain = e;
  }
  // Rebuilding war damage with the region's Materials (P2d): faster with a
  // higher Materials slider, slower or stalled when the stock runs short.
  for (auto& r : regions_) {
    if (!(r.war_damage > 0.0)) {
      continue;
    }
    const CountryState* owner = find_country(r.country);
    const double slider = owner ? clamp01(owner->materials_spending) : 0.0;
    double repair = std::min(r.war_damage, ForcesParams::k_repair_per_day * (0.5 + slider));
    const double cost = repair * ForcesParams::k_repair_materials;
    if (cost > r.materials) {
      repair = r.materials > 0.0 ? r.materials / ForcesParams::k_repair_materials : 0.0;
    }
    if (!(repair > 0.0)) {
      continue;
    }
    r.materials = std::max(0.0, r.materials - repair * ForcesParams::k_repair_materials);
    r.war_damage = clamp01(r.war_damage - repair);
    const double back = ForcesParams::k_war_damage_output * repair;
    r.gdp = back < 1.0 ? r.gdp / (1.0 - back) : r.gdp;
  }
}

void WorldState::seed_inertia(const std::vector<data::StatRow>& rows) {
  std::unordered_map<std::string, double> gdp_usd;
  std::unordered_map<std::string, double> manufacturing;
  std::unordered_map<std::string, double> capital_formation;
  for (const auto& row : rows) {
    if (!row.value.has_value() || row.status == data::StatStatus::Missing ||
        row.status == data::StatStatus::Unknown || !std::isfinite(*row.value) ||
        *row.value < 0.0) {
      continue;
    }
    if (row.indicator == "gdp_usd") {
      gdp_usd[row.iso3] = *row.value;
    } else if (row.indicator == "gdp_usd_imf" && gdp_usd.find(row.iso3) == gdp_usd.end()) {
      gdp_usd[row.iso3] = *row.value;
    } else if (row.indicator == "manufacturing_va_pct_gdp") {
      manufacturing[row.iso3] = *row.value;
    } else if (row.indicator == "gross_capital_formation_pct_gdp") {
      capital_formation[row.iso3] = *row.value;
    }
  }
  const auto find = [](const std::unordered_map<std::string, double>& m, const std::string& id) {
    const auto it = m.find(id);
    return it == m.end() ? -1.0 : it->second;
  };
  const auto bounded = [](double v) {
    return std::clamp(v, InertiaParams::k_seed_stock_min, InertiaParams::k_seed_stock_max);
  };
  for (auto& country : countries_) {
    InertiaState n;
    n.seeded = true;
    n.mass = mass_from_gdp_usd(find(gdp_usd, country.id));
    const double manu = find(manufacturing, country.id);
    const double capital = find(capital_formation, country.id);
    if (manu >= 0.0 || capital >= 0.0) {
      n.industrial_depth = bounded(
          ((manu >= 0.0 ? manu : 0.0) +
           InertiaParams::k_seed_capital_formation_share * (capital >= 0.0 ? capital : 0.0)) /
          InertiaParams::k_seed_depth_divisor);
    } else {
      n.industrial_depth = InertiaParams::k_seed_depth_default;
    }
    // No sourced governance index exists in the pack: trust starts from the
    // roster's approval and corruption.
    n.institutional_trust =
        bounded(0.5 * clamp01(country.approval) + 0.5 * (1.0 - clamp01(country.corruption)));
    n.doctrine = InertiaParams::k_default_doctrine;
    n.war_exhaustion = 0.0;
    n.input_start = inertia_engine_inputs(country);
    n.effort = n.input_start;
    n.anchor = {n.industrial_depth, n.institutional_trust, n.doctrine};
    country.inertia = n;
    country.inertia_explain = InertiaExplain{};
    country.government.political_capital = LawParams::k_starting_capital;
  }
}

} // namespace gsg
