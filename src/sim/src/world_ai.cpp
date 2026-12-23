// AI governments: how computer-run countries set their policy sliders.
#include "gsg/sim/world_state.hpp"
#include "world_state_detail.hpp"
#include "gsg/sim/assessment.hpp"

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

namespace {

struct AiWeights {
  double tax_tighten;
  double tax_ease;
  double spend_cut;
  double spend_ease;
  double welfare;
  double health;
  double invest;
  double military_war;
  double military_cut;
  double repay;
  double shortage;
  double approval;
};

[[nodiscard]] AiWeights ai_weights(GovernmentPersonality personality) noexcept {
  switch (personality) {
  case GovernmentPersonality::growth:
    return {0.70, 0.80, 0.60, 0.75, 0.50, 0.45, 1.00, 0.40, 0.55, 0.50, 0.90, 0.40};
  case GovernmentPersonality::austerity:
    return {1.00, 0.55, 1.00, 0.55, 0.40, 0.30, 0.45, 0.35, 0.90, 1.00, 0.65, 0.25};
  case GovernmentPersonality::populist:
    return {0.60, 1.00, 0.55, 1.00, 1.00, 0.90, 0.55, 0.30, 0.45, 0.30, 0.95, 1.00};
  case GovernmentPersonality::militarist:
    return {0.85, 0.55, 0.70, 0.60, 0.40, 0.35, 0.50, 1.00, 0.35, 0.60, 0.70, 0.30};
  }
  return {0.70, 0.70, 0.70, 0.70, 0.50, 0.45, 0.60, 0.45, 0.55, 0.55, 0.75, 0.40};
}

[[nodiscard]] double clamp_unit(double value) noexcept {
  if (value < 0.0) {
    return 0.0;
  }
  if (value > 1.0) {
    return 1.0;
  }
  return value;
}

[[nodiscard]] double larger_of(double a, double b) noexcept { return a > b ? a : b; }

[[nodiscard]] double stock_shortage(double stock, double daily_use) noexcept {
  const double reserve = daily_use * EconomyParams::k_resource_shortage_coverage_days;
  if (!(reserve > 0.0)) {
    return 0.0;
  }
  const double held = stock > 0.0 ? stock : 0.0;
  if (held >= reserve) {
    return 0.0;
  }
  return 1.0 - held / reserve;
}

void pull_slider(double& slot, double target, double lo, double hi) noexcept {
  if (target < lo) {
    target = lo;
  }
  if (target > hi) {
    target = hi;
  }
  slot = move_toward(slot, target, EconomyParams::k_ai_slider_step);
}

} // namespace

GovernmentPersonality government_personality(std::string_view iso_or_id) noexcept {
  std::uint32_t hash = 2166136261u;
  for (const char ch : iso_or_id) {
    auto c = static_cast<unsigned char>(ch);
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<unsigned char>(c - 'A' + 'a');
    }
    hash ^= c;
    hash *= 16777619u;
  }
  return static_cast<GovernmentPersonality>(hash % 4u);
}

GovernmentPersonality country_personality(const CountryState& country) noexcept {
  if (country.politics.personality != PoliticsState::k_no_personality &&
      country.politics.personality < 4) {
    return static_cast<GovernmentPersonality>(country.politics.personality);
  }
  return government_personality(country.iso2.empty() ? std::string_view{country.id}
                                                     : std::string_view{country.iso2});
}

void WorldState::apply_ai_governments() noexcept {
  const auto neighbours = land_neighbours(*this);
  for (std::size_t ci = 0; ci < countries_.size(); ++ci) {
    auto& country = countries_[ci];
    if (!player_country_id_.empty() && country.id == player_country_id_) {
      continue;
    }

    const GovernmentPersonality personality = country_personality(country);
    const AiWeights w = ai_weights(personality);

    double unemployment_sum = 0.0;
    double food_short = 0.0;
    double energy_short = 0.0;
    double materials_short = 0.0;
    double growth_sum = 0.0;
    int growth_samples = 0;
    double drop_sum = 0.0;
    int owned = 0;
    for (const auto& region : regions_) {
      if (region.country != country.id) {
        continue;
      }
      ++owned;
      unemployment_sum += clamp01(region.unemployment);
      const double population = region.population > 0.0 ? region.population : 0.0;
      food_short += stock_shortage(
          region.food, population * EconomyParams::k_food_consumption_per_population);
      energy_short += stock_shortage(
          region.energy, population * EconomyParams::k_energy_consumption_per_population);
      materials_short += stock_shortage(
          region.materials, population * EconomyParams::k_materials_consumption_per_population);
      drop_sum += clamp_low_zero(region.gdp_drop);
      if (region.gdp_at_day_start > 0.0) {
        growth_sum += (region.gdp - region.gdp_at_day_start) / region.gdp_at_day_start;
        ++growth_samples;
      }
    }

    const double owned_d = static_cast<double>(owned > 0 ? owned : 1);
    const double unemployment = owned > 0 ? unemployment_sum / owned_d
                                          : EconomyParams::k_default_unemployment;
    if (owned > 0) {
      food_short /= owned_d;
      energy_short /= owned_d;
      materials_short /= owned_d;
    }

    double growth = 0.0;
    if (growth_samples > 0) {
      growth = growth_sum / static_cast<double>(growth_samples);
    } else if (owned > 0 && drop_sum > 0.0) {
      growth = -(drop_sum / owned_d);
    }
    const double national_gdp = national_gdp_of(regions_, country.id);
    if (national_gdp > 0.0) {
      growth += country.period.gdp_trend / national_gdp;
    }

    double deficit = 0.0;
    if (country.period.budget_balance < 0.0) {
      double scale = national_gdp * EconomyParams::k_ai_deficit_gdp_fraction;
      if (scale < EconomyParams::k_ai_deficit_min_scale) {
        scale = EconomyParams::k_ai_deficit_min_scale;
      }
      deficit = clamp_unit(-country.period.budget_balance / scale);
    }

    const double debt_ratio = debt_ratio_of(country.debt, national_gdp);
    double debt_pressure = 0.0;
    if (debt_ratio > EconomyParams::k_ai_debt_ignore_ratio) {
      debt_pressure = clamp_unit((debt_ratio - EconomyParams::k_ai_debt_ignore_ratio) /
                                 (1.0 - EconomyParams::k_ai_debt_ignore_ratio));
    }

    const double inflation = clamp_inflation(country.inflation);
    double inflation_pressure = 0.0;
    if (inflation > EconomyParams::k_default_inflation) {
      inflation_pressure =
          clamp_unit((inflation - EconomyParams::k_default_inflation) /
                     EconomyParams::k_ai_inflation_full_gap);
    }

    double unemployment_pressure = 0.0;
    if (unemployment > EconomyParams::k_default_unemployment) {
      unemployment_pressure =
          clamp_unit((unemployment - EconomyParams::k_default_unemployment) /
                     EconomyParams::k_ai_unemployment_full_gap);
    }

    const double approval = clamp01(country.approval);
    double disapproval = 0.0;
    if (approval < EconomyParams::k_default_approval) {
      disapproval = clamp_unit((EconomyParams::k_default_approval - approval) /
                               EconomyParams::k_ai_approval_full_gap);
    }

    double weak_growth = 0.0;
    double strong_growth = 0.0;
    if (growth < -EconomyParams::k_ai_growth_deadzone) {
      weak_growth = clamp_unit(-growth / EconomyParams::k_ai_growth_full);
    } else if (growth > EconomyParams::k_ai_growth_deadzone) {
      strong_growth = clamp_unit(growth / EconomyParams::k_ai_growth_full);
    }

    double fiscal = deficit;
    if (debt_pressure > fiscal) {
      fiscal = debt_pressure;
    }
    if (inflation_pressure > fiscal) {
      fiscal = inflation_pressure;
    }

    double social = unemployment_pressure;
    const double growth_pressure = weak_growth * 0.85;
    if (growth_pressure > social) {
      social = growth_pressure;
    }
    const double approval_pressure = disapproval * w.approval;
    if (approval_pressure > social) {
      social = approval_pressure;
    }
    if (strong_growth > 0.0) {
      social *= 1.0 - 0.5 * strong_growth;
    }
    if (fiscal < EconomyParams::k_ai_pressure_deadband) {
      fiscal = 0.0;
    }
    if (social < EconomyParams::k_ai_pressure_deadband) {
      social = 0.0;
    }

    double tighten = fiscal;
    double ease = social;
    // Both can be true. The stronger signal keeps its full weight and the
    // other is damped, so a deficit still tightens while high unemployment
    // can fund a limited stimulus. Targets below are offsets from the
    // defaults, so a lasting signal stops once the slider arrives.
    if (tighten > 0.0 && ease > 0.0) {
      if (tighten >= ease) {
        ease *= 0.35;
      } else {
        tighten *= 0.35;
      }
    }

    bool fighting = false;
    for (const auto& other : countries_) {
      if (other.id != country.id && at_war(country.id, other.id)) {
        fighting = true;
        break;
      }
    }

    const double job_need = larger_of(unemployment_pressure, weak_growth);
    const double care_need = larger_of(unemployment_pressure, disapproval);
    const double shortage_scale = tighten > 0.5 ? 0.40 : 1.0;
    const double growth_sector = personality == GovernmentPersonality::growth ? 1.0 : 0.50;

    const double tax_target = EconomyParams::k_default_tax_rate +
                              0.12 * tighten * w.tax_tighten - 0.10 * ease * w.tax_ease;
    pull_slider(country.tax_rate, tax_target, EconomyParams::k_ai_tax_min,
                EconomyParams::k_ai_tax_max);

    const double spend_target = EconomyParams::k_default_spending_level -
                                0.15 * tighten * w.spend_cut + 0.12 * ease * w.spend_ease;
    pull_slider(country.spending_level, spend_target, EconomyParams::k_ai_spend_min,
                EconomyParams::k_ai_spend_max);

    // The peacetime budget is the country's own (D-058): the one it started
    // with, or the default in worlds without sourced figures.
    const double peacetime = country.inertia.seeded && country.inertia.army_start >= 0.0
                                 ? country.inertia.army_start_budget
                                 : EconomyParams::k_default_military_spending;
    // Cuts and build-ups are in proportion to it, tuned at the default budget.
    const double size = peacetime / EconomyParams::k_default_military_spending;
    double military_target = peacetime - size * 0.06 * tighten * w.military_cut;
    if (fighting) {
      double war_bump = 0.18 * w.military_war;
      if (tighten > 0.5 && personality != GovernmentPersonality::militarist) {
        war_bump *= 0.35;
      }
      military_target += size * war_bump;
    }
    // P2f: a fast-rising neighbour with a growing army ("rising power").
    military_target += size * rising_power_military(*this, ci, neighbours);
    pull_slider(country.military_spending, military_target,
                std::min(0.5 * peacetime, EconomyParams::k_ai_military_min),
                std::max(peacetime, EconomyParams::k_ai_military_max));

    const double invest_target = 0.16 * ease * w.invest * (0.45 + 0.55 * job_need);
    pull_slider(country.infrastructure_investment, invest_target, 0.0,
                EconomyParams::k_ai_program_max);
    pull_slider(country.education_investment, invest_target * 0.90, 0.0,
                EconomyParams::k_ai_program_max);
    const double research_scale = personality == GovernmentPersonality::growth ? 1.0 : 0.70;
    pull_slider(country.research_spending, invest_target * research_scale, 0.0,
                EconomyParams::k_ai_program_max);

    const double welfare_target = 0.22 * ease * w.welfare * (0.35 + 0.65 * care_need);
    pull_slider(country.welfare_spending, welfare_target, 0.0, EconomyParams::k_ai_program_max);

    const double health_target = 0.12 * ease * w.health * (0.30 + 0.70 * care_need);
    pull_slider(country.healthcare_investment, health_target, 0.0, EconomyParams::k_ai_program_max);

    pull_slider(country.anti_corruption_spending, 0.0, 0.0, EconomyParams::k_ai_program_max);

    double police_target = 0.0;
    if (fighting && personality == GovernmentPersonality::militarist) {
      police_target = 0.16;
    }
    pull_slider(country.policing_spending, police_target, 0.0, EconomyParams::k_ai_program_max);

    double stability_target = 0.0;
    if (fighting) {
      stability_target = personality == GovernmentPersonality::militarist ? 0.14 : 0.05;
    }
    pull_slider(country.stability_spending, stability_target, 0.0, EconomyParams::k_ai_program_max);

    const double agri_target =
        0.18 * food_short * w.shortage * shortage_scale + 0.06 * ease * w.shortage;
    const double energy_target =
        0.18 * energy_short * w.shortage * shortage_scale + 0.05 * ease * growth_sector;
    const double materials_target =
        0.18 * materials_short * w.shortage * shortage_scale + 0.05 * ease * growth_sector;
    pull_slider(country.agriculture_spending, agri_target, 0.0, EconomyParams::k_ai_program_max);
    pull_slider(country.energy_spending, energy_target, 0.0, EconomyParams::k_ai_program_max);
    pull_slider(country.materials_spending, materials_target, 0.0, EconomyParams::k_ai_program_max);

    const double repay_target =
        0.25 * tighten * w.repay * (0.45 + 0.55 * larger_of(debt_pressure, deficit));
    pull_slider(country.debt_repayment, repay_target, 0.0, EconomyParams::k_ai_repay_max);
  }
  apply_ai_laws(neighbours);
  apply_ai_assessment(neighbours);
}

} // namespace gsg
