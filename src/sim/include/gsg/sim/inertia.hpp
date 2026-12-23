#pragma once

/// Inertia and compounded accomplishment (docs/INERTIA_ARCHITECTURE.md).
///
/// Saved state and pure functions for the three national engines (economy,
/// legitimacy, military): effort pipelines with build lag, persistent stocks
/// with slow decay, structural ratchets with hysteresis, the shared-bandwidth
/// rule and mass (country size as physics).
///
/// Every function here is pure and deterministic. The numbers in
/// InertiaParams are MODEL PARAMETERS, labelled PLACEHOLDER until the proof
/// tests in the RFC tune them; they are not statistics for any country.
///
/// Contract stage (RFC phase P1a): the state is saved (format v51) and the
/// functions are tested, but the daily simulation does not call them yet, so a
/// game plays exactly as before. Knowledge, the fourth stock in the RFC, stays
/// `CountryState::research_level` rather than a second copy.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

enum class Engine : std::uint8_t { Economy = 0, Legitimacy = 1, Military = 2 };
inline constexpr std::size_t k_engine_count = 3;
using EngineArray = std::array<double, k_engine_count>;

/// Structural thresholds (RFC section 2.4). Tiers go up at `up` and only come
/// down below the lower `down` value.
enum class Ratchet : std::uint8_t {
  SanctionResistant = 0,   ///< industrial depth
  IndispensableSupplier,   ///< industrial depth or world share of a resource
  TrustedBorrower,         ///< institutional trust
  DurableInstitutions,     ///< institutional trust
  VeteranDoctrine,         ///< doctrine, two tiers
  CredibleDeterrent,       ///< doctrine tier 1 and deterrence above the median
  Count
};
inline constexpr std::size_t k_ratchet_count = static_cast<std::size_t>(Ratchet::Count);

struct InertiaParams {
  // --- Build lag (days before mass scaling) --------------------------------
  static inline double k_lag_economy_days = 365.0;
  static inline double k_lag_legitimacy_days = 180.0;
  static inline double k_lag_military_days = 270.0;
  /// τ = base · (k_lag_mass_base + k_lag_mass_slope · mass): 0.5× to 2×.
  static inline double k_lag_mass_base = 0.5;
  static inline double k_lag_mass_slope = 1.5;

  // --- Mass from dollar GDP -------------------------------------------------
  /// m = clamp(log10(gdp_usd / k_mass_gdp_floor_usd) / k_mass_log_span, 0, 1):
  /// about 0 at $1B and 1 at $30T.
  static inline double k_mass_gdp_floor_usd = 1.0e9;
  static inline double k_mass_log_span = 4.5;
  /// Mass used when a country has no sourced dollar GDP (D-015 gaps).
  static inline double k_mass_default = 0.3;

  // --- Stock dynamics (yearly rates; PLACEHOLDER) --------------------------
  static inline double k_gain_industrial_depth = 0.25;
  static inline double k_gain_trust = 0.30;
  static inline double k_gain_doctrine = 0.30;
  static inline double k_decay_industrial_depth = 0.03;
  static inline double k_decay_trust = 0.04;
  static inline double k_decay_doctrine = 0.05;
  static inline double k_decay_war_exhaustion = 0.25;
  /// Approval lost each day per unit of war exhaustion (P2d).
  static inline double k_exhaustion_approval = 0.0003;

  // --- Shared bandwidth (P2e) ---------------------------------------------
  /// capacity = (base + slope · mass) · (trust_base + trust_slope · trust).
  /// Load is the engines' effort above their calibrated start, times
  /// (1 + k_friction_mass · mass): a big federation spends more of its
  /// bandwidth per unit of effort.
  static inline double k_capacity_base = 0.25;
  static inline double k_capacity_mass_slope = 0.15;
  static inline double k_capacity_trust_base = 0.7;
  static inline double k_capacity_trust_slope = 0.6;
  static inline double k_friction_mass = 0.3;
  /// Political capital lost per day per unit of load above capacity.
  static inline double k_capital_overload = 0.01;
  /// Over capacity, the stocks of the engines nobody is pushing wear down
  /// (to their ratchet floor) at this yearly rate per unit of
  /// (load / capacity − 1): the blind spots of a country spread too thin.
  static inline double k_overload_decay = 0.10;
  /// Demand flows from the program sliders (world_gdp.cpp) keep their value
  /// at the calibrated sliders, but only this share of any change from there:
  /// lasting output now comes from the stocks, not from spending itself.
  static inline double k_flow_deviation = 0.25;
  /// Small countries build faster: rise rates × (base − slope · mass).
  static inline double k_agility_base = 1.25;
  static inline double k_agility_slope = 0.6;
  /// Unrest recovers faster with trust: rate × (base + slope · trust), against
  /// the same at the calibrated trust (so the start is unchanged).
  static inline double k_recovery_trust_base = 0.6;
  static inline double k_recovery_trust_slope = 0.8;

  // --- Ratchet thresholds and effects (P2e) --------------------------------
  static constexpr double k_sanction_resistant_up = 0.38;
  static constexpr double k_sanction_resistant_down = 0.28;
  static constexpr double k_indispensable_up = 0.70;
  static constexpr double k_indispensable_down = 0.52;
  static constexpr double k_trusted_borrower_up = 0.62;
  static constexpr double k_trusted_borrower_down = 0.47;
  static constexpr double k_durable_institutions_up = 0.70;
  static constexpr double k_durable_institutions_down = 0.58;
  static constexpr double k_veteran_doctrine_up_1 = 0.36;
  static constexpr double k_veteran_doctrine_down_1 = 0.28;
  static constexpr double k_veteran_doctrine_up_2 = 0.55;
  static constexpr double k_veteran_doctrine_down_2 = 0.45;
  /// Trusted borrower: safe debt ratio up, risk-premium slope down.
  static inline double k_trusted_safe_ratio = 0.3;
  static inline double k_trusted_slope_factor = 0.5;
  /// Sanction-resistant: blocked trade re-routed at once, and adaptation
  /// speed multiplier.
  static inline double k_resistant_diversion = 0.7;
  static inline double k_resistant_adaptation = 2.0;
  /// Veteran doctrine: experience of newly raised companies per tier, and the
  /// readiness floor (readiness ≥ this × doctrine once tier 1 is held).
  static inline double k_veteran_floor_1 = 0.20;
  static inline double k_veteran_floor_2 = 0.35;
  static inline double k_readiness_doctrine = 0.5;
  /// Credible deterrent: army ratio an AI needs to attack it (#90 asks 2).
  static inline double k_deterrent_ratio = 3.0;

  /// Starting doctrine: the experience AI starting companies already get.
  static inline double k_default_doctrine = 0.3;

  // --- Targets and adjustment (P2a; PLACEHOLDER) ---------------------------
  /// A stock's target moves this much per unit of effort above (or below)
  /// the engine's effort at calibration: target = anchor + slope · (effort − start).
  static inline double k_target_slope = 0.55;
  /// Below the calibrated effort the target does not fall (slope 0): AI
  /// governments trim the neutral starting programs (D-017) to almost nothing
  /// in default play, and the USA's year-2 growth already sits 0.02 points
  /// inside the five-year bound (−2.98% against −3%). Neglect is costed by
  /// the bandwidth and trust drains of P2e instead.
  static inline double k_target_slope_down = 0.0;
  /// Yearly share of the gap to the target that a stock closes when it rises
  /// (build) and when it falls (wear). Wear is slow: built capacity outlasts
  /// the spending that built it.
  static inline double k_rate_up_industrial_depth = 0.35;
  static inline double k_rate_up_trust = 0.45;
  static inline double k_rate_up_doctrine = 0.40;
  static inline double k_rate_down = 0.06;

  // --- Output level (P2a) ---------------------------------------------------
  /// Log-level semi-elasticities of potential output to each stock's change
  /// since calibration, like MacroParams::k_level_*: potential and GDP move
  /// together, so the output gap does not pull a built stock back.
  static inline double k_level_industrial_depth = 0.35;
  static inline double k_level_trust = 0.25;

  // --- What wears the stocks down (D-048; yearly shares of the stock) -------
  // These act on top of the targets and are the only way below a ratchet's
  // floor, so a milestone can be lost, but only to real trouble.
  /// Trust, per unit of average unrest above the protest threshold (or above
  /// a region's own normal level, where that is higher).
  static inline double k_wear_trust_unrest = 0.30;
  /// Trust, per unit of war exhaustion.
  static inline double k_wear_trust_exhaustion = 0.20;
  /// Trust, per unit of tax above, or public spending below, the harsh limits
  /// (EconomyParams, D-018).
  static inline double k_wear_trust_harsh = 0.50;
  /// Industrial depth, per unit of population-weighted war damage.
  static inline double k_wear_depth_damage = 0.40;
  /// Industrial depth, per unit of trade cut off and not yet replaced.
  static inline double k_wear_depth_blocked = 0.25;

  // --- Labour (D-048) -------------------------------------------------------
  /// Industry builds faster with idle hands and slower at full employment:
  /// rise rate × (1 − k · output gap), kept within 1 ± k_labour_slack_range.
  static inline double k_labour_slack = 3.0;
  static inline double k_labour_slack_range = 0.25;

  /// A country with fewer soldiers than this share of its people builds up from
  /// here instead, so one with no army (Iceland) can still raise one.
  static inline double k_army_share_min = 0.001;
  /// The military budget a starting army is measured against is at least this.
  static inline double k_army_budget_min = 0.05;
  /// Army built or stood down in a day, as a share of the starting army.
  static inline double k_army_build_rate = 0.005;

  // --- Resource sites (D-048) -----------------------------------------------
  /// The industrial depth target rises by this per unit of a country's best
  /// world share of oil, gas or minerals from its developed sites.
  static inline double k_site_depth = 0.25;
  /// World output of a resource counts as at least this share of what every
  /// deposit would give fully developed, so the first mine on Earth is not a
  /// monopoly.
  static inline double k_site_world_floor = 0.30;
  /// World share at which a supplier becomes indispensable, and below which
  /// it no longer is.
  static inline double k_site_share_up = 0.10;
  static inline double k_site_share_down = 0.06;

  /// Durable institutions: unrest a region bears before it starts toward
  /// rebellion rises by this.
  static inline double k_durable_unrest_tolerance = 0.05;
  /// War's pressure on jobs and streets eases by this per unit of the
  /// stability slider.
  static inline double k_wartime_stability = 0.5;

  // --- Seeding from the statistics pack (P2a) ------------------------------
  /// depth = (manufacturing VA % + share · capital formation %) / divisor.
  static inline double k_seed_capital_formation_share = 0.5;
  static inline double k_seed_depth_divisor = 70.0;
  static inline double k_seed_depth_default = 0.3;
  static inline double k_seed_stock_min = 0.05;
  static inline double k_seed_stock_max = 0.90;
  static constexpr double k_days_per_year = 365.0;
};

/// Saved per-country inertia state (format v51). All zero until a new game
/// seeds it; unseeded countries are left alone.
struct InertiaState {
  bool seeded{false};
  /// Country size in [0, 1] from sourced dollar GDP (saved: the statistics
  /// pack is not reloaded with a save).
  double mass{0.0};
  /// Effort pipelines per engine, and each engine's input at calibration.
  EngineArray effort{};
  EngineArray input_start{};
  /// Persistent national stocks in [0, 1].
  double industrial_depth{0.0};
  double institutional_trust{0.0};
  double doctrine{0.0};
  double war_exhaustion{0.0};
  /// Ratchet tier per Ratchet, and the day it last changed.
  std::array<std::uint8_t, k_ratchet_count> ratchet_tier{};
  std::array<std::uint64_t, k_ratchet_count> ratchet_day{};
  /// National gravity: one-year slow average, and the value at calibration.
  double gravity_slow{0.0};
  double gravity_start{0.0};
  /// Industrial depth, trust and doctrine at calibration (saved from v52):
  /// their output level and targets are measured against these.
  std::array<double, 3> anchor{};
  /// The program sliders at calibration (saved from v54), in StartSlider
  /// order: the demand flows are measured against them.
  std::array<double, 7> start_sliders{};
  /// The real army the game starts from (D-058; optional save keys): soldiers as
  /// a share of the people, below 0 when unknown, and the military budget that
  /// paid for it. The army a budget supports scales from these.
  double army_start{-1.0};
  double army_start_budget{0.0};
  /// Share of the workforce that soldiers beyond that army take out of
  /// civilian work.
  double army_labour{0.0};

  [[nodiscard]] friend bool operator==(const InertiaState&, const InertiaState&) = default;
};

/// The program sliders whose starting values InertiaState keeps.
enum class StartSlider : std::uint8_t {
  Infrastructure = 0,
  Education,
  Healthcare,
  Research,
  Agriculture,
  Energy,
  Materials,
};

/// A crossing of a structural threshold, for the news and the UI (not saved).
struct MilestoneEvent {
  std::uint64_t day{0};
  std::string country;
  Ratchet ratchet{Ratchet::SanctionResistant};
  std::uint8_t tier{0};
  bool up{true};
};

/// "Trusted borrower", "Veteran doctrine" and so on.
[[nodiscard]] std::string_view ratchet_name(Ratchet ratchet) noexcept;

/// What moved a stock (D-048).
enum class StockCause : std::uint8_t {
  Programs = 0,      ///< spending above the start
  Laws,              ///< laws speeding it up
  Overload,          ///< too many programs at once
  Labour,            ///< idle hands, or none to spare
  Sites,             ///< developed oil, gas and minerals
  Veterans,          ///< experienced companies
  Fading,            ///< the spending that built it stopped
  Neglect,           ///< other programs crowd it out
  Unrest,
  WarExhaustion,
  HarshPolicy,
  WarDamage,
  BlockedTrade,
  BrokenLaw,         ///< a law repealed early
  Count
};
inline constexpr std::size_t k_stock_cause_count = static_cast<std::size_t>(StockCause::Count);
using StockCauses = std::array<double, k_stock_cause_count>;

/// Plain words for the screen ("Government programs", "War damage").
[[nodiscard]] std::string_view stock_cause_name(StockCause cause) noexcept;

/// Why the stocks moved on the latest day (ephemeral; rebuilt each day).
struct InertiaExplain {
  double load{0.0};             ///< effort above the start, with friction
  double capacity{0.0};         ///< bandwidth from mass and trust
  double efficiency{1.0};       ///< share of effort that builds (≤ 1)
  EngineArray input{};          ///< engine effort the sliders ask for today
  double depth_target{0.0};
  double trust_target{0.0};
  double doctrine_target{0.0};
  double level_factor{1.0};     ///< potential multiplier from the stocks
  double level_change{0.0};     ///< factor today / factor yesterday − 1
  double site_share{0.0};       ///< best world share of oil, gas or minerals
  /// The day's change of each stock by cause (Engine order).
  std::array<StockCauses, k_engine_count> causes{};
};

/// Ratchet thresholds for one tier: up at `up`, down below `down` (down < up).
struct RatchetBand {
  double up{1.0};
  double down{1.0};
};

/// clamp(log10(gdp_usd / floor) / span, 0, 1); k_mass_default when gdp_usd is
/// not positive.
[[nodiscard]] double mass_from_gdp_usd(double gdp_usd) noexcept;

/// Build lag in days for an engine at a mass: base · (0.5 + 1.5 · mass).
[[nodiscard]] double build_lag_days(Engine engine, double mass) noexcept;

/// effort + (input − effort) · min(1, dt_days / lag_days). Lag <= 0 returns input.
[[nodiscard]] double pipeline_step(double effort, double input, double dt_days,
                                   double lag_days) noexcept;

/// stock + gain · effort · efficiency · (1 − stock) · dt − decay · (stock − floor) · dt,
/// with yearly gain and decay, dt in years, clamped to [0, 1]. Below the floor
/// the stock does not decay.
[[nodiscard]] double stock_step(double stock, double effort, double efficiency, double gain,
                                double decay, double floor, double dt_years) noexcept;

/// Next tier for a value: one tier up when it reaches that tier's `up`, one
/// tier down when it falls below the current tier's `down`; otherwise
/// unchanged. `bands` lists tier 1, 2, ... in order.
[[nodiscard]] std::uint8_t ratchet_step(std::uint8_t tier, double value,
                                        const RatchetBand* bands, std::size_t band_count) noexcept;

/// anchor + slope · (effort − start) above the start and
/// anchor + slope_down · (effort − start) below it, clamped to [floor, 1].
[[nodiscard]] double stock_target(double anchor, double effort, double start, double slope,
                                  double slope_down, double floor) noexcept;

/// Moves `stock` toward `target`: by rate_up · gap · dt when it rises and
/// rate_down · gap · dt when it falls (yearly rates, dt in years), never past
/// the target. Clamped to [0, 1].
[[nodiscard]] double stock_approach(double stock, double target, double rate_up,
                                    double rate_down, double dt_years) noexcept;

/// exp(k_depth · (depth − depth anchor) + k_trust · (trust − trust anchor)),
/// times (1 − army_labour)^(1 − capital share) for the workers a grown army
/// takes. Exactly 1 on the anchors with no extra army.
[[nodiscard]] double inertia_level_factor(const InertiaState& state) noexcept;

/// min(1, capacity / load), 1 when load <= 0. capacity from mass and trust.
[[nodiscard]] double bandwidth_capacity(double mass, double trust) noexcept;
[[nodiscard]] double bandwidth_efficiency(double load, double capacity) noexcept;

} // namespace gsg
