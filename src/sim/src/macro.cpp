#include "gsg/sim/macro.hpp"

#include <algorithm>
#include <cmath>

namespace gsg {

double cobb_douglas(double tfp, double capital, double labor,
                    double capital_share) noexcept {
  if (tfp <= 0.0 || capital <= 0.0 || labor <= 0.0) {
    return 0.0;
  }
  return tfp * std::pow(capital, capital_share) * std::pow(labor, 1.0 - capital_share);
}

double accumulate_capital(double capital, double investment, double depreciation,
                          double dt_years) noexcept {
  const double next = capital + (investment - depreciation * capital) * dt_years;
  return next > 0.0 ? next : 0.0;
}

double calibrate_tfp(double output, double capital, double labor,
                     double capital_share) noexcept {
  const double unit = cobb_douglas(1.0, capital, labor, capital_share);
  if (output <= 0.0 || unit <= 0.0) {
    return 0.0;
  }
  return output / unit;
}

double output_gap(double output, double potential) noexcept {
  if (potential <= 0.0) {
    return 0.0;
  }
  return output / potential - 1.0;
}

double okun_unemployment(double natural, double gap, double okun) noexcept {
  return std::clamp(natural - okun * gap, 0.0, 1.0);
}

double phillips_inflation(double expected, double gap, double slope,
                          double supply) noexcept {
  return expected + slope * gap + supply;
}

double update_expectations(double expected, double actual, double target, double adaptive,
                           double anchor, double dt_years) noexcept {
  const double a = std::clamp(adaptive * dt_years, 0.0, 1.0);
  const double m = std::clamp(anchor * dt_years, 0.0, 1.0);
  return expected + a * (actual - expected) + m * (target - expected);
}

double taylor_rate(double neutral_real, double inflation, double target, double gap,
                   double w_inflation, double w_gap) noexcept {
  const double rate =
      neutral_real + inflation + w_inflation * (inflation - target) + w_gap * gap;
  return rate > 0.0 ? rate : 0.0;
}

double risk_premium(double debt_ratio, double safe_ratio, double slope,
                    double cap) noexcept {
  const double excess = debt_ratio - safe_ratio;
  if (excess <= 0.0) {
    return 0.0;
  }
  return std::min(cap, slope * excess);
}

DebtDynamics debt_dynamics(double debt_ratio, double rate, double growth,
                           double primary_balance_ratio) noexcept {
  DebtDynamics out;
  const double denom = 1.0 + growth;
  if (denom <= 0.0) {
    out.next = debt_ratio - primary_balance_ratio;
    out.primary = -primary_balance_ratio;
    return out;
  }
  out.interest_growth = debt_ratio * (rate - growth) / denom;
  out.primary = -primary_balance_ratio;
  out.next = debt_ratio + out.interest_growth + out.primary;
  return out;
}

} // namespace gsg
