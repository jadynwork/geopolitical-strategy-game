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
  /// Its special effect, applied where that system lives (shown in
  /// law_effect_text).
  std::string_view effect;
};

struct LawParams {
  /// Political capital: starting amount, cap, and daily regeneration
  /// k_regen · (0.5 + approval) · (0.5 + trust).
  static inline double k_starting_capital = 3.0;
  static inline double k_capital_cap = 10.0;
  static inline double k_capital_regen = 0.004;
  /// Repeal costs this share of the law's enactment cost.
  static inline double k_repeal_cost_share = 0.5;
  /// Legislative cooldown: base · (0.6 + 0.8 · mass) · (1.2 − 0.4 · trust) days.
  static inline double k_cooldown_days = 120.0;
  /// Unrest added to every owned region over the 30 days after an enactment or
  /// repeal, in total: k_change_unrest · (1 − trust).
  static inline double k_change_unrest = 0.03;
  static constexpr std::uint32_t k_change_unrest_days = 30;
  /// Trust lost when a law is repealed within k_early_repeal_days of enactment.
  static inline double k_early_repeal_trust = 0.03;
  static constexpr std::uint32_t k_early_repeal_days = 365;
  /// Law effects from P2e. Fiscal Rule: risk premium cut (yearly rate), and
  /// its holder skips the automatic debt brake (D-014). Strategic Reserves:
  /// extra share of blocked trade re-routed at once. Professional Army: army
  /// upkeep multiplier. Conscription: mobilisation ceiling multiplier.
  /// Forward Basing: power projection multiplier.
  static inline double k_fiscal_rule_premium = 0.01;
  static inline double k_reserves_diversion = 0.15;
  static inline double k_professional_upkeep = 1.10;
  static inline double k_conscription_ceiling = 1.5;
  static inline double k_forward_basing_projection = 1.3;
  /// Corridor control: share of newly blocked trade that still gets through
  /// when the country, or an ally, projects power (D-049).
  static inline double k_corridor_diversion = 0.15;
  /// AI law choice: political capital kept back for emergencies, the trade
  /// shock that calls for Strategic Reserves and the one that ends the need,
  /// the risk premium above which it takes on no new cost and the one at
  /// which it gives a costly law up, and the least approval for an unpopular
  /// or optional law.
  static inline double k_ai_law_reserve = 2.0;
  static inline double k_ai_law_shock = 0.05;
  static inline double k_ai_law_shock_over = 0.01;
  static inline double k_ai_law_premium_ok = 0.01;
  static inline double k_ai_law_premium_bad = 0.05;
  static inline double k_ai_law_min_approval = 0.40;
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

/// What a law does, in one short line for the screen: the sliders it holds,
/// what it speeds up, and what it costs.
[[nodiscard]] std::string law_effect_text(const LawDef& law);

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

/// What an AI government looks at when it considers a law, once a month.
struct AiLawView {
  /// The law its personality favours in good times (a catalogue id).
  std::string_view favourite;
  double approval{0.5};
  double risk_premium{0.0};
  /// Share of its trade newly blocked (sanctions, wars).
  double trade_shock{0.0};
  bool at_war{false};
  /// A fast-rising neighbour (assessment.hpp).
  bool threatened{false};
};
/// The law an AI would enact now, or empty. A need comes first: Conscription
/// or a Professional Army in war or under threat, Strategic Reserves when its
/// trade is cut off. Without one it saves up for its favourite, keeping
/// k_ai_law_reserve capital back, and only while its credit and approval are
/// sound.
[[nodiscard]] std::string_view ai_law_to_enact(const GovernmentState& gov,
                                               const AiLawView& view) noexcept;
/// The law an AI would repeal now, or empty: a need law whose need has
/// passed, or a costly one it can no longer afford. Never within
/// k_early_repeal_days, so the AI does not break fresh commitments.
[[nodiscard]] std::string_view ai_law_to_repeal(const GovernmentState& gov,
                                                const AiLawView& view) noexcept;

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
