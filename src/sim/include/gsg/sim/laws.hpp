#pragma once

// Laws: sticky commitments over the policy sliders
// (docs/INERTIA_ARCHITECTURE.md section 2.6, phase P2c).
//
// A law in force holds one or two sliders inside a band (a floor or a
// ceiling), speeds the stock of its engine, and can shift approval each day.
// Enacting or repealing one costs political capital, starts a legislative
// cooldown, and unsettles every region for 30 days in proportion to
// (1 − institutional trust). Repealing a law within a year of enacting it
// also costs trust. The world applies all of this in WorldState
// (enact_law, repeal_law, apply_laws_day); this file holds the catalogue and
// the pure rules.
//
// PLACEHOLDER: every number here is a model parameter to tune against the
// proof tests, not a statistic.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

/// The sliders a law can bind.
enum class PolicyLever : std::uint8_t {
  None = 0,
  TaxRate,
  Military,
  AntiCorruption,
  Healthcare,
  Energy,
  Materials,
  DebtRepayment,
};

/// Keeps one slider inside [min, max] while the law is in force.
struct LawBand {
  PolicyLever lever{PolicyLever::None};
  double min{0.0};
  double max{1.0};
};

/// A law in the catalogue.
struct LawDef {
  std::string_view id;
  std::string_view name;
  /// The engine whose stock it speeds: 0 economy, 1 legitimacy, 2 military
  /// (gsg::Engine order).
  std::uint8_t engine{0};
  double political_capital_cost{0.0};
  std::array<LawBand, 2> bands{};
  /// Multiplies the rise rate of its engine's stock.
  double gain_multiplier{1.0};
  /// Multiplies every engine's build lag (Civil Service Reform shortens all).
  double lag_multiplier{1.0};
  /// Approval change per day while in force.
  double approval_daily_delta{0.0};
  /// What the law will also do once its own system lands (shown, not applied).
  std::string_view later;
};

struct LawParams {
  /// Political capital: starting amount, cap, and daily regeneration
  /// k_regen · (0.5 + approval) · (0.5 + trust).
  static constexpr double k_starting_capital = 3.0;
  static constexpr double k_capital_cap = 10.0;
  static constexpr double k_capital_regen = 0.004;
  /// Repeal costs this share of the law's enactment cost.
  static constexpr double k_repeal_cost_share = 0.5;
  /// Legislative cooldown: base · (0.6 + 0.8 · mass) · (1.2 − 0.4 · trust) days.
  static constexpr double k_cooldown_days = 120.0;
  /// Unrest added to every owned region over the 30 days after an enactment or
  /// repeal, in total: k_change_unrest · (1 − trust).
  static constexpr double k_change_unrest = 0.03;
  static constexpr std::uint32_t k_change_unrest_days = 30;
  /// Trust lost when a law is repealed within k_early_repeal_days of enactment.
  static constexpr double k_early_repeal_trust = 0.03;
  static constexpr std::uint32_t k_early_repeal_days = 365;
  /// Law effects from P2e. Fiscal Rule: risk premium cut (yearly rate), and
  /// its holder skips the automatic debt brake (D-014). Strategic Reserves:
  /// extra share of blocked trade re-routed at once. Professional Army: army
  /// upkeep multiplier. Conscription: mobilisation ceiling multiplier.
  /// Forward Basing: power projection multiplier.
  static constexpr double k_fiscal_rule_premium = 0.01;
  static constexpr double k_reserves_diversion = 0.15;
  static constexpr double k_professional_upkeep = 1.10;
  static constexpr double k_conscription_ceiling = 1.5;
  static constexpr double k_forward_basing_projection = 1.3;
};

/// A country's government state for laws (saved on CountryState from v51;
/// the day counters and pending trust hit from v53).
struct GovernmentState {
  double political_capital{0.0};
  std::vector<std::string> adopted;
  /// Days each adopted law has been in force (same order as `adopted`).
  std::vector<std::uint32_t> days_in_force;
  /// Days left before the next enactment or repeal is allowed.
  std::uint32_t cooldown_days{0};
  /// Days since the last enactment or repeal (large when there was none).
  std::uint32_t days_since_change{k_no_change};
  /// Trust to take off on the next day (an early repeal).
  double pending_trust_hit{0.0};

  static constexpr std::uint32_t k_no_change = 0xFFFFFFFFu;

  [[nodiscard]] friend bool operator==(const GovernmentState&, const GovernmentState&) = default;
};

/// The law catalogue: three laws per engine.
[[nodiscard]] std::span<const LawDef> law_catalogue() noexcept;

/// Returns the catalogue entry for `id`, or nullptr if there is none.
[[nodiscard]] const LawDef* find_law(std::string_view id) noexcept;

[[nodiscard]] bool is_adopted(const GovernmentState& gov, std::string_view id) noexcept;

/// Why an enactment or repeal was refused.
enum class LawError : std::uint8_t {
  None = 0,
  UnknownCountry,
  UnknownLaw,
  AlreadyInForce,
  NotInForce,
  Cooldown,
  NotEnoughCapital,
};
[[nodiscard]] std::string_view law_error_text(LawError error) noexcept;

/// What stops an enactment (None when it can go ahead).
[[nodiscard]] LawError can_enact(const GovernmentState& gov, const LawDef& law) noexcept;
/// What stops a repeal (None when it can go ahead).
[[nodiscard]] LawError can_repeal(const GovernmentState& gov, const LawDef& law) noexcept;

/// Legislative cooldown in days for a mass and trust in [0, 1].
[[nodiscard]] std::uint32_t law_cooldown_days(double mass, double trust) noexcept;

/// Enacts or repeals on the government state alone (capital, list, counters,
/// cooldown, early-repeal trust hit). Returns the refusal, or None.
[[nodiscard]] LawError enact_on(GovernmentState& gov, const LawDef& law, double mass,
                                double trust);
[[nodiscard]] LawError repeal_on(GovernmentState& gov, const LawDef& law, double mass,
                                 double trust);

/// Adds capital, clamped to [0, cap].
void add_political_capital(GovernmentState& gov, double amount, double cap);

/// Product of the gain multipliers of the adopted laws for one engine, the
/// product of every adopted law's lag multiplier, and the summed approval
/// change. Unknown ids contribute nothing.
struct LawTotals {
  std::array<double, 3> gain{1.0, 1.0, 1.0};
  double lag{1.0};
  double approval_daily{0.0};
};
[[nodiscard]] LawTotals law_totals(const GovernmentState& gov) noexcept;

}  // namespace gsg
