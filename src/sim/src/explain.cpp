#include "gsg/sim/explain.hpp"

#include <cstdio>

namespace gsg {

std::vector<CauseTerm> treasury_causes(const EconomyPeriod& p) {
  // Costs are stored as positive magnitudes in the period, so they are
  // negated here. Trade and net goods exports are already signed.
  return {
      {"Income tax", p.income_tax},
      {"Production tax", p.production_tax},
      {"Consumption tax", p.consumption_tax},
      {"Borrowing", p.borrowing},
      {"Trade", p.trade},
      {"Net goods exports", p.net_exports},
      {"Upkeep", -p.upkeep},
      {"Public spending", -p.public_spending},
      {"Military", -p.military_spending},
      {"Army upkeep", -p.army_upkeep},
      {"Infrastructure", -p.infrastructure},
      {"Education", -p.education},
      {"Healthcare", -p.healthcare},
      {"Anti-corruption", -p.anti_corruption},
      {"Policing", -p.policing},
      {"Welfare", -p.welfare},
      {"Research", -p.research},
      {"Stability", -p.stability},
      {"Agriculture", -p.agriculture},
      {"Energy", -p.energy},
      {"Materials", -p.materials},
      {"Interest paid", -p.interest_paid},
      {"Debt repayment", -p.debt_repayment},
  };
}

std::vector<CauseTerm> debt_causes(const EconomyPeriod& p) {
  return {
      {"New borrowing", p.borrowing},
      {"Unpaid interest", p.interest_unpaid},
      {"Borrowed for imports", p.net_exports_borrowing + p.trade_borrowing},
      {"Debt repayment", -p.debt_repayment},
      {"Inflation", -p.debt_inflation_erosion},
  };
}

std::vector<CauseTerm> unrest_causes(const WorldState& world, std::string_view country_id) {
  UnrestCauses mean{};
  std::size_t owned = 0;
  for (const auto& region : world.regions()) {
    if (region.country != country_id) continue;
    ++owned;
    for (std::size_t k = 0; k < mean.size(); ++k) mean[k] += region.unrest_causes[k];
  }
  std::vector<CauseTerm> out;
  if (owned == 0) return out;
  out.reserve(mean.size());
  for (std::size_t k = 0; k < mean.size(); ++k) {
    out.push_back({std::string(unrest_cause_name(static_cast<UnrestCause>(k))),
                   mean[k] / static_cast<double>(owned)});
  }
  return out;
}

std::vector<CauseTerm> gdp_causes(const WorldState& world, const CountryState& country) {
  double gdp = 0.0;
  for (const auto& r : world.regions()) {
    if (r.country == country.id && r.gdp > 0.0) gdp += r.gdp;
  }
  std::vector<CauseTerm> out;
  if (gdp <= 0.0) return out;
  // A day's change in GDP units, as percent of GDP per year.
  const double k = 100.0 * MacroParams::k_days_per_year / gdp;
  const auto& p = country.period;
  out = {
      {"Potential growth", p.gdp_potential},
      {"Output gap closing", p.gdp_gap_closing},
      {"Trend", p.gdp_trend},
      {"Employment", p.gdp_employment + p.gdp_unemployment},
      {"Infrastructure", p.gdp_infrastructure},
      {"Education", p.gdp_education},
      {"Healthcare", p.gdp_healthcare},
      {"Corruption", p.gdp_corruption},
      {"Crime", p.gdp_crime},
      {"Unrest", p.gdp_unrest},
      {"Inflation", p.gdp_inflation},
      {"Tax rate", p.gdp_tax},
      {"Public spending", p.gdp_public_spending},
      {"Debt", p.gdp_debt},
      {"Programs", p.gdp_programs},
      {"Sector mix", p.gdp_sectors},
      {"Net exports", p.gdp_net_exports + p.gdp_external},
      {"Supply chains", p.gdp_supply_chain},
      {"Long-run momentum", p.gdp_inertia},
      {"Energy shortage", p.gdp_energy},
      {"Materials shortage", p.gdp_materials},
      {"Food prices", p.gdp_food_price},
      {"Energy prices", p.gdp_energy_price},
      {"Materials prices", p.gdp_materials_price},
      {"Floor", p.gdp_floor},
  };
  for (auto& t : out) t.amount *= k;
  return out;
}

std::vector<CauseTerm> inflation_causes(const CountryState& country) {
  const auto& e = country.macro_explain;
  return {
      {"Expected inflation", 100.0 * e.phillips_expected},
      {"Economy above/below potential", 100.0 * e.phillips_gap},
      {"Food, energy and materials prices", 100.0 * e.phillips_supply},
      {"Public spending", 100.0 * e.phillips_fiscal},
      {"Import prices", 100.0 * e.phillips_import},
      {"Missing inputs", 100.0 * e.phillips_scarcity},
  };
}

std::vector<CauseTerm> interest_causes(const CountryState& country) {
  const auto& e = country.macro_explain;
  return {
      {"Neutral rate plus inflation", 100.0 * e.taylor_neutral},
      {"Inflation above target", 100.0 * e.taylor_inflation},
      {"Output gap", 100.0 * e.taylor_gap},
      {"Debt risk premium", 100.0 * e.risk_premium},
  };
}

std::vector<CauseTerm> trade_causes(const CountryState& country) {
  const auto& p = country.period;
  return {
      // Single payments would read as a yearly flow.
      {"Resource deals", p.trade - p.deals},
      {"Goods exports, net", p.net_exports},
      {"Unpaid imports (borrowed)", -p.net_exports_borrowing},
      {"Trade deficit (borrowed)", -p.trade_borrowing},
  };
}

std::vector<CauseTerm> exchange_rate_causes(const CountryState& country) {
  const auto& e = country.external_explain;
  return {
      {"Interest rates", 100.0 * e.fx_real_rate},
      {"Risk premium", 100.0 * e.fx_risk_premium},
      {"Current account", 100.0 * e.fx_current_account},
      {"Reserves", 100.0 * e.fx_reserves},
      {"Price levels (PPP)", 100.0 * e.fx_ppp},
  };
}

std::vector<CauseTerm> stock_causes(const CountryState& country, Engine engine) {
  std::vector<CauseTerm> out;
  const auto& causes = country.inertia_explain.causes[static_cast<std::size_t>(engine)];
  out.reserve(causes.size());
  for (std::size_t k = 0; k < causes.size(); ++k) {
    out.push_back({std::string(stock_cause_name(static_cast<StockCause>(k))),
                   100.0 * InertiaParams::k_days_per_year * causes[k]});
  }
  return out;
}

namespace {

[[nodiscard]] std::string percent(double share) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.1f%%", share * 100.0);
  return buf;
}

[[nodiscard]] double sum_of(const std::vector<CauseTerm>& terms) {
  double s = 0.0;
  for (const auto& t : terms) s += t.amount;
  return s;
}

} // namespace

CauseReport cause_report(const WorldState& world, CauseTopic topic) {
  CauseReport r;
  const CountryState* c = world.find_country(world.player_country());
  switch (topic) {
  case CauseTopic::Treasury:
    r.heading = "Cash flows, last day";
    r.decimals = 1;
    if (c) r.terms = treasury_causes(c->period);
    break;
  case CauseTopic::Gdp:
    r.heading = "What moved GDP (% a year)";
    r.decimals = 2;
    r.unit = "%";
    if (c) r.terms = gdp_causes(world, *c);
    break;
  case CauseTopic::Inflation:
    // The terms add up to the rate inflation is moving toward.
    r.heading = "Inflation";
    if (c) r.terms = inflation_causes(*c);
    if (c) r.heading += " " + percent(c->inflation) + ", heading for " + percent(sum_of(r.terms) / 100.0);
    r.decimals = 2;
    r.unit = " pts";
    break;
  case CauseTopic::InterestRate:
    // The terms add up to the rate the central bank and lenders aim at.
    r.heading = "Interest rate";
    if (c) r.terms = interest_causes(*c);
    if (c) r.heading += " " + percent(c->interest_rate) + ", heading for " + percent(sum_of(r.terms) / 100.0);
    r.decimals = 2;
    r.unit = " pts";
    break;
  case CauseTopic::Unrest:
    r.heading = "Unrest change, last day";
    r.decimals = 4;
    if (c) r.terms = unrest_causes(world, c->id);
    break;
  case CauseTopic::Trade:
    r.heading = "Trade cash, last day";
    r.decimals = 1;
    if (c) r.terms = trade_causes(*c);
    break;
  case CauseTopic::ExchangeRate:
    r.heading = "What moves the exchange rate (% a year)";
    r.decimals = 2;
    r.unit = "%";
    if (c) r.terms = exchange_rate_causes(*c);
    break;
  case CauseTopic::Debt:
    r.heading = "Debt change, last day";
    r.decimals = 1;
    if (c) r.terms = debt_causes(c->period);
    break;
  }
  return r;
}

} // namespace gsg
