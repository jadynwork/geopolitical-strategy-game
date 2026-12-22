#include "gsg/sim/report.hpp"

#include <algorithm>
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
  report.income_tax = country->period.income_tax;
  report.production_tax = country->period.production_tax;
  report.consumption_tax = country->period.consumption_tax;
  report.budget_balance = country->period.budget_balance;
  report.trade_balance = country->last_trade_balance;
  report.food_exported = country->last_food_exported;
  report.food_imported = country->last_food_imported;
  report.energy_exported = country->last_energy_exported;
  report.energy_imported = country->last_energy_imported;
  report.materials_exported = country->last_materials_exported;
  report.materials_imported = country->last_materials_imported;
  report.goods_exports = country->goods_exports;
  report.goods_imports = country->goods_imports;
  report.net_exports = country->goods_exports - country->goods_imports;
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
  report.inflation = country->inflation;
  report.interest_rate = country->interest_rate;
  report.policy_rate = macro_policy_rate(*country);
  report.expected_inflation = country->macro.expected_inflation;
  report.output_gap = country->macro.output_gap;
  report.potential_output = country->macro_explain.potential;
  report.natural_unemployment = country->macro.natural_unemployment;
  report.capital = country->macro.capital;
  if (country->industry.active()) {
    const SectorArray& sh = country->industry.shares;
    report.agriculture_share = sh[static_cast<std::size_t>(Sector::agriculture)];
    report.extraction_share = sh[static_cast<std::size_t>(Sector::extraction)];
    report.manufacturing_share = sh[static_cast<std::size_t>(Sector::manufacturing)];
    report.other_industry_share = sh[static_cast<std::size_t>(Sector::other_industry)];
    report.services_share = sh[static_cast<std::size_t>(Sector::services)];
  }
  report.supply_factor = country->industry.supply_factor;
  report.trade_blocked_share = country->industry_explain.blocked;
  report.inertia = country->inertia;
  report.inertia_explain = country->inertia_explain;
  report.trade_active = country->external.active();
  if (report.trade_active) {
    const ExternalState& x = country->external;
    report.real_exchange_rate = x.real_fx;
    report.exchange_rate = x.nominal_fx;
    // The daily flows exist only from the first calibrated day. Before that the
    // report shows the sourced starting figures from the statistics pack.
    if (country->macro.calibrated()) {
      report.exports_share = country->external_explain.exports;
      report.imports_share = country->external_explain.imports;
      report.current_account_share = country->external_explain.current_account;
      report.reserve_months = country->external_explain.reserve_months;
    } else {
      report.exports_share = x.export_share0;
      report.imports_share = x.import_share0;
      report.current_account_share = x.current_account0;
      report.reserve_months =
          x.reserves0 >= 0.0 ? reserve_months(x.reserves0, x.import_share0) : 0.0;
    }
  }
  report.military = country->military_spending;
  report.army_strength = country->army_strength;
  report.army_tied_down = country->last_army_tied_down;
  report.readiness = country->readiness;
  report.army_upkeep = world.army_upkeep_of(*country);
  report.deterrence = military_deterrence(*country);
  report.power_projection = military_power_projection(*country);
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
    report.agriculture_output += region.agriculture_output;
    report.industry_output += region.industry_output;
    report.services_output += region.services_output;
    report.population += region.population;
    report.food += region.food;
    report.energy += region.energy;
    report.materials += region.materials;
    unrest_sum += region.unrest;
    const UnrestStage stage = unrest_stage(region);
    ++report.regions_by_stage[static_cast<std::size_t>(stage)];
    if (stage > report.worst_stage) {
      report.worst_stage = stage;
    }
    for (std::size_t k = 0; k < k_unrest_cause_count; ++k) {
      report.unrest_causes[k] += region.unrest_causes[k];
    }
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
    for (auto& cause : report.unrest_causes) {
      cause /= owned_d;
    }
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
      << "  income_tax=" << report.income_tax << '\n'
      << "  production_tax=" << report.production_tax << '\n'
      << "  consumption_tax=" << report.consumption_tax << '\n'
      << "  budget_balance=" << report.budget_balance << '\n'
      << "  trade_balance=" << report.trade_balance << '\n'
      << "  food_exported=" << report.food_exported << '\n'
      << "  food_imported=" << report.food_imported << '\n'
      << "  energy_exported=" << report.energy_exported << '\n'
      << "  energy_imported=" << report.energy_imported << '\n'
      << "  materials_exported=" << report.materials_exported << '\n'
      << "  materials_imported=" << report.materials_imported << '\n'
      << "  goods_exports=" << report.goods_exports << '\n'
      << "  goods_imports=" << report.goods_imports << '\n'
      << "  net_exports=" << report.net_exports << '\n'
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
      << "  agriculture_output=" << report.agriculture_output << '\n'
      << "  industry_output=" << report.industry_output << '\n'
      << "  services_output=" << report.services_output << '\n'
      << "  population=" << report.population << '\n'
      << "  food=" << report.food << '\n'
      << "  energy=" << report.energy << '\n'
      << "  materials=" << report.materials << '\n'
      << "  unrest=" << report.unrest << '\n'
      << "  rebelling_regions=" << report.rebelling_regions << '\n'
      << "  rebelling_gdp_lost=" << report.rebelling_gdp_lost << '\n'
      << "  worst_unrest_stage=" << unrest_stage_name(report.worst_stage) << '\n'
      << "  regions_by_stage=";
  for (std::size_t i = 0; i < report.regions_by_stage.size(); ++i) {
    if (i > 0) {
      out << ',';
    }
    out << unrest_stage_name(static_cast<UnrestStage>(i)) << ':'
        << report.regions_by_stage[i];
  }
  out << '\n' << "  unrest_causes=";
  bool first_cause = true;
  for (std::size_t k = 0; k < k_unrest_cause_count; ++k) {
    if (report.unrest_causes[k] == 0.0) {
      continue;
    }
    if (!first_cause) {
      out << ',';
    }
    first_cause = false;
    out << unrest_cause_name(static_cast<UnrestCause>(k)) << ':' << report.unrest_causes[k];
  }
  out << '\n'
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
      << "  inflation=" << report.inflation << '\n'
      << "  expected_inflation=" << report.expected_inflation << '\n'
      << "  interest_rate=" << report.interest_rate << '\n'
      << "  policy_rate=" << report.policy_rate << '\n'
      << "  output_gap=" << report.output_gap << '\n'
      << "  potential_output=" << report.potential_output << '\n'
      << "  natural_unemployment=" << report.natural_unemployment << '\n'
      << "  capital=" << report.capital << '\n'
      << "  trade_active=" << (report.trade_active ? 1 : 0) << '\n'
      << "  real_exchange_rate=" << report.real_exchange_rate << '\n'
      << "  exchange_rate=" << report.exchange_rate << '\n'
      << "  exports_share=" << report.exports_share << '\n'
      << "  imports_share=" << report.imports_share << '\n'
      << "  current_account_share=" << report.current_account_share << '\n'
      << "  reserve_months=" << report.reserve_months << '\n'
      << "  sector_shares=" << report.agriculture_share << ',' << report.extraction_share
      << ',' << report.manufacturing_share << ',' << report.other_industry_share << ','
      << report.services_share << " (agri,extr,manu,other,serv)\n"
      << "  supply_factor=" << report.supply_factor << '\n'
      << "  trade_blocked_share=" << report.trade_blocked_share << '\n'
      << "  inertia_mass=" << report.inertia.mass << '\n'
      << "  inertia_stocks=" << report.inertia.industrial_depth << ','
      << report.inertia.institutional_trust << ',' << report.inertia.doctrine << ','
      << report.inertia.war_exhaustion << '\n'
      << "  inertia_anchor=" << report.inertia.anchor[0] << ',' << report.inertia.anchor[1] << ','
      << report.inertia.anchor[2] << '\n'
      << "  inertia_input=" << report.inertia_explain.input[0] << ','
      << report.inertia_explain.input[1] << ',' << report.inertia_explain.input[2]
      << " start=" << report.inertia.input_start[0] << ',' << report.inertia.input_start[1]
      << ',' << report.inertia.input_start[2] << '\n'
      << "  inertia_level_factor=" << report.inertia_explain.level_factor << '\n'
      << "  military=" << report.military << '\n'
      << "  army_strength=" << report.army_strength << '\n'
      << "  army_tied_down=" << report.army_tied_down << '\n'
      << "  readiness=" << report.readiness << '\n'
      << "  army_upkeep=" << report.army_upkeep << '\n'
      << "  deterrence=" << report.deterrence << '\n'
      << "  power_projection=" << report.power_projection << '\n'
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
  summary.worst_stage = report->worst_stage;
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
      << "  worst_unrest_stage=" << unrest_stage_name(summary.worst_stage) << '\n'
      << "  allies=";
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

namespace {

void push_if(std::vector<ContributionLine>& lines, const char* key, double amount) {
  if (amount != 0.0) {
    lines.push_back(ContributionLine{key, amount});
  }
}

} // namespace

std::optional<PeriodContributions> make_period_contributions(const WorldState& world,
                                                             std::string_view iso) {
  const auto* country = find_country_iso(world, iso);
  if (country == nullptr) {
    return std::nullopt;
  }
  const EconomyPeriod& period = country->period;
  PeriodContributions out;
  out.id = country->id;
  push_if(out.treasury, "tax", period.tax_income);
  push_if(out.treasury, "tax_base", -period.tax_base_loss);
  push_if(out.treasury, "purchasing_power", -period.purchasing_power);
  push_if(out.treasury, "upkeep", -period.upkeep);
  push_if(out.treasury, "public_spending", -period.public_spending);
  push_if(out.treasury, "military", -period.military_spending);
  push_if(out.treasury, "infrastructure", -period.infrastructure);
  push_if(out.treasury, "education", -period.education);
  push_if(out.treasury, "healthcare", -period.healthcare);
  push_if(out.treasury, "anti_corruption", -period.anti_corruption);
  push_if(out.treasury, "policing", -period.policing);
  push_if(out.treasury, "welfare", -period.welfare);
  push_if(out.treasury, "research", -period.research);
  push_if(out.treasury, "stability", -period.stability);
  push_if(out.treasury, "agriculture", -period.agriculture);
  push_if(out.treasury, "energy", -period.energy);
  push_if(out.treasury, "materials", -period.materials);
  push_if(out.treasury, "army_upkeep", -period.army_upkeep);
  push_if(out.treasury, "interest", -period.interest_paid);
  push_if(out.treasury, "debt_repayment", -period.debt_repayment);
  push_if(out.treasury, "borrowing", period.borrowing);
  push_if(out.treasury, "trade", period.trade);
  push_if(out.treasury, "net_exports", period.net_exports);

  push_if(out.debt, "borrowing", period.borrowing);
  push_if(out.debt, "interest", period.interest_unpaid);
  push_if(out.debt, "debt_repayment", -period.debt_repayment);
  push_if(out.debt, "trade", period.trade_borrowing);
  push_if(out.debt, "net_exports", period.net_exports_borrowing);
  push_if(out.debt, "inflation", -period.debt_inflation_erosion);

  push_if(out.gdp, "infrastructure", period.gdp_infrastructure);
  push_if(out.gdp, "education", period.gdp_education);
  push_if(out.gdp, "unemployment", period.gdp_unemployment);
  push_if(out.gdp, "unrest", period.gdp_unrest);
  push_if(out.gdp, "inflation", period.gdp_inflation);
  push_if(out.gdp, "corruption", period.gdp_corruption);
  push_if(out.gdp, "healthcare", period.gdp_healthcare);
  push_if(out.gdp, "crime", period.gdp_crime);
  push_if(out.gdp, "tax", period.gdp_tax);
  push_if(out.gdp, "public_spending", period.gdp_public_spending);
  push_if(out.gdp, "debt", period.gdp_debt);
  push_if(out.gdp, "programs", period.gdp_programs);
  push_if(out.gdp, "sectors", period.gdp_sectors);
  push_if(out.gdp, "trend", period.gdp_trend);
  push_if(out.gdp, "net_exports", period.gdp_net_exports);
  push_if(out.gdp, "energy", period.gdp_energy);
  push_if(out.gdp, "materials", period.gdp_materials);
  push_if(out.gdp, "food_price", period.gdp_food_price);
  push_if(out.gdp, "energy_price", period.gdp_energy_price);
  push_if(out.gdp, "materials_price", period.gdp_materials_price);
  push_if(out.gdp, "floor", period.gdp_floor);
  push_if(out.gdp, "potential", period.gdp_potential);
  push_if(out.gdp, "gap_closing", period.gdp_gap_closing);
  push_if(out.gdp, "employment", period.gdp_employment);
  push_if(out.gdp, "external_trade", period.gdp_external);
  push_if(out.gdp, "supply_chain", period.gdp_supply_chain);
  push_if(out.gdp, "inertia", period.gdp_inertia);

  // Cause chain of the macro targets (economy stage 1).
  const MacroExplain& e = country->macro_explain;
  push_if(out.inflation_target, "expected", e.phillips_expected);
  push_if(out.inflation_target, "output_gap", e.phillips_gap);
  push_if(out.inflation_target, "prices", e.phillips_supply);
  push_if(out.inflation_target, "public_spending", e.phillips_fiscal);
  push_if(out.inflation_target, "import_prices", e.phillips_import);
  push_if(out.inflation_target, "input_scarcity", e.phillips_scarcity);
  const double inflation = country->inflation;
  const double gap = country->macro.calibrated() ? country->macro.output_gap : 0.0;
  push_if(out.interest_target, "neutral", MacroParams::k_neutral_real_rate + inflation);
  push_if(out.interest_target, "inflation_gap",
          MacroParams::k_taylor_inflation * (inflation - MacroParams::k_inflation_target));
  push_if(out.interest_target, "output_gap", MacroParams::k_taylor_gap * gap);
  push_if(out.interest_target, "risk_premium", e.risk_premium);
  return out;
}

std::optional<InertiaSnapshot> make_inertia_snapshot(const WorldState& world,
                                                     std::string_view iso) {
  const auto* country = find_country_iso(world, iso);
  if (country == nullptr) {
    return std::nullopt;
  }
  const auto& n = country->inertia;
  InertiaSnapshot snap;
  snap.id = country->id;
  snap.iso2 = country->iso2;
  snap.seeded = n.seeded;
  snap.mass = n.mass;
  snap.effort = n.effort;
  snap.industrial_depth = n.industrial_depth;
  snap.knowledge = std::min(1.0, std::max(0.0, country->research_level));
  snap.institutional_trust = n.institutional_trust;
  snap.doctrine = n.doctrine;
  snap.war_exhaustion = n.war_exhaustion;
  // Knowledge stays out of the economy index until it has a build lag of its
  // own (P2e): research_level still grows straight from the slider.
  snap.engine_index[static_cast<std::size_t>(Engine::Economy)] = snap.industrial_depth;
  snap.engine_index[static_cast<std::size_t>(Engine::Legitimacy)] = snap.institutional_trust;
  snap.engine_index[static_cast<std::size_t>(Engine::Military)] = snap.doctrine;
  snap.ratchet_tier = n.ratchet_tier;
  snap.political_capital = country->government.political_capital;
  snap.law_cooldown_days = country->government.cooldown_days;
  snap.laws = country->government.adopted;
  return snap;
}

} // namespace gsg
