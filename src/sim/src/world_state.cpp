#include "gsg/sim/world_state.hpp"

namespace gsg {
namespace {

[[nodiscard]] double clamp01(double value) noexcept {
  if (value < 0.0) {
    return 0.0;
  }
  if (value > 1.0) {
    return 1.0;
  }
  return value;
}

[[nodiscard]] double clamp_low_zero(double value) noexcept {
  return value < 0.0 ? 0.0 : value;
}

[[nodiscard]] double clamp_inflation(double value) noexcept {
  if (value < EconomyParams::k_inflation_min) {
    return EconomyParams::k_inflation_min;
  }
  if (value > EconomyParams::k_inflation_max) {
    return EconomyParams::k_inflation_max;
  }
  return value;
}

} // namespace

WorldState WorldState::from_world_data(const data::WorldData& data) {
  WorldState world;
  world.countries_.reserve(data.countries.size());
  for (const auto& c : data.countries) {
    CountryState live;
    live.id = c.id;
    live.name = c.name;
    live.iso2 = c.iso2;
    live.capital_region = c.capital_region;
    live.treasury = EconomyParams::k_placeholder_initial_treasury;
    live.debt = c.debt.has_value() ? clamp_low_zero(*c.debt) : EconomyParams::k_default_debt;
    live.debt_repayment = EconomyParams::k_default_debt_repayment;
    live.spending_level = EconomyParams::k_default_spending_level;
    live.tax_rate = EconomyParams::k_default_tax_rate;
    live.military_spending = EconomyParams::k_default_military_spending;
    live.army_strength = EconomyParams::k_placeholder_initial_army_strength;
    live.infrastructure_investment = EconomyParams::k_default_infrastructure_investment;
    live.education_investment = EconomyParams::k_default_education_investment;
    live.healthcare_investment = EconomyParams::k_default_healthcare_investment;
    live.anti_corruption_spending = EconomyParams::k_default_anti_corruption_spending;
    live.policing_spending = EconomyParams::k_default_policing_spending;
    live.welfare_spending = EconomyParams::k_default_welfare_spending;
    live.research_spending = EconomyParams::k_default_research_spending;
    live.stability_spending = EconomyParams::k_default_stability_spending;
    live.agriculture_spending = EconomyParams::k_default_agriculture_spending;
    live.energy_spending = EconomyParams::k_default_energy_spending;
    live.materials_spending = EconomyParams::k_default_materials_spending;
    live.corruption = c.corruption.has_value() ? clamp01(*c.corruption)
                                               : EconomyParams::k_default_corruption;
    live.approval = c.approval.has_value() ? clamp01(*c.approval)
                                           : EconomyParams::k_default_approval;
    live.inflation = c.inflation.has_value() ? clamp_inflation(*c.inflation)
                                             : EconomyParams::k_default_inflation;
    live.interest_rate = c.interest_rate.has_value() ? clamp01(*c.interest_rate)
                                                     : EconomyParams::k_default_interest_rate;
    world.countries_.push_back(std::move(live));
  }

  world.regions_.reserve(data.regions.size());
  for (const auto& r : data.regions) {
    RegionState live;
    live.id = r.id;
    live.country = r.country;
    live.name = r.name;
    live.unrest = clamp01(r.unrest);
    live.baseline_unrest = live.unrest;
    live.production = EconomyParams::k_placeholder_region_production;
    live.high_unrest_days = 0;
    live.rebelling = false;
    live.population = r.population.has_value()
                          ? clamp_low_zero(*r.population)
                          : EconomyParams::k_default_region_population;
    live.infrastructure = r.infrastructure.has_value()
                              ? clamp01(*r.infrastructure)
                              : EconomyParams::k_default_infrastructure;
    live.unemployment = r.unemployment.has_value() ? clamp01(*r.unemployment)
                                                   : EconomyParams::k_default_unemployment;
    const double starting_stock =
        EconomyParams::starting_resource_stock(live.population);
    live.food = r.food.has_value() ? clamp_low_zero(*r.food) : starting_stock;
    live.energy = r.energy.has_value() ? clamp_low_zero(*r.energy) : starting_stock;
    live.materials =
        r.materials.has_value() ? clamp_low_zero(*r.materials) : starting_stock;
    live.education = r.education.has_value() ? clamp01(*r.education)
                                             : EconomyParams::k_default_education;
    live.healthcare = r.healthcare.has_value() ? clamp01(*r.healthcare)
                                               : EconomyParams::k_default_healthcare;
    live.crime = r.crime.has_value() ? clamp01(*r.crime) : EconomyParams::k_default_crime;
    live.gdp = r.gdp.has_value() ? clamp_low_zero(*r.gdp) : EconomyParams::k_default_region_gdp;
    world.regions_.push_back(std::move(live));
  }
  return world;
}

const CountryState* WorldState::find_country(std::string_view id) const noexcept {
  for (const auto& c : countries_) {
    if (c.id == id) {
      return &c;
    }
  }
  return nullptr;
}

CountryState* WorldState::find_country(std::string_view id) noexcept {
  for (auto& c : countries_) {
    if (c.id == id) {
      return &c;
    }
  }
  return nullptr;
}

bool WorldState::set_spending_level(std::string_view country_id, double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->spending_level = clamp01(level);
  return true;
}

bool WorldState::set_tax_rate(std::string_view country_id, double rate) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->tax_rate = clamp01(rate);
  return true;
}

bool WorldState::set_military_spending(std::string_view country_id, double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->military_spending = clamp01(level);
  return true;
}

bool WorldState::set_infrastructure_investment(std::string_view country_id,
                                               double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->infrastructure_investment = clamp01(level);
  return true;
}

bool WorldState::set_education_investment(std::string_view country_id,
                                          double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->education_investment = clamp01(level);
  return true;
}

bool WorldState::set_healthcare_investment(std::string_view country_id,
                                           double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->healthcare_investment = clamp01(level);
  return true;
}

bool WorldState::set_anti_corruption_spending(std::string_view country_id,
                                              double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->anti_corruption_spending = clamp01(level);
  return true;
}

bool WorldState::set_policing_spending(std::string_view country_id,
                                       double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->policing_spending = clamp01(level);
  return true;
}

bool WorldState::set_welfare_spending(std::string_view country_id,
                                      double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->welfare_spending = clamp01(level);
  return true;
}

bool WorldState::set_research_spending(std::string_view country_id,
                                       double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->research_spending = clamp01(level);
  return true;
}

bool WorldState::set_stability_spending(std::string_view country_id,
                                        double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->stability_spending = clamp01(level);
  return true;
}

bool WorldState::set_agriculture_spending(std::string_view country_id,
                                          double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->agriculture_spending = clamp01(level);
  return true;
}

bool WorldState::set_energy_spending(std::string_view country_id,
                                     double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->energy_spending = clamp01(level);
  return true;
}

bool WorldState::set_materials_spending(std::string_view country_id,
                                        double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->materials_spending = clamp01(level);
  return true;
}

bool WorldState::set_debt_repayment(std::string_view country_id, double level) noexcept {
  auto* country = find_country(country_id);
  if (country == nullptr) {
    return false;
  }
  country->debt_repayment = clamp01(level);
  return true;
}

void WorldState::apply_economy_day() noexcept {
  for (auto& country : countries_) {
    double base = 0.0;
    double national_gdp = 0.0;
    std::size_t owned = 0;
    for (const auto& region : regions_) {
      if (region.country != country.id) {
        continue;
      }
      ++owned;
      // Rebelling regions contribute no GDP to the country that day.
      if (!region.rebelling) {
        national_gdp += clamp_low_zero(region.gdp);
      }
      const double infra = clamp01(region.infrastructure);
      // Population scale vs fixed new-game default (not a stored start pop).
      const double pop_scale =
          clamp_low_zero(region.population) /
          EconomyParams::k_default_region_population;
      const double effective_production =
          region.production * (0.5 + infra) * pop_scale;
      base += effective_production * (1.0 - clamp01(region.unrest));
    }

    const double tax = clamp01(country.tax_rate);
    // income scales relative to default tax so T=0.5 preserves prior base income.
    double income = base * (tax / EconomyParams::k_default_tax_rate);
    // GDP scale: national_gdp / (default_gdp * owned). Default gdp on every
    // owned region leaves income unchanged. No regions → leave income as-is.
    const double owned_d = static_cast<double>(owned);
    if (owned > 0) {
      income *= national_gdp / (EconomyParams::k_default_region_gdp * owned_d);
    }
    // Low approval reduces tax income only (spending costs unchanged).
    const double approval = clamp01(country.approval);
    if (approval < EconomyParams::k_default_approval) {
      income -= income * EconomyParams::k_approval_low_income_penalty *
                (EconomyParams::k_default_approval - approval);
    }

    const double upkeep = EconomyParams::k_placeholder_upkeep_per_region * owned_d;
    const double spend_level = clamp01(country.spending_level);
    const double public_spend =
        EconomyParams::k_placeholder_public_spend_per_region * spend_level * owned_d;

    const double military = clamp01(country.military_spending);
    const double military_cost =
        EconomyParams::k_placeholder_military_cost_per_region * military * owned_d;

    country.army_strength = clamp_low_zero(
        country.army_strength +
        EconomyParams::k_placeholder_army_growth_per_region *
            (military - EconomyParams::k_default_military_spending) * owned_d);

    const double invest = clamp01(country.infrastructure_investment);
    const double invest_cost =
        EconomyParams::k_placeholder_infra_invest_cost_per_region * invest * owned_d;

    const double educate = clamp01(country.education_investment);
    const double educate_cost =
        EconomyParams::k_placeholder_edu_invest_cost_per_region * educate * owned_d;

    const double health_invest = clamp01(country.healthcare_investment);
    const double health_invest_cost =
        EconomyParams::k_placeholder_health_invest_cost_per_region * health_invest *
        owned_d;

    const double anti = clamp01(country.anti_corruption_spending);
    const double anti_cost =
        EconomyParams::k_placeholder_anti_corruption_cost_per_region * anti * owned_d;

    const double police = clamp01(country.policing_spending);
    const double police_cost =
        EconomyParams::k_placeholder_policing_cost_per_region * police * owned_d;

    const double welfare = clamp01(country.welfare_spending);
    const double welfare_cost =
        EconomyParams::k_placeholder_welfare_cost_per_region * welfare * owned_d;

    const double research = clamp01(country.research_spending);
    const double research_cost =
        EconomyParams::k_placeholder_research_cost_per_region * research * owned_d;

    const double stability_spend = clamp01(country.stability_spending);
    const double stability_cost =
        EconomyParams::k_placeholder_stability_cost_per_region * stability_spend *
        owned_d;

    const double agriculture = clamp01(country.agriculture_spending);
    const double agriculture_cost =
        EconomyParams::k_placeholder_agriculture_cost_per_region * agriculture *
        owned_d;

    const double energy_spend = clamp01(country.energy_spending);
    const double energy_cost =
        EconomyParams::k_placeholder_energy_cost_per_region * energy_spend * owned_d;

    const double materials_spend = clamp01(country.materials_spending);
    const double materials_cost =
        EconomyParams::k_placeholder_materials_cost_per_region * materials_spend *
        owned_d;

    // Army upkeep scales with strength (paid with other costs; unpaid → debt).
    const double army_upkeep =
        clamp_low_zero(country.army_strength) *
        EconomyParams::k_army_upkeep_per_strength;

    // Treasury never goes below 0; unpaid daily costs become debt.
    const double costs = upkeep + public_spend + military_cost + invest_cost +
                         educate_cost + health_invest_cost + anti_cost + police_cost +
                         welfare_cost + research_cost + stability_cost +
                         agriculture_cost + energy_cost + materials_cost + army_upkeep;
    const double available = country.treasury + income;
    if (costs <= available) {
      country.treasury = available - costs;
    } else {
      country.debt = clamp_low_zero(country.debt + (costs - available));
      country.treasury = 0.0;
    }

    // Single daily interest charge: debt * interest_rate / days_per_year.
    // Paid from treasury when possible; else unpaid interest is added to debt.
    // (apply_interest_rate_day only drifts the rate — it does not accrue again.)
    const double interest =
        country.debt * clamp01(country.interest_rate) /
        EconomyParams::k_interest_rate_days_per_year;
    country.last_debt_interest = interest;
    if (interest > 0.0) {
      if (country.treasury >= interest) {
        country.treasury -= interest;
      } else {
        country.debt = clamp_low_zero(country.debt + (interest - country.treasury));
        country.treasury = 0.0;
      }
    }

    // Debt repayment after interest: min(debt, treasury, 10 * R).
    const double repay_level = clamp01(country.debt_repayment);
    const double repay_cap = EconomyParams::k_debt_repayment_scale * repay_level;
    double payment = country.debt;
    if (country.treasury < payment) {
      payment = country.treasury;
    }
    if (repay_cap < payment) {
      payment = repay_cap;
    }
    if (payment > 0.0) {
      country.treasury = clamp_low_zero(country.treasury - payment);
      country.debt = clamp_low_zero(country.debt - payment);
    }

    // Tax pressure: above default raises unrest; below default lowers it.
    const double tax_pressure =
        EconomyParams::k_placeholder_tax_unrest_pressure * (tax - EconomyParams::k_default_tax_rate);

    // Spending relief only when above default spending.
    const double above_spend = spend_level - EconomyParams::k_default_spending_level;
    const double spend_relief =
        above_spend > 0.0 ? EconomyParams::k_placeholder_spend_unrest_relief * above_spend : 0.0;

    const double infra_gain = EconomyParams::k_placeholder_infra_invest_gain * invest;
    const double edu_gain = EconomyParams::k_placeholder_edu_invest_gain * educate;
    const double research_gain =
        EconomyParams::k_placeholder_research_education_gain * research;
    const double health_gain =
        EconomyParams::k_placeholder_health_invest_gain * health_invest;
    const double anti_reduction =
        EconomyParams::k_placeholder_anti_corruption_reduction * anti;
    country.corruption = clamp01(country.corruption - anti_reduction);
    const double police_reduction =
        EconomyParams::k_placeholder_policing_crime_reduction * police;
    const double police_unrest_reduction =
        EconomyParams::k_placeholder_policing_unrest_reduction * police;
    const double welfare_reduction =
        EconomyParams::k_placeholder_welfare_unemployment_reduction * welfare;
    const double stability_reduction =
        EconomyParams::k_placeholder_stability_unrest_reduction * stability_spend;
    const double food_gain =
        EconomyParams::k_placeholder_agriculture_food_gain * agriculture;
    const double energy_gain =
        EconomyParams::k_placeholder_energy_stock_gain * energy_spend;
    const double materials_gain =
        EconomyParams::k_placeholder_materials_stock_gain * materials_spend;

    for (auto& region : regions_) {
      if (region.country != country.id) {
        continue;
      }
      region.unrest = clamp01(region.unrest + tax_pressure - spend_relief -
                              stability_reduction - police_unrest_reduction);
      region.infrastructure = clamp01(region.infrastructure -
                                      EconomyParams::k_placeholder_infra_decay +
                                      infra_gain);
      region.education = clamp01(region.education + edu_gain + research_gain);
      region.healthcare = clamp01(region.healthcare + health_gain);
      region.crime = clamp01(region.crime - police_reduction);
      region.unemployment = clamp01(region.unemployment - welfare_reduction);
      region.food = clamp_low_zero(region.food + food_gain);
      region.energy = clamp_low_zero(region.energy + energy_gain);
      region.materials = clamp_low_zero(region.materials + materials_gain);
    }
  }
}

void WorldState::apply_stability_day() noexcept {
  for (const auto& country : countries_) {
    const bool broke = country.treasury == 0.0;
    for (auto& region : regions_) {
      if (region.country != country.id) {
        continue;
      }
      if (broke) {
        region.unrest =
            clamp01(region.unrest + EconomyParams::k_placeholder_broke_unrest_raise);
      } else {
        const double baseline = clamp01(region.baseline_unrest);
        const double step = EconomyParams::k_placeholder_stable_unrest_recover;
        const double delta = baseline - region.unrest;
        if (delta > 0.0) {
          region.unrest = clamp01(region.unrest + (delta < step ? delta : step));
        } else if (delta < 0.0 && !region.rebelling) {
          // Rebelling regions do not drift unrest downward.
          const double down = -delta;
          region.unrest = clamp01(region.unrest - (down < step ? down : step));
        }
      }
    }
  }
}

void WorldState::apply_unemployment_day() noexcept {
  for (auto& region : regions_) {
    const double unrest = clamp01(region.unrest);
    double target = EconomyParams::k_default_unemployment +
                    EconomyParams::k_unemployment_unrest_weight * unrest;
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

    const double above = unemployment - EconomyParams::k_default_unemployment;
    if (above > 0.0) {
      region.unrest =
          clamp01(unrest + EconomyParams::k_unemployment_unrest_pressure * above);
    }
  }
}

void WorldState::apply_education_day() noexcept {
  for (auto& region : regions_) {
    double spend = EconomyParams::k_default_spending_level;
    if (const auto* country = find_country(region.country)) {
      spend = clamp01(country->spending_level);
    }
    const double infra = clamp01(region.infrastructure);
    region.education = clamp01(
        region.education - EconomyParams::k_education_decay +
        EconomyParams::k_education_gain_rate * spend * (0.5 + infra));

    if (region.education < EconomyParams::k_education_low_threshold) {
      region.unrest = clamp01(region.unrest + EconomyParams::k_education_low_unrest);
    }
  }
}

void WorldState::apply_healthcare_day() noexcept {
  for (auto& region : regions_) {
    double spend = EconomyParams::k_default_spending_level;
    if (const auto* country = find_country(region.country)) {
      spend = clamp01(country->spending_level);
    }
    const double infra = clamp01(region.infrastructure);
    region.healthcare = clamp01(
        region.healthcare - EconomyParams::k_healthcare_decay +
        EconomyParams::k_healthcare_gain_rate * spend * (0.5 + infra));

    if (region.healthcare < EconomyParams::k_healthcare_low_threshold) {
      region.unrest = clamp01(region.unrest + EconomyParams::k_healthcare_low_unrest);
    }
  }
}

void WorldState::apply_corruption_day() noexcept {
  for (auto& country : countries_) {
    const double spend = clamp01(country.spending_level);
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

    if (country.corruption > EconomyParams::k_corruption_high_threshold) {
      for (auto& region : regions_) {
        if (region.country != country.id) {
          continue;
        }
        region.unrest =
            clamp01(region.unrest + EconomyParams::k_corruption_high_unrest);
      }
    }
  }
}

void WorldState::apply_approval_day() noexcept {
  for (auto& country : countries_) {
    double unrest_sum = 0.0;
    std::size_t owned = 0;
    for (const auto& region : regions_) {
      if (region.country != country.id) {
        continue;
      }
      unrest_sum += clamp01(region.unrest);
      ++owned;
    }
    if (owned == 0) {
      continue;
    }

    const double avg_unrest = unrest_sum / static_cast<double>(owned);
    const double spend = clamp01(country.spending_level);
    const double target = clamp01(
        EconomyParams::k_default_approval -
        EconomyParams::k_approval_unrest_weight * avg_unrest +
        EconomyParams::k_approval_spend_weight *
            (spend - EconomyParams::k_default_spending_level));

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
      for (auto& region : regions_) {
        if (region.country != country.id) {
          continue;
        }
        region.unrest =
            clamp01(region.unrest + EconomyParams::k_approval_low_unrest);
      }
    }
  }
}

void WorldState::apply_inflation_day() noexcept {
  for (auto& country : countries_) {
    const double spend = clamp01(country.spending_level);
    const double debt_term =
        EconomyParams::k_inflation_debt_weight *
        (country.debt > 0.0 ? country.debt / EconomyParams::k_inflation_debt_scale : 0.0);
    const double spend_above = spend - EconomyParams::k_default_spending_level;
    const double spend_term =
        EconomyParams::k_inflation_spend_weight * (spend_above > 0.0 ? spend_above : 0.0);
    const double target = clamp_inflation(
        EconomyParams::k_default_inflation + debt_term + spend_term);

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
      for (auto& region : regions_) {
        if (region.country != country.id) {
          continue;
        }
        region.unrest =
            clamp01(region.unrest + EconomyParams::k_inflation_high_unrest);
      }
    }
  }
}

void WorldState::apply_interest_rate_day() noexcept {
  for (auto& country : countries_) {
    const double target =
        clamp01(EconomyParams::k_interest_rate_base + country.inflation);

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
      region.unrest = clamp01(region.unrest + EconomyParams::k_crime_high_unrest);
    }
  }
}

void WorldState::apply_gdp_day() noexcept {
  for (auto& region : regions_) {
    const double infra = clamp01(region.infrastructure);
    const double education = clamp01(region.education);
    const double unemployment = clamp01(region.unemployment);
    const double unrest = clamp01(region.unrest);
    const double rate =
        EconomyParams::k_gdp_infra_rate * infra +
        EconomyParams::k_gdp_education_rate * education -
        EconomyParams::k_gdp_unemployment_rate * unemployment -
        EconomyParams::k_gdp_unrest_rate * unrest;
    double gdp = region.gdp + region.gdp * rate;

    double inflation = EconomyParams::k_default_inflation;
    double corruption = EconomyParams::k_default_corruption;
    if (const auto* country = find_country(region.country)) {
      inflation = country->inflation;
      corruption = country->corruption;
    }
    if (inflation > EconomyParams::k_default_inflation) {
      gdp -= region.gdp * EconomyParams::k_gdp_inflation_penalty_rate *
             (inflation - EconomyParams::k_default_inflation);
    }
    if (corruption > EconomyParams::k_default_corruption) {
      gdp -= region.gdp * EconomyParams::k_gdp_corruption_penalty_rate *
             (corruption - EconomyParams::k_default_corruption);
    }
    const double healthcare = clamp01(region.healthcare);
    if (healthcare < EconomyParams::k_gdp_healthcare_threshold) {
      gdp -= region.gdp * EconomyParams::k_gdp_healthcare_penalty_rate *
             (EconomyParams::k_gdp_healthcare_threshold - healthcare);
    }
    if (education < EconomyParams::k_gdp_education_threshold) {
      gdp -= region.gdp * EconomyParams::k_gdp_education_penalty_rate *
             (EconomyParams::k_gdp_education_threshold - education);
    }
    const double crime = clamp01(region.crime);
    if (crime > EconomyParams::k_default_crime) {
      gdp -= region.gdp * EconomyParams::k_gdp_crime_penalty_rate *
             (crime - EconomyParams::k_default_crime);
    }
    if (unrest > EconomyParams::k_gdp_unrest_threshold) {
      gdp -= region.gdp * EconomyParams::k_gdp_unrest_penalty_rate *
             (unrest - EconomyParams::k_gdp_unrest_threshold);
    }
    const double energy_consumed =
        region.population * EconomyParams::k_energy_consumption_per_population;
    const double energy_shortage_stock =
        energy_consumed * EconomyParams::k_resource_shortage_coverage_days;
    if (region.energy == 0.0) {
      gdp -= region.gdp * EconomyParams::k_gdp_energy_empty_penalty_rate;
    } else if (energy_shortage_stock > 0.0 && region.energy < energy_shortage_stock) {
      const double severity =
          1.0 - (region.energy / energy_shortage_stock);
      gdp -= region.gdp * EconomyParams::k_gdp_energy_shortage_penalty_rate * severity;
    }
    const double materials_consumed =
        region.population * EconomyParams::k_materials_consumption_per_population;
    const double materials_shortage_stock =
        materials_consumed * EconomyParams::k_resource_shortage_coverage_days;
    if (region.materials == 0.0) {
      gdp -= region.gdp * EconomyParams::k_gdp_materials_empty_penalty_rate;
    } else if (materials_shortage_stock > 0.0 &&
               region.materials < materials_shortage_stock) {
      const double severity =
          1.0 - (region.materials / materials_shortage_stock);
      gdp -= region.gdp * EconomyParams::k_gdp_materials_shortage_penalty_rate * severity;
    }
    region.gdp = clamp_low_zero(gdp);
  }
}

void WorldState::apply_rebellion_day() noexcept {
  for (auto& region : regions_) {
    const double unrest = clamp01(region.unrest);
    if (unrest >= EconomyParams::k_rebellion_unrest_threshold) {
      ++region.high_unrest_days;
    } else {
      region.high_unrest_days = 0;
    }
    if (region.high_unrest_days >= EconomyParams::k_rebellion_days_required) {
      region.rebelling = true;
    }
    if (unrest < EconomyParams::k_rebellion_end_unrest) {
      region.rebelling = false;
    }
  }

  // Same-country spread: each rebelling region raises unrest in every other
  // owned sibling (deterministic order; no cross-country effect).
  for (std::size_t i = 0; i < regions_.size(); ++i) {
    if (!regions_[i].rebelling) {
      continue;
    }
    for (std::size_t j = 0; j < regions_.size(); ++j) {
      if (i == j || regions_[j].country != regions_[i].country) {
        continue;
      }
      regions_[j].unrest =
          clamp01(regions_[j].unrest + EconomyParams::k_rebellion_spread_unrest);
    }
  }

  // Approval hit: -k_rebellion_approval_penalty per owned rebelling region.
  for (auto& country : countries_) {
    std::size_t rebelling = 0;
    for (const auto& region : regions_) {
      if (region.country == country.id && region.rebelling) {
        ++rebelling;
      }
    }
    if (rebelling == 0) {
      continue;
    }
    country.approval = clamp01(
        country.approval -
        EconomyParams::k_rebellion_approval_penalty * static_cast<double>(rebelling));
  }
}

void WorldState::apply_population_day() noexcept {
  for (auto& region : regions_) {
    const double unrest = clamp01(region.unrest);
    double growth =
        region.population * EconomyParams::k_population_growth_rate * (1.0 - unrest);
    if (region.healthcare < EconomyParams::k_healthcare_low_threshold) {
      growth *= EconomyParams::k_healthcare_low_growth_factor;
    }
    region.population = clamp_low_zero(region.population + growth);
  }
}

void WorldState::apply_resources_day() noexcept {
  for (auto& region : regions_) {
    // Regional production (non-rebelling) adds stocks; spending gains are applied
    // earlier in economy. Then daily consumption and scarcity checks.
    if (!region.rebelling) {
      const double infra = clamp01(region.infrastructure);
      const double pop_scale =
          clamp_low_zero(region.population) /
          EconomyParams::k_default_region_population;
      const double produced =
          region.production * (0.5 + infra) * pop_scale;
      region.food = clamp_low_zero(region.food + produced);
      region.energy = clamp_low_zero(region.energy + produced);
      region.materials = clamp_low_zero(region.materials + produced);
    }

    const double food_consumed =
        region.population * EconomyParams::k_food_consumption_per_population;
    region.food = clamp_low_zero(region.food - food_consumed);
    if (region.food == 0.0) {
      region.unrest = clamp01(region.unrest + EconomyParams::k_food_empty_unrest);
    } else {
      const double food_shortage_stock =
          food_consumed * EconomyParams::k_resource_shortage_coverage_days;
      if (food_shortage_stock > 0.0 && region.food < food_shortage_stock) {
        const double severity = 1.0 - (region.food / food_shortage_stock);
        region.unrest = clamp01(
            region.unrest +
            EconomyParams::k_food_shortage_unrest * severity);
      }
    }

    const double energy_consumed =
        region.population * EconomyParams::k_energy_consumption_per_population;
    region.energy = clamp_low_zero(region.energy - energy_consumed);

    const double materials_consumed =
        region.population * EconomyParams::k_materials_consumption_per_population;
    region.materials = clamp_low_zero(region.materials - materials_consumed);
  }
}

void WorldState::advance_day(DeterministicRng& rng) noexcept {
  constexpr double k_span = 0.002;
  for (auto& region : regions_) {
    const double unit = static_cast<double>(rng.next_u32()) * (1.0 / 4294967296.0);
    const double delta = (unit - 0.5) * k_span;
    region.unrest = clamp01(region.unrest + delta);
  }
  apply_economy_day();
  apply_stability_day();
  apply_unemployment_day();
  apply_education_day();
  apply_healthcare_day();
  apply_corruption_day();
  apply_approval_day();
  apply_inflation_day();
  apply_interest_rate_day();
  apply_crime_day();
  apply_gdp_day();
  apply_rebellion_day();
  apply_population_day();
  apply_resources_day();
}

} // namespace gsg
