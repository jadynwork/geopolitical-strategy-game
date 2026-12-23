#pragma once

/// National macroeconomic core (economy stage 1).
///
/// Every function here is pure and deterministic. The numbers in MacroParams
/// are MODEL PARAMETERS (textbook calibrations of the model's shape), not
/// real-world statistics. Real figures (population, GDP, unemployment,
/// inflation, debt) come from the roster data; these parameters only say how
/// those figures respond to each other.
///
/// Model (one country, settled every k_settle_days days):
///   Labor at the natural rate   L* = Σ population · (1 − u*)
///   Potential output            Y* = A · K^α · L*^(1−α)            (Cobb-Douglas)
///   Output gap                  gap = Y / Y* − 1                    (Y = Σ pop · gdp index)
///   Capital                     K' = K + (s · Y − δ · K) · Δt
///   Technology                  A' = A · (1 + g_A · Δt),  g_A = research effect
///   Okun's law                  u_target = u* − β · gap
///   Phillips curve              π_target = π_e + κ · gap + supply shocks
///   Expectations                π_e' = π_e + λ(π − π_e) + μ(π* − π_e)
///   Taylor rule                 i = max(0, r* + π + φπ(π − π*) + φy · gap)
///   Sovereign risk premium      ρ = slope · max(0, d − d_safe)
///   Debt law (decomposition)    d' = d · (1 + r)/(1 + g) − pb
///
/// The daily simulation keeps its existing step-limited drifts. The macro core
/// supplies the targets they move toward, so every change traces back to a
/// named term (see MacroExplain).

#include <cstdint>

namespace gsg {

struct MacroParams {
  /// Capital share of output α in Y = A K^α L^(1−α).
  static inline double k_capital_share = 1.0 / 3.0;
  /// Capital depreciation δ per year.
  static inline double k_depreciation = 0.05;
  /// Starting capital / yearly output. Used once to calibrate K, then A.
  static inline double k_capital_output_ratio = 3.0;
  /// Gross private investment as a share of output (s).
  static inline double k_private_investment_share = 0.20;
  /// Extra investment share at infrastructure investment slider 1.
  static inline double k_public_investment_share = 0.05;
  /// Yearly TFP growth per unit of research_level.
  static inline double k_tfp_research_growth = 0.02;
  /// Okun coefficient β: unemployment points per point of output gap.
  static inline double k_okun = 0.5;
  /// Phillips slope κ: yearly inflation points per point of output gap.
  static inline double k_phillips_slope = 0.3;
  /// Expectations: weight on last settle's inflation (adaptive part) per year.
  static inline double k_expectation_adaptive = 0.6;
  /// Expectations: pull toward the inflation target (anchoring) per year.
  static inline double k_expectation_anchor = 0.3;
  /// Inflation target π*.
  static inline double k_inflation_target = 0.02;
  /// Neutral real interest rate r*.
  static inline double k_neutral_real_rate = 0.02;
  /// Taylor weights φπ and φy (Taylor 1993 values).
  static inline double k_taylor_inflation = 0.5;
  static inline double k_taylor_gap = 0.5;
  /// Debt / GDP above which lenders charge a premium.
  static inline double k_safe_debt_ratio = 0.9;
  /// Premium in yearly rate per point of debt / GDP above the safe ratio.
  static inline double k_risk_premium_slope = 0.03;
  /// Cap on the risk premium.
  static inline double k_risk_premium_cap = 0.15;
  /// Yearly GDP growth lost per point of real policy rate above neutral.
  static inline double k_rate_demand_effect = 0.5;
  // --- Stage 2: supply side ---------------------------------------------
  /// Yearly share of the output gap that closes (demand returns to potential).
  static inline double k_gap_closing = 1.2;
  /// Log-level semi-elasticities of regional output to structural conditions.
  /// Changes since calibration shift the output LEVEL once; they are not a
  /// permanent growth drag. Model parameters, not statistics.
  static inline double k_level_infrastructure = 0.3;
  static inline double k_level_education = 0.5;
  static inline double k_level_healthcare = 0.3;
  static inline double k_level_corruption = -0.4;
  static inline double k_level_crime = -0.2;
  static inline double k_level_unrest = -0.3;
  /// Extra disruption per point of unrest above k_level_unrest_threshold.
  static inline double k_level_unrest_disruption = -0.5;
  static inline double k_level_unrest_threshold = 0.5;
  /// Per point of inflation above the target.
  static inline double k_level_inflation = -0.3;
  /// Per point of tax rate above the default rate.
  static inline double k_level_tax = -0.2;

  // --- Stage 3: fiscal accounts in GDP units -----------------------------
  /// Tax revenue / GDP when the data has none (test worlds). Model default.
  static inline double k_default_tax_revenue_share = 0.20;
  /// Starting treasury as a share of yearly GDP (no cash data exists).
  static inline double k_starting_cash_share = 0.05;
  /// Rise of debt/GDP over its start (as a share of it) at which a country no
  /// longer borrows to keep that cash (D-063). Below it the cash kept shrinks
  /// in proportion.
  static inline double k_reserve_debt_drift = 0.05;

  /// Days between settlements (the design map settles the economy monthly).
  static constexpr std::uint32_t k_settle_days = 30;
  static inline double k_days_per_year = 365.0;

  // --- Stage 3.2: fiscal response (debt brake) ---------------------------
  // The calibrated spending level holds the starting debt ratio only while
  // rates stay at their starting level. When the risk premium or the Taylor
  // rule lifts yields, debt drifts above the start with no policy reply.
  // Each settlement with debt above its start cuts non-military spending:
  //   cost_scale *= 1 − min(k_fiscal_response · (ratio − start) / start, k_fiscal_step).
  // Debt below the start changes nothing; sliders are the only way up.
  // Placeholder values: they set the speed of the reply, not any real
  // government's rule.
  static inline double k_fiscal_response = 10.0;
  static inline double k_fiscal_step = 0.10;
};

/// Y = A · K^α · L^(1−α). Returns 0 when any input is not positive.
[[nodiscard]] double cobb_douglas(double tfp, double capital, double labor,
                                  double capital_share) noexcept;

/// K after dt years: K + (investment − δK)·dt, floored at 0.
[[nodiscard]] double accumulate_capital(double capital, double investment,
                                        double depreciation, double dt_years) noexcept;

/// TFP that makes cobb_douglas(A, K, L) equal `output`. 0 if inputs are not positive.
[[nodiscard]] double calibrate_tfp(double output, double capital, double labor,
                                   double capital_share) noexcept;

/// Y / Y* − 1, or 0 when potential is not positive.
[[nodiscard]] double output_gap(double output, double potential) noexcept;

/// u* − β·gap, clamped to [0, 1].
[[nodiscard]] double okun_unemployment(double natural, double gap, double okun) noexcept;

/// π_e + κ·gap + supply.
[[nodiscard]] double phillips_inflation(double expected, double gap, double slope,
                                        double supply) noexcept;

/// One settle of expectations over dt years (adaptive + anchoring).
[[nodiscard]] double update_expectations(double expected, double actual, double target,
                                         double adaptive, double anchor,
                                         double dt_years) noexcept;

/// max(0, r* + π + φπ(π − π*) + φy·gap).
[[nodiscard]] double taylor_rate(double neutral_real, double inflation, double target,
                                 double gap, double w_inflation, double w_gap) noexcept;

/// min(cap, slope · max(0, d − d_safe)).
[[nodiscard]] double risk_premium(double debt_ratio, double safe_ratio, double slope,
                                  double cap) noexcept;

/// d' = d·(1+r)/(1+g) − pb, split into its causes.
struct DebtDynamics {
  double interest_growth{0.0}; ///< d·(r−g)/(1+g): effect of interest vs growth
  double primary{0.0};         ///< −pb: effect of the primary balance
  double next{0.0};            ///< resulting debt ratio
};
/// Structural terms of a region's log output level (stage 2). Each term is
/// weight × condition; GDP moves by the change of their sum since yesterday.
struct StructureTerms {
  double infrastructure{0.0};
  double education{0.0};
  double healthcare{0.0};
  double corruption{0.0};
  double crime{0.0};
  double unrest{0.0};
  double inflation{0.0};
  double tax{0.0};
  double employment{0.0}; ///< (1−α)·ln(1 − u): labor input in Cobb-Douglas

  [[nodiscard]] friend bool operator==(const StructureTerms&, const StructureTerms&) = default;
};

[[nodiscard]] StructureTerms structure_terms(double infrastructure, double education,
                                             double healthcare, double corruption,
                                             double crime, double unrest, double inflation,
                                             double tax_rate, double default_tax_rate,
                                             double unemployment) noexcept;

[[nodiscard]] DebtDynamics debt_dynamics(double debt_ratio, double rate, double growth,
                                         double primary_balance_ratio) noexcept;

/// Saved per-country macro state. `capital <= 0` means not calibrated yet;
/// the world calibrates it from current output on the next day.
struct MacroState {
  double capital{0.0};
  double tfp{0.0};
  double natural_unemployment{0.0};
  double expected_inflation{0.0};
  double policy_rate{0.0};
  double output_gap{0.0};
  /// Yearly growth of potential output per person at the last settle (stage 2).
  double potential_growth{0.0};
  /// Stage 3: multipliers that turn placeholder budget units into GDP units,
  /// set on the first calibrated economy day so that default-slider revenue
  /// is tax_revenue_share · GDP and default-slider spending matches it.
  double revenue_scale{0.0};
  double cost_scale{0.0};
  /// Military lines (military spending + army upkeep) get their own scale so
  /// that at the supported army they cost the real military share of GDP.
  double military_scale{0.0};
  /// Output per person at calibration (stage 3): approval's living-standard
  /// term compares today's figure with the country's own start.
  double start_output_per_person{0.0};
  /// Debt / GDP at calibration (stage 3): the premium starts above it.
  double start_debt_ratio{0.0};
  std::uint32_t days_since_settle{0};
  [[nodiscard]] bool fiscal_calibrated() const noexcept { return revenue_scale > 0.0; }

  [[nodiscard]] bool calibrated() const noexcept { return capital > 0.0; }

  [[nodiscard]] friend bool operator==(const MacroState&, const MacroState&) = default;
};

/// Why the macro numbers are what they are (ephemeral; rebuilt each settle).
struct MacroExplain {
  double output{0.0};
  double potential{0.0};
  double labor_natural{0.0};
  double investment{0.0};
  double depreciation{0.0};
  double tfp_growth{0.0};
  double potential_growth{0.0};  ///< yearly, from K, A and L* changes
  double unemployment_target{0.0};
  double phillips_expected{0.0};
  double phillips_gap{0.0};
  double phillips_supply{0.0};
  double phillips_fiscal{0.0};
  double phillips_import{0.0};   ///< stage 5: import prices (external.hpp)
  double phillips_scarcity{0.0}; ///< stage 6a: missing inputs (industry.hpp)
  double inflation_target{0.0};
  double taylor_neutral{0.0};
  double taylor_inflation{0.0};
  double taylor_gap{0.0};
  double risk_premium{0.0};
  double debt_ratio{0.0};
  double debt_interest_growth{0.0};
  double debt_primary{0.0};
  double real_rate_gap{0.0};      ///< policy − π − r*
  double demand_growth_effect{0.0}; ///< yearly GDP growth from real_rate_gap
};

} // namespace gsg
