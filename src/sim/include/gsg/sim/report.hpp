#pragma once

#include "gsg/sim/calendar.hpp"
#include "gsg/sim/world_state.hpp"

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
  double trade_balance{0.0}; // net cash from last international trade day (exports − imports)
  double food_exported{0.0};
  double food_imported{0.0};
  double energy_exported{0.0};
  double energy_imported{0.0};
  double materials_exported{0.0};
  double materials_imported{0.0};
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
  double population{0.0};   // sum of owned regional population
  double food{0.0};         // sum of owned regional food
  double energy{0.0};       // sum of owned regional energy
  double materials{0.0};    // sum of owned regional materials
  double unrest{0.0};       // mean unrest over owned regions (0 if none)
  std::size_t rebelling_regions{0};
  double rebelling_gdp_lost{0.0}; // GDP rebelling owned regions would have contributed that day
  /// Parent id if this country is a breakaway; empty otherwise.
  std::string seceded_from;
  /// Country ids that list this country as seceded_from (deterministic order).
  std::vector<std::string> breakaway_countries;
  double unemployment{0.0}; // mean unemployment over owned regions (0 if none)
  double education{0.0};    // mean education over owned regions (0 if none)
  double healthcare{0.0};   // mean healthcare over owned regions (0 if none)
  double approval{0.0};
  double corruption{0.0};
  double military{0.0};  // military_spending
  double army_strength{0.0};
  double army_tied_down{0.0}; // army reduced by rebelling regions on the last rebellion day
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
  double tax_rate{0.0};
  double stability_spending{0.0};
  double education_investment{0.0};
  double healthcare_investment{0.0};
  /// Non-default outgoing directed stances as "target_id:value" (compact).
  std::vector<std::string> stances;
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

/// Compact player-facing domestic budget readout: current spend levels plus
/// PLACEHOLDER daily effects from the last economy day (ephemeral; not saved).
struct PlayerBudgetReadout {
  std::string id;
  std::string iso2;
  std::string name;
  CalendarDate date{};
  double tax_rate{0.0};
  double stability_spending{0.0};
  double education_investment{0.0};
  double healthcare_investment{0.0};
  double agriculture_spending{0.0};
  double energy_spending{0.0};
  double materials_spending{0.0};
  double research_spending{0.0};
  double military_spending{0.0};
  double food_delta{0.0};            // PLACEHOLDER agri food gain (owned sum)
  double energy_delta{0.0};          // PLACEHOLDER energy stock gain (owned sum)
  double materials_delta{0.0};       // PLACEHOLDER materials stock gain (owned sum)
  double research_level_delta{0.0};  // PLACEHOLDER research_level change
  double army_strength_delta{0.0};   // PLACEHOLDER army_strength change
  double budget_treasury_cost{0.0};  // PLACEHOLDER sum of five spend costs
};

/// Build a budget readout for `iso` on `date`. Returns nullopt if unknown.
[[nodiscard]] std::optional<PlayerBudgetReadout>
make_player_budget_readout(const WorldState& world, CalendarDate date,
                           std::string_view iso);

/// Format a budget readout for stdout / UI binding (PLACEHOLDER labels).
[[nodiscard]] std::string format_player_budget_readout(const PlayerBudgetReadout& readout);

/// Compact read-only snapshot for an in-game decisions panel (player country only).
struct PlayerDecisionState {
  std::string id;
  std::string iso2;
  std::string name;
  CalendarDate date{};
  double agriculture_spending{0.0};
  double energy_spending{0.0};
  double materials_spending{0.0};
  double research_spending{0.0};
  double military_spending{0.0};
  double tax_rate{0.0};
  double stability_spending{0.0};
  double education_investment{0.0};
  double healthcare_investment{0.0};
  double treasury{0.0};
  double debt{0.0};
  double gdp{0.0};   // sum of owned regional gdp
  double unrest{0.0}; // mean unrest over owned regions
  /// Non-default outgoing directed stances as "target_id:value" (compact).
  std::vector<std::string> stances;
};

/// Build a decisions-panel snapshot for the player country on `date`.
/// Returns nullopt when no player country is set or the player id is unknown.
[[nodiscard]] std::optional<PlayerDecisionState>
make_player_decision_state(const WorldState& world, CalendarDate date);

} // namespace gsg
