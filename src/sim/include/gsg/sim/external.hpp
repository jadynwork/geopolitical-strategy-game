#pragma once

/// External sector (economy stage 5): trade volumes, the real exchange rate,
/// the current account, foreign-exchange reserves, and import prices.
///
/// Every function here is pure and deterministic. The numbers in
/// ExternalParams are MODEL PARAMETERS (elasticities and adjustment speeds of
/// the kind used in textbook open-economy models), not real-world statistics.
/// The real figures come from the sourced statistics pack
/// (data/world/statistics/indicators.csv): exports, imports and the current
/// account as a share of GDP, reserves, GDP in US dollars, and the official
/// exchange rate. A country whose exports or imports are missing in the pack
/// has no external sector in the model (ExternalState::active() is false);
/// nothing is filled in for it.
///
/// Model (one country; the rest of the world is the other calibrated countries):
///   Real exchange rate q, 1 at the start; q > 1 is a real depreciation
///   (domestic goods are cheaper abroad).
///     d ln q / dt = − θr · (rr − rr0)              real-rate (UIP) channel
///                   + θρ · (ρ − ρ0)                 sovereign risk premium
///                   − θca · (ca − ca0)              current-account pressure
///                   + θR · reserve_stress           reserves below adequacy
///                   − θppp · ln q                   reversion to purchasing power parity
///     rr = interest rate − premium − inflation (the rate a foreign saver is
///     paid for holding the currency, net of default risk); the gap rr − rr0
///     is capped at ±k_fx_real_rate_gap_cap
///   Trade, as shares of potential output (Armington-style constant elasticities):
///     exports  x = x0 · q^εx · (1 + world gap)^ηx
///     imports  m = m0 · q^(−εm) · (1 + own gap)^min(ηm, k_max_marginal_import/m0)
///   Net exports nx = x − m. The demand line in GDP is the day's change of
///   x − m(gap = 0), times regional GDP: relative prices and foreign demand
///   move output, while imports that follow the country's own output are a
///   leak already inside that output (counting them again made the gap
///   explode for economies that import more than 2/3 of GDP). The stage 2 gap-closing term then pulls output back
///   to potential, so a depreciation boosts output for a while, not forever.
///   Current account ca = nx + income0, where income0 = ca0 − (x0 − m0) is the
///   starting primary and secondary income balance, held fixed.
///   Reserves R (share of potential output): dR/dt = ca − ca0. The start's
///   deficit or surplus is financed by the capital account it had; only the
///   change from that start draws on reserves.
///   Reserve adequacy in months of imports = 12 · R / m. Stress starts below
///   min(k_adequate_import_months, starting months), so a country is not in
///   crisis on day one because of where its data starts.
///   Import-price inflation (Phillips supply term)
///     = pass-through · min(m, k_max_basket_import_share) · d ln q/dt.
///   Nominal exchange rate e (local currency per US dollar), display only:
///     d ln e / dt = d ln q / dt + (π − π*)
///
/// Marshall-Lerner holds with the default elasticities (εx + εm > 1), so a
/// real depreciation improves the trade balance.

#include <cstdint>

namespace gsg {

struct ExternalParams {
  /// Price elasticity of exports to the real exchange rate (εx).
  static constexpr double k_export_price_elasticity = 0.8;
  /// Price elasticity of imports to the real exchange rate (εm).
  static constexpr double k_import_price_elasticity = 0.6;
  /// Elasticity of exports to world demand (the world output gap) (ηx).
  static constexpr double k_export_income_elasticity = 1.5;
  /// Elasticity of imports to domestic demand (the own output gap) (ηm).
  static constexpr double k_import_income_elasticity = 1.5;
  /// Cap on extra imports per unit of extra output (ηm · m0). Entrepot
  /// economies (imports above GDP) buy mostly re-exports and export inputs,
  /// so their imports do not rise one-for-one with domestic demand; the
  /// trade loop is also only stable while this stays below 1.
  static constexpr double k_max_marginal_import = 0.5;
  /// Cap on the import share of the consumer basket used for pass-through,
  /// for the same reason (gross imports above GDP are not all consumed).
  static constexpr double k_max_basket_import_share = 0.5;
  /// Yearly log appreciation per point of real rate above the start (θr).
  static constexpr double k_fx_real_rate = 2.0;
  /// The real-rate gap that moves the currency is capped at this size: past
  /// a few points, capital controls and credibility, not the rate, decide.
  static constexpr double k_fx_real_rate_gap_cap = 0.05;
  /// Yearly log depreciation per point of risk premium above the start (θρ).
  static constexpr double k_fx_risk_premium = 2.0;
  /// Yearly log depreciation per point of current account below the start (θca).
  static constexpr double k_fx_current_account = 1.0;
  /// Yearly log depreciation at full reserve stress (θR).
  static constexpr double k_fx_reserve_stress = 0.10;
  /// Yearly reversion of ln q toward 0 (θppp). ln 2 / 0.15 is a half-life of
  /// about 4.6 years, inside the 3-5 years usually reported for real exchange
  /// rate deviations.
  static constexpr double k_fx_ppp_reversion = 0.15;
  /// Share of an import-price change passed into consumer prices.
  static constexpr double k_import_pass_through = 0.6;
  /// Cap on the import-price term of the inflation target, yearly rate.
  static constexpr double k_import_inflation_cap = 0.10;
  /// Reserves worth this many months of imports count as adequate.
  static constexpr double k_adequate_import_months = 3.0;
  /// World inflation π* used to move the nominal rate (the model's target).
  static constexpr double k_world_inflation = 0.02;
  /// The real exchange rate stays inside [1/k_q_bound, k_q_bound].
  static constexpr double k_q_bound = 4.0;
  /// Reserves never go below zero; this floor keeps months-of-imports finite.
  static constexpr double k_min_import_share = 1e-6;
  static constexpr double k_days_per_year = 365.0;
};

/// Saved per-country external state. `export_share0 <= 0` or
/// `import_share0 <= 0` means the pack has no trade data for the country and
/// the external sector is off.
struct ExternalState {
  /// Starting exports and imports / GDP (sourced).
  double export_share0{0.0};
  double import_share0{0.0};
  /// Starting primary + secondary income balance / GDP: ca0 − (x0 − m0).
  /// 0 when the current account is missing in the pack.
  double income_share0{0.0};
  /// Starting current account / GDP (x0 − m0 + income0).
  double current_account0{0.0};
  /// Starting reserves / GDP. Negative means the pack has no reserves figure
  /// (no reserve channel for this country).
  double reserves0{-1.0};
  /// Reserves / potential output now (same sign convention as reserves0).
  double reserves{-1.0};
  /// Starting real rate net of premium, and starting premium (set on the first
  /// external day, once the macro core has calibrated the rate).
  double real_rate0{0.0};
  double premium0{0.0};
  bool rates_set{false};
  /// Real exchange rate (1 at start; above 1 is a depreciation).
  double real_fx{1.0};
  /// Official exchange rate, local currency per US dollar. 0 when missing.
  double nominal_fx{0.0};
  /// The demand part of net exports / potential output after the last
  /// external day: exports less imports at the starting output level (only
  /// relative prices and foreign demand move it; imports that follow the
  /// country's own output are a leak inside that output, not a new demand
  /// shock). The GDP line is the change of this from one day to the next.
  double net_exports{0.0};
  /// Weight of this country in world demand: GDP in current US dollars from
  /// the pack (0 when missing: the country then does not weigh in).
  double world_weight{0.0};

  [[nodiscard]] bool active() const noexcept {
    return export_share0 > 0.0 && import_share0 > 0.0;
  }
  [[nodiscard]] bool has_reserves() const noexcept { return reserves0 >= 0.0; }

  [[nodiscard]] friend bool operator==(const ExternalState&, const ExternalState&) = default;
};

/// Why the external numbers are what they are (ephemeral; rebuilt each day).
struct ExternalExplain {
  double exports{0.0};        ///< share of potential output
  double imports{0.0};        ///< share of potential output
  double net_exports{0.0};
  double current_account{0.0};
  double reserve_months{0.0}; ///< months of imports, 0 when unknown
  double reserve_stress{0.0}; ///< 0..1
  // Terms of d ln q / dt (yearly).
  double fx_real_rate{0.0};
  double fx_risk_premium{0.0};
  double fx_current_account{0.0};
  double fx_reserves{0.0};
  double fx_ppp{0.0};
  double fx_change{0.0};      ///< sum of the five terms, yearly
  double import_inflation{0.0}; ///< Phillips supply term, yearly
  double net_exports_change{0.0}; ///< today's change of nx (share of potential)
};

/// Exports / potential output: x0 · q^εx · (1 + world_gap)^ηx.
[[nodiscard]] double export_share(double x0, double real_fx, double world_gap) noexcept;

/// Imports / potential output: m0 · q^(−εm) · (1 + own_gap)^ηm.
[[nodiscard]] double import_share(double m0, double real_fx, double own_gap) noexcept;

/// Months of imports that reserves cover. 0 when imports are not positive.
[[nodiscard]] double reserve_months(double reserves, double imports) noexcept;

/// 0 when reserves cover at least `threshold_months`; rises linearly to 1 at 0.
[[nodiscard]] double reserve_stress(double months, double threshold_months) noexcept;

/// Inputs for one day of the real exchange rate.
struct FxInputs {
  double real_rate{0.0};   ///< rate − premium − expected inflation
  double real_rate0{0.0};
  double premium{0.0};
  double premium0{0.0};
  double current_account{0.0};
  double current_account0{0.0};
  double reserve_stress{0.0};
  double real_fx{1.0};
};

/// Terms of d ln q / dt (yearly) and their sum. Fills the fx_* fields of
/// `explain` and returns the sum.
[[nodiscard]] double real_fx_change(const FxInputs& in, ExternalExplain& explain) noexcept;

/// q after dt years of the yearly log change, inside the k_q_bound band.
[[nodiscard]] double step_real_fx(double real_fx, double yearly_log_change,
                                  double dt_years) noexcept;

/// Pass-through · imports · d ln q / dt, capped at ±k_import_inflation_cap.
[[nodiscard]] double import_price_inflation(double imports, double yearly_log_change) noexcept;

} // namespace gsg
