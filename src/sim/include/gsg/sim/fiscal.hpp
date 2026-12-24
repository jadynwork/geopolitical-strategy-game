#pragma once

// What people and lenders remember about the player's budget (D-073).
//
// A budget slider used to act in full the day it moved, and nobody recalled
// where it had been, so a few lean years followed by high taxes and heavy
// spending cost nothing. The country the player runs now keeps a memory:
//
//   used to      tax and services people are used to. It follows the sliders
//                over years; cuts below it and taxes above it anger people.
//   running      how much of each program works today. Building one up takes
//                months, cutting it is immediate.
//   collected    the tax rate the collectors have caught up with.
//   cost_base    the budget's price scale before lenders forced cuts.
//   development  roads and research when the budget was calibrated. Both raise
//                GDP, and tax is a share of GDP, so they must not raise the
//                tax take a second time.
//
// AI governments keep to a narrow band of sliders and stay on the calibrated
// rules, so the memory is only active for the player's country.

#include <array>
#include <cstddef>
#include <cstdint>

namespace gsg {

struct CountryState;

enum class Service : std::uint8_t {
  PublicSpending = 0,
  Infrastructure,
  Education,
  Healthcare,
  Research,
  Agriculture,
  Energy,
  Materials,
  Welfare,
  Stability,
  Policing,
  AntiCorruption,
  Count
};
inline constexpr std::size_t k_service_count = static_cast<std::size_t>(Service::Count);
using ServiceArray = std::array<double, k_service_count>;

/// MODEL PARAMETERS (game balance), not statistics.
struct FiscalParams {
  // How fast people get used to a change, as a time constant in years. Better
  // is taken for granted sooner than worse.
  static inline double k_years_accept_tax_rise = 3.0;
  static inline double k_years_accept_tax_cut = 0.75;
  static inline double k_years_accept_better = 1.0;
  static inline double k_years_accept_worse = 4.0;
  /// Weight of general public spending in the services people feel; the rest
  /// is the mean of infrastructure, education, healthcare and welfare.
  static inline double k_services_spending_weight = 0.7;

  /// Daily unrest per point of tax above, or services below, what people are
  /// used to.
  static inline double k_unrest_tax_rise = 0.004;
  static inline double k_unrest_service_cut = 0.006;
  /// Approval lost per point of the same, and gained per point of services
  /// above it.
  static inline double k_approval_tax_rise = 0.5;
  static inline double k_approval_service_cut = 0.6;
  static inline double k_approval_better = 0.15;
  /// Approval lost per point of tax above the default, however long it lasts.
  static inline double k_approval_tax_burden = 0.10;

  /// Points of slider a program can grow by in a year, and the tax rate by
  /// which collection can rise.
  static inline double k_build_per_year = 0.5;
  static inline double k_collect_per_year = 0.25;
  /// Yearly inflation per point of spending that runs ahead of what is built.
  static inline double k_rush_inflation = 0.10;

  /// Share of revenue lost to avoidance per point of tax above the default.
  static inline double k_tax_leak = 0.8;
  /// Share of private investment lost per point of tax above the default.
  static inline double k_tax_flight = 0.8;

  // Lenders. Past the limit they force cuts each settlement; back under it
  // the cut services return.
  static inline double k_lender_start_factor = 1.10; ///< times starting debt/GDP
  static inline double k_lender_min_ratio = 0.60;    ///< and never below this
  static inline double k_lender_fiscal_rule = 0.15;  ///< extra room, Fiscal Rule law
  static inline double k_lender_response = 1.0;
  static inline double k_lender_step = 0.05;
  static inline double k_lender_floor = 0.60; ///< share of the budget left at worst
  static inline double k_lender_recover = 0.03;
};

/// Saved per country while active (optional save key).
struct FiscalMemory {
  bool active{false};
  double tax{0.0};
  double collected{0.0};
  /// macro.cost_scale before any forced cut; 0 until the budget calibrates.
  double cost_base{0.0};
  /// Output per unit of production at calibration; 0 until then.
  double development{0.0};
  ServiceArray used_to{};
  ServiceArray running{};

  [[nodiscard]] friend bool operator==(const FiscalMemory&, const FiscalMemory&) = default;
};

/// Today's slider of a program, in [0, 1].
[[nodiscard]] double service_slider(const CountryState& country, Service service) noexcept;
/// The part of the slider that works today: what has been built, less what
/// lenders forced the budget to drop. The slider itself without a memory.
[[nodiscard]] double service_running(const CountryState& country, Service service) noexcept;
/// Share of the budget lenders still allow, 1 without forced cuts.
[[nodiscard]] double lender_share(const CountryState& country) noexcept;
/// Debt / GDP past which lenders force cuts on the player's country.
[[nodiscard]] double lender_limit(const CountryState& country) noexcept;
/// Services people feel today, and what they are used to, in [0, 1].
[[nodiscard]] double services_felt(const CountryState& country) noexcept;
[[nodiscard]] double services_used_to(const CountryState& country) noexcept;
/// Points of tax above, and of services below, what people are used to.
[[nodiscard]] double tax_shock(const CountryState& country) noexcept;
[[nodiscard]] double service_cut(const CountryState& country) noexcept;
/// Mean points of slider being paid for but not built yet.
[[nodiscard]] double spending_rush(const CountryState& country) noexcept;
/// The tax rate revenue is worth today, after collection and avoidance.
[[nodiscard]] double effective_tax_rate(const CountryState& country) noexcept;
/// Tax points above the default, 0 without a memory.
[[nodiscard]] double tax_burden(const CountryState& country) noexcept;

/// Starts the memory from the country's sliders as they stand.
void start_fiscal_memory(CountryState& country) noexcept;
/// One day of building, collecting and getting used to things.
void advance_fiscal_memory(CountryState& country) noexcept;
/// A government voted out takes its unpopular budget with it: tax falls to
/// what people are used to, and cut services are restored. Returns whether
/// anything changed.
bool undo_unpopular_budget(CountryState& country) noexcept;

} // namespace gsg
