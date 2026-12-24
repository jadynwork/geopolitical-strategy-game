// Society rules: stability, unemployment, education, healthcare,
// corruption, approval, inflation, interest rates and crime.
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

void WorldState::apply_stability_day() noexcept {
  const OwnedRegions owned_regions(countries_, regions_);
  for (const auto& country : countries_) {
    const bool broke = country.treasury == 0.0;
    const double debt_ratio =
        debt_ratio_of(country.debt, national_gdp_of(owned_regions.of(country), country.id));
    // Debt unsettles people when lenders start charging for it (fiscal
    // stress), not by its size alone: unrest scales with the risk premium,
    // which is 0 below the safe debt ratio (macro.hpp).
    const double premium =
        country_premium(country, debt_ratio);
    double debt_unrest = EconomyParams::k_debt_unrest_rate * premium;
    if (debt_unrest > EconomyParams::k_debt_unrest_cap) {
      debt_unrest = EconomyParams::k_debt_unrest_cap;
    }
    // Stage 3: with the budget in GDP units an empty treasury just means the
    // deficit is borrowed, which is normal. It unsettles people in
    // proportion to fiscal stress: the risk premium over its cap.
    double broke_raise = EconomyParams::k_placeholder_broke_unrest_raise;
    if (country.macro.fiscal_calibrated()) {
      broke_raise *= premium / MacroParams::k_risk_premium_cap;
    }
    for (auto& region : owned_regions.of(country)) {
      if (broke) {
        const double before = region.unrest;
        region.unrest = clamp01(region.unrest + broke_raise);
        note_unrest(region, UnrestCause::FiscalStress, before);
      }
      // Calibrated countries recover toward baseline even with an empty
      // treasury: the empty treasury is only unsettling through the premium
      // (raised above). Without this, a country stuck at zero cash could
      // never calm down, and its unrest would feed back into output and
      // unemployment with no way out. Uncalibrated countries keep the
      // original rule: no recovery while broke.
      if (!broke || country.macro.fiscal_calibrated()) {
        const double baseline = clamp01(region.baseline_unrest);
        const double delta = baseline - region.unrest;
        // Flat step near the baseline, proportional pull far from it, so a
        // chronic pressure settles at baseline + pressure / rate instead of
        // climbing until the region rebels (balance D-008).
        // P2e: trusted institutions absorb shocks; measured against the
        // calibrated trust, so the start is unchanged.
        double trust_scale = 1.0;
        if (country.inertia.seeded &&
            country.inertia.institutional_trust != country.inertia.anchor[1]) {
          trust_scale =
              (InertiaParams::k_recovery_trust_base +
               InertiaParams::k_recovery_trust_slope * country.inertia.institutional_trust) /
              (InertiaParams::k_recovery_trust_base +
               InertiaParams::k_recovery_trust_slope * country.inertia.anchor[1]);
        }
        const double proportional = EconomyParams::k_unrest_recover_rate * trust_scale *
                                    (delta < 0.0 ? -delta : delta);
        const double step =
            proportional > EconomyParams::k_placeholder_stable_unrest_recover
                ? proportional
                : EconomyParams::k_placeholder_stable_unrest_recover;
        const double before = region.unrest;
        if (delta > 0.0) {
          region.unrest = clamp01(region.unrest + (delta < step ? delta : step));
        } else if (delta < 0.0 && !region.rebelling) {
          // Rebelling regions do not drift unrest downward.
          const double down = -delta;
          region.unrest = clamp01(region.unrest - (down < step ? down : step));
        }
        note_unrest(region, UnrestCause::Recovery, before);
      }
      if (debt_unrest > 0.0) {
        const double before = region.unrest;
        region.unrest = clamp01(region.unrest + debt_unrest);
        note_unrest(region, UnrestCause::FiscalStress, before);
      }
      // Stage 2: conditions the region already had at calibration are its
      // normal. Offset their threshold pushes while they persist.
      if (region.chronic_unrest > 0.0) {
        const double now = chronic_pressure(region, country);
        const double before = region.unrest;
        region.unrest =
            clamp01(region.unrest - (now < region.chronic_unrest ? now : region.chronic_unrest));
        note_unrest(region, UnrestCause::LongStanding, before);
      }
    }
  }
}

void WorldState::apply_unemployment_day() noexcept {
  const std::size_t n = countries_.size();
  std::vector<char> at_war_flag(n, 0);
  std::vector<char> rebelling_flag(n, 0);
  for (std::size_t i = 0; i < n; ++i) {
    at_war_flag[i] = at_war_at(i) ? 1 : 0;
  }
  for (const auto& region : regions_) {
    if (!region.rebelling) {
      continue;
    }
    if (const std::size_t i = find_country_index(region.country); i < n) {
      rebelling_flag[i] = 1;
    }
  }

  for (auto& region : regions_) {
    const double unrest = clamp01(region.unrest);
    // Natural rate (calibrated from the real starting figure) minus Okun's
    // β·output gap. Unrest above the region's normal level adds joblessness.
    const std::size_t owner_index = find_country_index(region.country);
    const CountryState* macro_owner = owner_index < n ? &countries_[owner_index] : nullptr;
    double natural = EconomyParams::k_default_unemployment;
    double okun = 0.0;
    double unrest_above = unrest;
    if (macro_owner != nullptr && macro_owner->macro.calibrated()) {
      natural = macro_owner->macro.natural_unemployment;
      okun = -MacroParams::k_okun * macro_owner->macro.output_gap;
      unrest_above = unrest - clamp01(region.baseline_unrest);
      if (unrest_above < 0.0) {
        unrest_above = 0.0;
      }
    }
    double target = natural + okun +
                    EconomyParams::k_unemployment_unrest_weight * unrest_above;

    double gdp_pressure =
        EconomyParams::k_unemployment_gdp_drop_weight * clamp_low_zero(region.gdp_drop);
    if (gdp_pressure > EconomyParams::k_unemployment_gdp_drop_cap) {
      gdp_pressure = EconomyParams::k_unemployment_gdp_drop_cap;
    }
    // Calibrated countries get the output → jobs link from Okun's law on the
    // gap; a one-day GDP drop would count it twice.
    if (macro_owner == nullptr || !macro_owner->macro.calibrated()) {
      target += gdp_pressure;
    }
    target += EconomyParams::k_unemployment_shortage_weight *
              (1.0 - resource_input_coverage(region));

    const CountryState* owner = macro_owner;
    if (owner_index < n && at_war_flag[owner_index] != 0) {
      target += EconomyParams::k_unemployment_war_pressure *
                wartime_strain(countries_[owner_index]);
    }
    if (owner_index < n && rebelling_flag[owner_index] != 0) {
      target += EconomyParams::k_unemployment_rebellion_pressure;
    }
    const double education = clamp01(region.education);
    const double education_above = education - EconomyParams::k_default_education;
    // Stage 2: education still drifts toward a placeholder target in its own
    // system, so a calibrated country does not take this relief yet (same
    // rule as the GDP level channel; ECONOMY_PLAN stage 7).
    const bool calibrated_owner = macro_owner != nullptr && macro_owner->macro.calibrated();
    if (education_above > 0.0 && !calibrated_owner) {
      target -= EconomyParams::k_unemployment_education_relief * education_above;
    }
    if (owner != nullptr) {
      target -= EconomyParams::k_unemployment_investment_relief *
                service_running(*owner, Service::Infrastructure);
      const double spend_above =
          service_running(*owner, Service::PublicSpending) - EconomyParams::k_default_spending_level;
      if (spend_above > 0.0) {
        target -= EconomyParams::k_unemployment_spending_relief * spend_above;
      }
    }
    if (macro_owner != nullptr && macro_owner->macro.calibrated()) {
      // Stage 2: the region's real starting rate is an equilibrium. Level
      // terms (education relief, shortages, ...) then act only through
      // their change since calibration.
      if (!region.unemployment_offset_set) {
        region.unemployment_offset = clamp01(region.unemployment) - target;
        region.unemployment_offset_set = true;
      }
      target += region.unemployment_offset;
    }
    target = clamp01(target);

    double unemployment = clamp01(region.unemployment);
    const double step = EconomyParams::k_unemployment_adjust_step;
    const double delta = target - unemployment;
    if (delta > 0.0) {
      unemployment = clamp01(unemployment + (delta < step ? delta : step));
    } else if (delta < 0.0) {
      const double down = -delta;
      unemployment = clamp01(unemployment - (down < step ? down : step));
    }
    region.unemployment = unemployment;

    // Joblessness above the natural rate is what people feel as a crisis.
    const double above = unemployment - natural;
    if (above > 0.0) {
      const double before = region.unrest;
      region.unrest =
          clamp01(unrest + EconomyParams::k_unemployment_unrest_pressure * above);
      note_unrest(region, UnrestCause::Unemployment, before);
    }
  }
}

void WorldState::apply_education_day() noexcept {
  for (auto& region : regions_) {
    double spend = EconomyParams::k_default_spending_level;
    if (const auto* country = find_country(region.country)) {
      spend = service_running(*country, Service::PublicSpending);
    }
    const double infra = clamp01(region.infrastructure);
    region.education = clamp01(
        region.education - EconomyParams::k_education_decay +
        EconomyParams::k_education_gain_rate * spend * (0.5 + infra));

    if (region.education < EconomyParams::k_education_low_threshold) {
      const double before = region.unrest;
      region.unrest = clamp01(region.unrest + EconomyParams::k_education_low_unrest);
      note_unrest(region, UnrestCause::Education, before);
    }
  }
}

void WorldState::apply_healthcare_day() noexcept {
  for (auto& region : regions_) {
    double spend = EconomyParams::k_default_spending_level;
    if (const auto* country = find_country(region.country)) {
      spend = service_running(*country, Service::PublicSpending);
    }
    const double infra = clamp01(region.infrastructure);
    region.healthcare = clamp01(
        region.healthcare - EconomyParams::k_healthcare_decay +
        EconomyParams::k_healthcare_gain_rate * spend * (0.5 + infra));

    if (region.healthcare < EconomyParams::k_healthcare_low_threshold) {
      const double before = region.unrest;
      region.unrest = clamp01(region.unrest + EconomyParams::k_healthcare_low_unrest);
      note_unrest(region, UnrestCause::Healthcare, before);
    }
  }
}

void WorldState::apply_corruption_day() noexcept {
  const OwnedRegions owned_regions(countries_, regions_);
  for (auto& country : countries_) {
    const double spend = service_running(country, Service::PublicSpending);
    const double baseline = EconomyParams::k_default_spending_level;
    if (spend > baseline) {
      country.corruption = clamp01(
          country.corruption -
          EconomyParams::k_corruption_spend_rate * (spend - baseline));
    } else if (spend < baseline) {
      country.corruption = clamp01(
          country.corruption +
          EconomyParams::k_corruption_spend_rate * (baseline - spend));
    }

    const double push = corruption_unrest(country.corruption);
    if (push > 0.0) {
      for (auto& region : owned_regions.of(country)) {
        const double before = region.unrest;
        region.unrest = clamp01(region.unrest + push);
        note_unrest(region, UnrestCause::Corruption, before);
      }
    }
  }
}

void WorldState::apply_approval_day() noexcept {
  const OwnedRegions owned_regions(countries_, regions_);
  for (auto& country : countries_) {
    double unrest_sum = 0.0;
    std::size_t owned = 0;
    for (const auto& region : owned_regions.of(country)) {
      unrest_sum += clamp01(region.unrest);
      ++owned;
    }
    if (owned == 0) {
      continue;
    }

    const double avg_unrest = unrest_sum / static_cast<double>(owned);
    const double spend = service_running(country, Service::PublicSpending);
    const double debt_ratio =
        debt_ratio_of(country.debt, national_gdp_of(owned_regions.of(country), country.id));
    double fiscal = country.treasury == 0.0 ? EconomyParams::k_approval_broke_penalty : 0.0;
    if (fiscal > 0.0 && country.macro.fiscal_calibrated()) {
      // Stage 3: borrowing a deficit only costs approval under fiscal stress.
      fiscal *= country_premium(country, debt_ratio) /
                MacroParams::k_risk_premium_cap;
    }
    // Voters feel the debt through its service cost (interest / GDP), not
    // the stock itself: a large debt at a low rate costs little approval,
    // and a risk premium makes the same debt hurt more.
    // Calibrated countries: the real service cost (rate − expected inflation),
    // since inflation erodes the debt (stage 3).
    double service_rate = clamp01(country.interest_rate);
    if (country.macro.calibrated()) {
      service_rate -= country.macro.expected_inflation;
      if (service_rate < 0.0) {
        service_rate = 0.0;
      }
    }
    double debt_penalty = EconomyParams::k_approval_debt_weight * debt_ratio * service_rate;
    if (debt_penalty > EconomyParams::k_approval_debt_penalty_cap) {
      debt_penalty = EconomyParams::k_approval_debt_penalty_cap;
    }
    fiscal += debt_penalty;
    double excess_unemployment = 0.0;
    for (const auto& region : owned_regions.of(country)) {
      const double natural = country.macro.calibrated()
                                 ? country.macro.natural_unemployment
                                 : EconomyParams::k_default_unemployment;
      const double above = clamp01(region.unemployment) - natural;
      if (above > 0.0) {
        excess_unemployment += above;
      }
    }
    excess_unemployment /= static_cast<double>(owned);
    double unemployment_penalty =
        EconomyParams::k_approval_unemployment_weight * excess_unemployment;
    if (unemployment_penalty > EconomyParams::k_approval_unemployment_cap) {
      unemployment_penalty = EconomyParams::k_approval_unemployment_cap;
    }
    // Stage 3: calibrated countries feel inflation above what they expected.
    double approval_inflation_reference = EconomyParams::k_default_inflation;
    if (country.macro.calibrated() &&
        country.macro.expected_inflation > approval_inflation_reference) {
      approval_inflation_reference = country.macro.expected_inflation;
    }
    const double inflation_gap =
        clamp_inflation(country.inflation) - approval_inflation_reference;
    double inflation_penalty = 0.0;
    if (inflation_gap > 0.0) {
      inflation_penalty = EconomyParams::k_approval_inflation_weight * inflation_gap;
      if (inflation_penalty > EconomyParams::k_approval_inflation_cap) {
        inflation_penalty = EconomyParams::k_approval_inflation_cap;
      }
    }
    // Output per person against the reference economy. Region gdp is already
    // a per-person index (k_default_region_gdp is the reference; see the
    // roster SOURCES.md), so take its population-weighted mean rather than
    // dividing summed GDP by headcount again. Rebelling regions are already
    // out of national GDP; leave them out of the headcount too.
    double living = 0.0;
    double living_population = 0.0;
    double living_output = 0.0;
    for (const auto& region : owned_regions.of(country)) {
      if (region.rebelling) {
        continue;
      }
      const double people = clamp_low_zero(region.population);
      living_population += people;
      living_output += clamp_low_zero(region.gdp) * people;
    }
    if (living_population > 0.0) {
      // Stage 3: calibrated countries judge living standards against their
      // own start (growth pleases, decline hurts), not the world average,
      // which would fix poorer countries' approval low forever.
      const double reference =
          country.macro.calibrated() && country.macro.start_output_per_person > 0.0
              ? country.macro.start_output_per_person * EconomyParams::k_default_region_gdp
              : EconomyParams::k_default_region_gdp;
      const double ratio = (living_output / living_population) / reference;
      living = EconomyParams::k_approval_living_weight * (ratio - 1.0);
      const double cap = EconomyParams::k_approval_living_cap;
      if (living > cap) {
        living = cap;
      } else if (living < -cap) {
        living = -cap;
      }
    }
    const double target = clamp01(
        EconomyParams::k_default_approval -
        EconomyParams::k_approval_unrest_weight * avg_unrest +
        EconomyParams::k_approval_spend_weight *
            (spend - EconomyParams::k_default_spending_level) -
        fiscal - unemployment_penalty - inflation_penalty + living -
        FiscalParams::k_approval_tax_rise * tax_shock(country) -
        FiscalParams::k_approval_tax_burden * tax_burden(country) -
        FiscalParams::k_approval_service_cut * service_cut(country) +
        FiscalParams::k_approval_better *
            clamp_low_zero(services_felt(country) - services_used_to(country)));

    double approval = clamp01(country.approval);
    const double step = EconomyParams::k_approval_adjust_step;
    const double delta = target - approval;
    if (delta > 0.0) {
      approval = clamp01(approval + (delta < step ? delta : step));
    } else if (delta < 0.0) {
      const double down = -delta;
      approval = clamp01(approval - (down < step ? down : step));
    }
    country.approval = approval;

    if (country.approval < EconomyParams::k_approval_low_threshold) {
      for (auto& region : owned_regions.of(country)) {
        const double before = region.unrest;
        region.unrest =
            clamp01(region.unrest + EconomyParams::k_approval_low_unrest);
        note_unrest(region, UnrestCause::Approval, before);
      }
    }
  }
}

void WorldState::apply_inflation_day() noexcept {
  const OwnedRegions owned_regions(countries_, regions_);
  for (auto& country : countries_) {
    const double spend = clamp01(country.spending_level);
    // Expectations-augmented Phillips curve (macro.hpp): expected inflation
    // plus κ·output gap, plus supply shocks (domestic prices) and the fiscal
    // demand impulse. Debt no longer raises inflation directly; it works
    // through the risk premium on the interest rate.
    const bool calibrated = country.macro.calibrated();
    const double expected =
        calibrated ? country.macro.expected_inflation : EconomyParams::k_default_inflation;
    const double gap_term =
        calibrated ? MacroParams::k_phillips_slope * country.macro.output_gap : 0.0;
    const double spend_above = spend - EconomyParams::k_default_spending_level;
    const double spend_term =
        EconomyParams::k_inflation_spend_weight * (spend_above > 0.0 ? spend_above : 0.0) +
        FiscalParams::k_rush_inflation * spending_rush(country);
    const double price_index = (country.domestic_food_price + country.domestic_energy_price +
                                country.domestic_materials_price) /
                               3.0;
    const double price_gap = price_index - 1.0;
    const double price_term =
        price_gap > 0.0 ? EconomyParams::k_inflation_price_weight * price_gap : 0.0;
    // Stage 5: import prices from the real exchange rate (external.hpp).
    const double import_term =
        calibrated && country.external.active() ? country.external_explain.import_inflation
                                                : 0.0;
    // Stage 6a: prices stay higher while imported inputs are missing.
    const double scarcity_term =
        calibrated && country.industry.active() ? country.industry_explain.scarcity_inflation
                                                : 0.0;
    const double target = clamp_inflation(expected + gap_term + spend_term + price_term +
                                          import_term + scarcity_term);
    country.macro_explain.phillips_import = import_term;
    country.macro_explain.phillips_scarcity = scarcity_term;
    country.macro_explain.phillips_expected = expected;
    country.macro_explain.phillips_gap = gap_term;
    country.macro_explain.phillips_supply = price_term;
    country.macro_explain.phillips_fiscal = spend_term;
    country.macro_explain.inflation_target = target;

    double inflation = clamp_inflation(country.inflation);
    const double step = EconomyParams::k_inflation_adjust_step;
    const double delta = target - inflation;
    if (delta > 0.0) {
      inflation = clamp_inflation(inflation + (delta < step ? delta : step));
    } else if (delta < 0.0) {
      const double down = -delta;
      inflation = clamp_inflation(inflation - (down < step ? down : step));
    }
    country.inflation = inflation;

    if (country.inflation > EconomyParams::k_inflation_high_threshold) {
      for (auto& region : owned_regions.of(country)) {
        const double before = region.unrest;
        region.unrest =
            clamp01(region.unrest + EconomyParams::k_inflation_high_unrest);
        note_unrest(region, UnrestCause::Inflation, before);
      }
    }
  }
}

void WorldState::apply_interest_rate_day() noexcept {
  const OwnedRegions owned_regions(countries_, regions_);
  for (auto& country : countries_) {
    // Taylor rule for the policy rate plus a sovereign risk premium once
    // debt / GDP passes the safe ratio (macro.hpp).
    const double debt_ratio =
        debt_ratio_of(country.debt, national_gdp_of(owned_regions.of(country), country.id));
    const double premium =
        country_premium(country, debt_ratio);
    const double policy = macro_policy_rate(country);
    const double target = clamp01(policy + premium);
    country.macro_explain.risk_premium = premium;
    country.macro_explain.debt_ratio = debt_ratio;

    double rate = clamp01(country.interest_rate);
    const double step = EconomyParams::k_interest_rate_adjust_step;
    const double delta = target - rate;
    if (delta > 0.0) {
      rate = clamp01(rate + (delta < step ? delta : step));
    } else if (delta < 0.0) {
      const double down = -delta;
      rate = clamp01(rate - (down < step ? down : step));
    }
    country.interest_rate = rate;
    // Debt interest is charged once in apply_economy_day (paid from treasury).
  }
}

void WorldState::apply_crime_day() noexcept {
  for (auto& region : regions_) {
    const double unemployment = clamp01(region.unemployment);
    const double target = clamp01(EconomyParams::k_crime_base +
                                  EconomyParams::k_crime_unemployment_weight * unemployment);

    double crime = clamp01(region.crime);
    const double step = EconomyParams::k_crime_adjust_step;
    const double delta = target - crime;
    if (delta > 0.0) {
      crime = clamp01(crime + (delta < step ? delta : step));
    } else if (delta < 0.0) {
      const double down = -delta;
      crime = clamp01(crime - (down < step ? down : step));
    }
    region.crime = crime;

    if (region.crime > EconomyParams::k_crime_high_threshold) {
      const double before = region.unrest;
      region.unrest = clamp01(region.unrest + EconomyParams::k_crime_high_unrest);
      note_unrest(region, UnrestCause::Crime, before);
    }
  }
}

} // namespace gsg
