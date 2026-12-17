#include "gsg/sim/external.hpp"

#include <algorithm>
#include <cmath>

namespace gsg {

namespace {

[[nodiscard]] double positive_base(double v) noexcept {
  // (1 + gap) is clamped so the power stays defined when output collapses.
  return std::max(v, 0.05);
}

} // namespace

double export_share(double x0, double real_fx, double world_gap) noexcept {
  if (x0 <= 0.0 || real_fx <= 0.0) {
    return 0.0;
  }
  using P = ExternalParams;
  return x0 * std::pow(real_fx, P::k_export_price_elasticity) *
         std::pow(positive_base(1.0 + world_gap), P::k_export_income_elasticity);
}

double import_share(double m0, double real_fx, double own_gap) noexcept {
  if (m0 <= 0.0 || real_fx <= 0.0) {
    return 0.0;
  }
  using P = ExternalParams;
  // Marginal propensity to import out of domestic output: ηm · m0, capped.
  // Entrepot economies import more than their GDP, mostly as re-exports and
  // export inputs; their extra imports per unit of extra output cannot exceed
  // the cap. Above 1 the trade loop would also make the output gap explode.
  const double income_elasticity =
      std::min(P::k_import_income_elasticity, P::k_max_marginal_import / m0);
  return m0 * std::pow(real_fx, -P::k_import_price_elasticity) *
         std::pow(positive_base(1.0 + own_gap), income_elasticity);
}

double reserve_months(double reserves, double imports) noexcept {
  if (imports <= 0.0 || reserves <= 0.0) {
    return 0.0;
  }
  return 12.0 * reserves / imports;
}

double reserve_stress(double months, double threshold_months) noexcept {
  if (threshold_months <= 0.0 || months >= threshold_months) {
    return 0.0;
  }
  return std::clamp(1.0 - months / threshold_months, 0.0, 1.0);
}

double real_fx_change(const FxInputs& in, ExternalExplain& e) noexcept {
  using P = ExternalParams;
  e.fx_real_rate = -P::k_fx_real_rate * std::clamp(in.real_rate - in.real_rate0,
                                                    -P::k_fx_real_rate_gap_cap,
                                                    P::k_fx_real_rate_gap_cap);
  e.fx_risk_premium = P::k_fx_risk_premium * (in.premium - in.premium0);
  e.fx_current_account = -P::k_fx_current_account * (in.current_account - in.current_account0);
  e.fx_reserves = P::k_fx_reserve_stress * std::clamp(in.reserve_stress, 0.0, 1.0);
  e.fx_ppp = in.real_fx > 0.0 ? -P::k_fx_ppp_reversion * std::log(in.real_fx) : 0.0;
  e.fx_change =
      e.fx_real_rate + e.fx_risk_premium + e.fx_current_account + e.fx_reserves + e.fx_ppp;
  return e.fx_change;
}

double step_real_fx(double real_fx, double yearly_log_change, double dt_years) noexcept {
  using P = ExternalParams;
  const double base = real_fx > 0.0 ? real_fx : 1.0;
  const double next = base * std::exp(yearly_log_change * dt_years);
  return std::clamp(next, 1.0 / P::k_q_bound, P::k_q_bound);
}

double import_price_inflation(double imports, double yearly_log_change) noexcept {
  using P = ExternalParams;
  const double basket = std::clamp(imports, 0.0, P::k_max_basket_import_share);
  const double term = P::k_import_pass_through * basket * yearly_log_change;
  return std::clamp(term, -P::k_import_inflation_cap, P::k_import_inflation_cap);
}

} // namespace gsg
