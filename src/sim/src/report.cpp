#include "gsg/sim/report.hpp"

#include <cctype>
#include <sstream>

namespace gsg {
namespace {

[[nodiscard]] char ascii_lower(char c) noexcept {
  const auto uc = static_cast<unsigned char>(c);
  return static_cast<char>(std::tolower(uc));
}

[[nodiscard]] bool iequals(std::string_view a, std::string_view b) noexcept {
  if (a.size() != b.size()) {
    return false;
  }
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (ascii_lower(a[i]) != ascii_lower(b[i])) {
      return false;
    }
  }
  return true;
}

} // namespace

const CountryState* find_country_iso(const WorldState& world,
                                     std::string_view iso) noexcept {
  if (iso.empty()) {
    return nullptr;
  }
  for (const auto& c : world.countries()) {
    if (iequals(c.id, iso) || iequals(c.iso2, iso)) {
      return &c;
    }
  }
  return nullptr;
}

std::optional<CountryReport> make_country_report(const WorldState& world,
                                                 CalendarDate date,
                                                 std::string_view iso) {
  const auto* country = find_country_iso(world, iso);
  if (country == nullptr) {
    return std::nullopt;
  }

  CountryReport report;
  report.id = country->id;
  report.iso2 = country->iso2;
  report.name = country->name;
  report.date = date;
  report.treasury = country->treasury;
  report.debt = country->debt;
  report.debt_interest = country->last_debt_interest;
  report.trade_balance = country->last_trade_balance;
  report.food_exported = country->last_food_exported;
  report.food_imported = country->last_food_imported;
  report.energy_exported = country->last_energy_exported;
  report.energy_imported = country->last_energy_imported;
  report.materials_exported = country->last_materials_exported;
  report.materials_imported = country->last_materials_imported;
  report.aid_sent = country->last_aid_sent;
  report.aid_received = country->last_aid_received;
  report.seceded_from = country->seceded_from;
  for (const auto& other : world.countries()) {
    if (other.seceded_from == country->id) {
      report.breakaway_countries.push_back(other.id);
    }
  }
  for (const auto& other : world.countries()) {
    if (other.id == country->id) {
      continue;
    }
    const double rel = world.relation_between(country->id, other.id);
    if (rel <= EconomyParams::k_relation_hostile_threshold) {
      report.hostile_partners.push_back(
          RelationReportEntry{other.id, other.iso2, rel});
    } else if (rel >= EconomyParams::k_relation_friendly_threshold) {
      report.friendly_partners.push_back(
          RelationReportEntry{other.id, other.iso2, rel});
    }
    if (world.allied(country->id, other.id)) {
      report.allies.push_back(other.id);
    }
    if (world.sanctioning(country->id, other.id)) {
      report.sanctioning.push_back(other.id);
    }
    if (world.sanctioning(other.id, country->id)) {
      report.sanctioned_by.push_back(other.id);
    }
    if (world.at_war(country->id, other.id)) {
      report.wars.push_back(other.id);
    }
  }
  report.approval = country->approval;
  report.corruption = country->corruption;
  report.military = country->military_spending;
  report.army_strength = country->army_strength;
  report.army_tied_down = country->last_army_tied_down;
  report.stability_spending = country->stability_spending;
  report.spending_level = country->spending_level;
  report.tax_rate = country->tax_rate;
  report.debt_repayment = country->debt_repayment;
  report.infrastructure_investment = country->infrastructure_investment;
  report.education_investment = country->education_investment;
  report.healthcare_investment = country->healthcare_investment;
  report.anti_corruption_spending = country->anti_corruption_spending;
  report.policing_spending = country->policing_spending;
  report.welfare_spending = country->welfare_spending;
  report.research_spending = country->research_spending;
  report.agriculture_spending = country->agriculture_spending;
  report.energy_spending = country->energy_spending;
  report.materials_spending = country->materials_spending;

  std::size_t owned = 0;
  double unrest_sum = 0.0;
  double unemployment_sum = 0.0;
  double education_sum = 0.0;
  double healthcare_sum = 0.0;
  for (const auto& region : world.regions()) {
    if (region.country != country->id) {
      continue;
    }
    ++owned;
    report.gdp += region.gdp;
    report.population += region.population;
    report.food += region.food;
    report.energy += region.energy;
    report.materials += region.materials;
    unrest_sum += region.unrest;
    if (region.rebelling) {
      ++report.rebelling_regions;
      report.rebelling_gdp_lost += region.gdp > 0.0 ? region.gdp : 0.0;
    }
    unemployment_sum += region.unemployment;
    education_sum += region.education;
    healthcare_sum += region.healthcare;
  }
  if (owned > 0) {
    const double owned_d = static_cast<double>(owned);
    report.unrest = unrest_sum / owned_d;
    report.unemployment = unemployment_sum / owned_d;
    report.education = education_sum / owned_d;
    report.healthcare = healthcare_sum / owned_d;
  }
  return report;
}

std::string format_country_report(const CountryReport& report) {
  std::ostringstream out;
  out << "Report " << report.iso2 << " (" << report.id << ") " << report.name << '\n'
      << "  date=" << report.date.to_string() << '\n'
      << "  treasury=" << report.treasury << '\n'
      << "  debt=" << report.debt << '\n'
      << "  debt_interest=" << report.debt_interest << '\n'
      << "  trade_balance=" << report.trade_balance << '\n'
      << "  food_exported=" << report.food_exported << '\n'
      << "  food_imported=" << report.food_imported << '\n'
      << "  energy_exported=" << report.energy_exported << '\n'
      << "  energy_imported=" << report.energy_imported << '\n'
      << "  materials_exported=" << report.materials_exported << '\n'
      << "  materials_imported=" << report.materials_imported << '\n'
      << "  aid_sent=" << report.aid_sent << '\n'
      << "  aid_received=" << report.aid_received << '\n'
      << "  hostile_partners=";
  for (std::size_t i = 0; i < report.hostile_partners.size(); ++i) {
    if (i > 0) {
      out << ',';
    }
    out << report.hostile_partners[i].id << ':' << report.hostile_partners[i].relation;
  }
  out << '\n' << "  friendly_partners=";
  for (std::size_t i = 0; i < report.friendly_partners.size(); ++i) {
    if (i > 0) {
      out << ',';
    }
    out << report.friendly_partners[i].id << ':' << report.friendly_partners[i].relation;
  }
  out << '\n' << "  allies=";
  for (std::size_t i = 0; i < report.allies.size(); ++i) {
    if (i > 0) {
      out << ',';
    }
    out << report.allies[i];
  }
  out << '\n' << "  sanctioning=";
  for (std::size_t i = 0; i < report.sanctioning.size(); ++i) {
    if (i > 0) {
      out << ',';
    }
    out << report.sanctioning[i];
  }
  out << '\n' << "  sanctioned_by=";
  for (std::size_t i = 0; i < report.sanctioned_by.size(); ++i) {
    if (i > 0) {
      out << ',';
    }
    out << report.sanctioned_by[i];
  }
  out << '\n' << "  wars=";
  for (std::size_t i = 0; i < report.wars.size(); ++i) {
    if (i > 0) {
      out << ',';
    }
    out << report.wars[i];
  }
  out << '\n'
      << "  gdp=" << report.gdp << '\n'
      << "  population=" << report.population << '\n'
      << "  food=" << report.food << '\n'
      << "  energy=" << report.energy << '\n'
      << "  materials=" << report.materials << '\n'
      << "  unrest=" << report.unrest << '\n'
      << "  rebelling_regions=" << report.rebelling_regions << '\n'
      << "  rebelling_gdp_lost=" << report.rebelling_gdp_lost << '\n'
      << "  seceded_from=" << report.seceded_from << '\n'
      << "  breakaway_countries=";
  for (std::size_t i = 0; i < report.breakaway_countries.size(); ++i) {
    if (i > 0) {
      out << ',';
    }
    out << report.breakaway_countries[i];
  }
  out << '\n'
      << "  unemployment=" << report.unemployment << '\n'
      << "  education=" << report.education << '\n'
      << "  healthcare=" << report.healthcare << '\n'
      << "  approval=" << report.approval << '\n'
      << "  corruption=" << report.corruption << '\n'
      << "  military=" << report.military << '\n'
      << "  army_strength=" << report.army_strength << '\n'
      << "  army_tied_down=" << report.army_tied_down << '\n'
      << "  stability_spending=" << report.stability_spending << '\n'
      << "  spending_level=" << report.spending_level << '\n'
      << "  tax_rate=" << report.tax_rate << '\n'
      << "  debt_repayment=" << report.debt_repayment << '\n'
      << "  infrastructure_investment=" << report.infrastructure_investment << '\n'
      << "  education_investment=" << report.education_investment << '\n'
      << "  healthcare_investment=" << report.healthcare_investment << '\n'
      << "  anti_corruption_spending=" << report.anti_corruption_spending << '\n'
      << "  policing_spending=" << report.policing_spending << '\n'
      << "  welfare_spending=" << report.welfare_spending << '\n'
      << "  research_spending=" << report.research_spending << '\n'
      << "  agriculture_spending=" << report.agriculture_spending << '\n'
      << "  energy_spending=" << report.energy_spending << '\n'
      << "  materials_spending=" << report.materials_spending << '\n';
  return out.str();
}

std::optional<CountrySummary> make_country_summary(const WorldState& world,
                                                   CalendarDate date,
                                                   std::string_view iso) {
  const auto report = make_country_report(world, date, iso);
  if (!report) {
    return std::nullopt;
  }
  CountrySummary summary;
  summary.id = report->id;
  summary.iso2 = report->iso2;
  summary.name = report->name;
  summary.date = report->date;
  summary.treasury = report->treasury;
  summary.debt = report->debt;
  summary.gdp = report->gdp;
  summary.unrest = report->unrest;
  summary.rebelling_regions = report->rebelling_regions;
  summary.tax_rate = report->tax_rate;
  summary.stability_spending = report->stability_spending;
  summary.education_investment = report->education_investment;
  summary.healthcare_investment = report->healthcare_investment;
  for (const auto& other : world.countries()) {
    if (other.id == summary.id) {
      continue;
    }
    const double stance = world.stance_toward(summary.id, other.id);
    if (stance != EconomyParams::k_default_stance) {
      std::ostringstream entry;
      entry << other.id << ':' << stance;
      summary.stances.push_back(entry.str());
    }
  }
  summary.allies = report->allies;
  summary.wars = report->wars;
  summary.sanctioning = report->sanctioning;
  summary.sanctioned_by = report->sanctioned_by;
  return summary;
}

std::string format_country_summary(const CountrySummary& summary) {
  std::ostringstream out;
  out << "Summary " << summary.iso2 << " (" << summary.id << ") " << summary.name << '\n'
      << "  date=" << summary.date.to_string() << '\n'
      << "  treasury=" << summary.treasury << '\n'
      << "  debt=" << summary.debt << '\n'
      << "  gdp=" << summary.gdp << '\n'
      << "  unrest=" << summary.unrest << '\n'
      << "  rebelling_regions=" << summary.rebelling_regions << '\n'
      << "  tax_rate=" << summary.tax_rate << '\n'
      << "  stability_spending=" << summary.stability_spending << '\n'
      << "  education_investment=" << summary.education_investment << '\n'
      << "  healthcare_investment=" << summary.healthcare_investment << '\n'
      << "  stances=";
  for (std::size_t i = 0; i < summary.stances.size(); ++i) {
    if (i > 0) {
      out << ',';
    }
    out << summary.stances[i];
  }
  out << '\n' << "  allies=";
  for (std::size_t i = 0; i < summary.allies.size(); ++i) {
    if (i > 0) {
      out << ',';
    }
    out << summary.allies[i];
  }
  out << '\n' << "  wars=";
  for (std::size_t i = 0; i < summary.wars.size(); ++i) {
    if (i > 0) {
      out << ',';
    }
    out << summary.wars[i];
  }
  out << '\n' << "  sanctioning=";
  for (std::size_t i = 0; i < summary.sanctioning.size(); ++i) {
    if (i > 0) {
      out << ',';
    }
    out << summary.sanctioning[i];
  }
  out << '\n' << "  sanctioned_by=";
  for (std::size_t i = 0; i < summary.sanctioned_by.size(); ++i) {
    if (i > 0) {
      out << ',';
    }
    out << summary.sanctioned_by[i];
  }
  out << '\n';
  return out.str();
}

std::optional<PlayerBudgetReadout> make_player_budget_readout(const WorldState& world,
                                                              CalendarDate date,
                                                              std::string_view iso) {
  const auto* country = find_country_iso(world, iso);
  if (country == nullptr) {
    return std::nullopt;
  }
  PlayerBudgetReadout readout;
  readout.id = country->id;
  readout.iso2 = country->iso2;
  readout.name = country->name;
  readout.date = date;
  readout.tax_rate = country->tax_rate;
  readout.stability_spending = country->stability_spending;
  readout.education_investment = country->education_investment;
  readout.healthcare_investment = country->healthcare_investment;
  readout.agriculture_spending = country->agriculture_spending;
  readout.energy_spending = country->energy_spending;
  readout.materials_spending = country->materials_spending;
  readout.research_spending = country->research_spending;
  readout.military_spending = country->military_spending;
  readout.food_delta = country->last_agriculture_food_gain;
  readout.energy_delta = country->last_energy_stock_gain;
  readout.materials_delta = country->last_materials_stock_gain;
  readout.research_level_delta = country->last_research_level_delta;
  readout.army_strength_delta = country->last_army_strength_delta;
  readout.budget_treasury_cost = country->last_budget_treasury_cost;
  return readout;
}

std::string format_player_budget_readout(const PlayerBudgetReadout& readout) {
  std::ostringstream out;
  out << "Budget " << readout.iso2 << " (" << readout.id << ") " << readout.name << '\n'
      << "  date=" << readout.date.to_string() << '\n'
      << "  tax_rate=" << readout.tax_rate << '\n'
      << "  stability_spending=" << readout.stability_spending << '\n'
      << "  education_investment=" << readout.education_investment << '\n'
      << "  healthcare_investment=" << readout.healthcare_investment << '\n'
      << "  agriculture_spending=" << readout.agriculture_spending << '\n'
      << "  energy_spending=" << readout.energy_spending << '\n'
      << "  materials_spending=" << readout.materials_spending << '\n'
      << "  research_spending=" << readout.research_spending << '\n'
      << "  military_spending=" << readout.military_spending << '\n'
      << "  food_delta=" << readout.food_delta << " (PLACEHOLDER)\n"
      << "  energy_delta=" << readout.energy_delta << " (PLACEHOLDER)\n"
      << "  materials_delta=" << readout.materials_delta << " (PLACEHOLDER)\n"
      << "  research_level_delta=" << readout.research_level_delta << " (PLACEHOLDER)\n"
      << "  army_strength_delta=" << readout.army_strength_delta << " (PLACEHOLDER)\n"
      << "  budget_treasury_cost=" << readout.budget_treasury_cost << " (PLACEHOLDER)\n";
  return out.str();
}

std::optional<PlayerDecisionState> make_player_decision_state(const WorldState& world,
                                                              CalendarDate date) {
  if (world.player_country().empty()) {
    return std::nullopt;
  }
  const auto* country = world.find_country(world.player_country());
  if (country == nullptr) {
    return std::nullopt;
  }

  PlayerDecisionState state;
  state.id = country->id;
  state.iso2 = country->iso2;
  state.name = country->name;
  state.date = date;
  state.agriculture_spending = country->agriculture_spending;
  state.energy_spending = country->energy_spending;
  state.materials_spending = country->materials_spending;
  state.research_spending = country->research_spending;
  state.military_spending = country->military_spending;
  state.tax_rate = country->tax_rate;
  state.stability_spending = country->stability_spending;
  state.education_investment = country->education_investment;
  state.healthcare_investment = country->healthcare_investment;
  state.treasury = country->treasury;
  state.debt = country->debt;

  std::size_t owned = 0;
  double unrest_sum = 0.0;
  for (const auto& region : world.regions()) {
    if (region.country != country->id) {
      continue;
    }
    ++owned;
    state.gdp += region.gdp;
    unrest_sum += region.unrest;
  }
  if (owned > 0) {
    state.unrest = unrest_sum / static_cast<double>(owned);
  }

  for (const auto& other : world.countries()) {
    if (other.id == country->id) {
      continue;
    }
    const double stance = world.stance_toward(country->id, other.id);
    if (stance != EconomyParams::k_default_stance) {
      std::ostringstream entry;
      entry << other.id << ':' << stance;
      state.stances.push_back(entry.str());
    }
  }
  return state;
}

} // namespace gsg
