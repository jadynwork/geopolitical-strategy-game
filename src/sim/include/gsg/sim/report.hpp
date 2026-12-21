#pragma once

#include "gsg/sim/calendar.hpp"
#include "gsg/sim/world_state.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

/// One bilateral partner highlighted in `--report` (hostile or friendly band).
struct RelationReportEntry {
  std::string id;
  std::string iso2;
  double relation{0.0};
};

/// Snapshot of one country for headless inspection (`--report ISO`).
struct CountryReport {
  std::string id;
  std::string iso2;
  std::string name;
  CalendarDate date{};
  double treasury{0.0};
  double debt{0.0};
  double debt_interest{0.0}; // interest charged on the last economy day (0 if debt was 0)
  /// Collected tax by base for the last economy day (before the inflation haircut).
  double income_tax{0.0};
  double production_tax{0.0};
  double consumption_tax{0.0};
  /// Cash revenue − costs − interest charged on the last economy day.
  double budget_balance{0.0};
  double trade_balance{0.0}; // net cash from last international trade day (exports − imports)
  double food_exported{0.0};
  double food_imported{0.0};
  double energy_exported{0.0};
  double energy_imported{0.0};
  double materials_exported{0.0};
  double materials_imported{0.0};
  /// Sector-and-stock goods trade in output units (not the bilateral cash above).
  double goods_exports{0.0};
  double goods_imports{0.0};
  double net_exports{0.0}; // goods_exports − goods_imports
  double aid_sent{0.0};
  double aid_received{0.0};
  /// Partners with relation <= hostile threshold (deterministic country order).
  std::vector<RelationReportEntry> hostile_partners;
  /// Partners with relation >= friendly threshold (deterministic country order).
  std::vector<RelationReportEntry> friendly_partners;
  /// Allied country ids (deterministic country order).
  std::vector<std::string> allies;
  /// Countries this country is sanctioning (deterministic country order).
  std::vector<std::string> sanctioning;
  /// Countries sanctioning this country (deterministic country order).
  std::vector<std::string> sanctioned_by;
  /// Countries this country is at war with (deterministic country order).
  std::vector<std::string> wars;
  double gdp{0.0};          // sum of owned regional gdp
  double agriculture_output{0.0}; // sum of owned regional agriculture output
  double industry_output{0.0};    // sum of owned regional industry output
  double services_output{0.0};    // sum of owned regional services output
  double population{0.0};   // sum of owned regional population
  double food{0.0};         // sum of owned regional food
  double energy{0.0};       // sum of owned regional energy
  double materials{0.0};    // sum of owned regional materials
  double unrest{0.0};       // mean unrest over owned regions (0 if none)
  std::size_t rebelling_regions{0};
  double rebelling_gdp_lost{0.0}; // GDP rebelling owned regions would have contributed that day
  /// Owned regions in each unrest stage, indexed by UnrestStage (calm first).
  std::array<std::size_t, 6> regions_by_stage{};
  /// Highest unrest stage among owned regions (Calm if none).
  UnrestStage worst_stage{UnrestStage::Calm};
  /// Latest day's unrest change by cause, averaged over owned regions (the
  /// same average as `unrest`). Sums to the day's change in that average.
  UnrestCauses unrest_causes{};
  /// Parent id if this country is a breakaway; empty otherwise.
  std::string seceded_from;
  /// Country ids that list this country as seceded_from (deterministic order).
  std::vector<std::string> breakaway_countries;
  double unemployment{0.0}; // mean unemployment over owned regions (0 if none)
  double education{0.0};    // mean education over owned regions (0 if none)
  double healthcare{0.0};   // mean healthcare over owned regions (0 if none)
  double approval{0.0};
  double corruption{0.0};
  // Macro core (economy stage 1; see macro.hpp)
  double inflation{0.0};
  double interest_rate{0.0};
  double policy_rate{0.0};
  double expected_inflation{0.0};
  double output_gap{0.0};
  double potential_output{0.0};
  double natural_unemployment{0.0};
  double capital{0.0};
  // External sector (economy stage 5; see external.hpp). All 0 and
  // trade_active false when the statistics pack has no trade data.
  bool trade_active{false};
  double real_exchange_rate{0.0};  ///< 1 at start; above 1 is a depreciation
  double exchange_rate{0.0};       ///< local currency per US dollar; 0 if unknown
  double exports_share{0.0};       ///< of potential output
  double imports_share{0.0};
  double current_account_share{0.0};
  double reserve_months{0.0};      ///< months of imports; 0 if unknown
  // Sector accounts and supply chains (stage 6a; see industry.hpp). Shares
  // are all 0 when the statistics pack lacks value-added data.
  double agriculture_share{0.0};
  double extraction_share{0.0};
  double manufacturing_share{0.0};
  double other_industry_share{0.0};
  double services_share{0.0};
  double supply_factor{1.0};       ///< 1 = no imported inputs missing
  double trade_blocked_share{0.0}; ///< share of world trade blocked (GDP-weighted)
  /// Inertia state (docs/INERTIA_ARCHITECTURE.md): mass, stocks, today's
  /// engine inputs against their calibrated start, and the output level factor.
  InertiaState inertia{};
  InertiaExplain inertia_explain{};
  double military{0.0};  // military_spending
  double army_strength{0.0};
  double army_tied_down{0.0}; // army reduced by rebelling regions on the last rebellion day
  double readiness{0.0};
  /// Upkeep the current army would charge today (GDP scale included).
  double army_upkeep{0.0};
  double deterrence{0.0};
  double power_projection{0.0};
  double stability_spending{0.0};

  // Current spending / decision levels
  double spending_level{0.0};
  double tax_rate{0.0};
  double debt_repayment{0.0};
  double infrastructure_investment{0.0};
  double education_investment{0.0};
  double healthcare_investment{0.0};
  double anti_corruption_spending{0.0};
  double policing_spending{0.0};
  double welfare_spending{0.0};
  double research_spending{0.0};
  double agriculture_spending{0.0};
  double energy_spending{0.0};
  double materials_spending{0.0};
};

/// Find a country by `id` or `iso2` (case-insensitive). Returns nullptr if unknown.
[[nodiscard]] const CountryState* find_country_iso(const WorldState& world,
                                                   std::string_view iso) noexcept;

/// Build a report for `iso` on `date`. Returns nullopt if ISO is unknown.
[[nodiscard]] std::optional<CountryReport>
make_country_report(const WorldState& world, CalendarDate date, std::string_view iso);

/// Format a country report for stdout (includes required field names).
[[nodiscard]] std::string format_country_report(const CountryReport& report);

/// Compact read-only summary for menus / in-game view (existing sim values only).
struct CountrySummary {
  std::string id;
  std::string iso2;
  std::string name;
  CalendarDate date{};
  double treasury{0.0};
  double debt{0.0};
  double gdp{0.0};
  double unrest{0.0}; // mean unrest over owned regions
  std::size_t rebelling_regions{0};
  UnrestStage worst_stage{UnrestStage::Calm};
  std::vector<std::string> allies;
  std::vector<std::string> wars;
  std::vector<std::string> sanctioning;
  std::vector<std::string> sanctioned_by;
};

/// Build a summary for `iso` on `date`. Returns nullopt if ISO is unknown.
[[nodiscard]] std::optional<CountrySummary>
make_country_summary(const WorldState& world, CalendarDate date, std::string_view iso);

/// Format a country summary for stdout / UI binding.
[[nodiscard]] std::string format_country_summary(const CountrySummary& summary);

/// One signed contribution for the current period. Positive increases the stock.
struct ContributionLine {
  std::string key;
  double amount{0.0};
};

/// Why treasury, debt, or GDP changed in the current period. Empty line lists
/// mean that stock had no recorded flow. Not saved.
struct PeriodContributions {
  std::string id;
  std::vector<ContributionLine> treasury;
  std::vector<ContributionLine> debt;
  std::vector<ContributionLine> gdp;
  /// Terms of today's inflation target (Phillips curve), yearly rate.
  std::vector<ContributionLine> inflation_target;
  /// Terms of today's interest-rate target (Taylor rule + risk premium).
  std::vector<ContributionLine> interest_target;
};

/// Read-only period contributions for `iso` (`id` or `iso2`). nullopt if unknown.
[[nodiscard]] std::optional<PeriodContributions>
make_period_contributions(const WorldState& world, std::string_view iso);

/// Read-only view of one country's inertia state for the UI (the view-model
/// boundary in docs/INERTIA_ARCHITECTURE.md section 3). UI code binds to this
/// struct, never to CountryState directly. Not saved.
struct InertiaSnapshot {
  std::string id;
  std::string iso2;
  bool seeded{false};
  double mass{0.0};
  /// Effort pipelines and engine indices (mean of each engine's stocks), in
  /// Engine order.
  EngineArray effort{};
  EngineArray engine_index{};
  double industrial_depth{0.0};
  /// Knowledge is research_level, capped at 1 for display.
  double knowledge{0.0};
  double institutional_trust{0.0};
  double doctrine{0.0};
  double war_exhaustion{0.0};
  std::array<std::uint8_t, k_ratchet_count> ratchet_tier{};
  double political_capital{0.0};
  std::uint32_t law_cooldown_days{0};
  std::vector<std::string> laws;
};

/// Inertia view for `iso` (`id` or `iso2`). nullopt if unknown.
[[nodiscard]] std::optional<InertiaSnapshot>
make_inertia_snapshot(const WorldState& world, std::string_view iso);

} // namespace gsg
