// Play HUD basics: number formats, place names, the top bar, the Overview
// page and the selected place.
// Split out of src/platform/src/blank_main.cpp (fix log item 27). Portable:
// no Win32 or DirectX, so the pages can be built and drawn on Linux.
#pragma once

#include "gsg/borders/lookup.hpp"
#include "gsg/data/loader.hpp"
#include "gsg/data/statistics.hpp"
#include "gsg/globe/pick.hpp"
#include "gsg/sim/world_state.hpp"
#include "gsg/ui/controls_legend.hpp"
#include "gsg/ui/play_hud.hpp"
#include "gsg/ui/sim_time.hpp"
#include "gsg/ui/ui.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gsg::game {

struct PlaceSelection {
  gsg::globe::GlobeHit hit{};
  gsg::borders::LookupResult place{};
};

/// Empty status-panel placeholder. Font is printable ASCII only (no em dash).
constexpr const char* k_empty_place = "-";

[[nodiscard]] std::string display_or_id(const std::string& name,
                                        const std::string& id);

[[nodiscard]] std::string country_status_text(
    const gsg::borders::LookupResult& place);

[[nodiscard]] std::string region_status_text(
    const gsg::borders::LookupResult& place, const gsg::WorldState& world);

void set_button_text(gsg::ui::Ui& ui, gsg::ui::WidgetId id, const char* text);

  // A tiny negative rounds to "-0.0"; show it as zero.
[[nodiscard]] std::string format_fixed(double v, int decimals);

// A 0-to-1 share (unrest, approval, a slider level) as a whole percentage.
[[nodiscard]] std::string format_percent(double share);

// Population in a short form, so a large count does not run into the next
// column: 1.46 bn, 42.6 m, 384 k, or the whole number below a thousand.
[[nodiscard]] std::string format_people(double n);

void mark_speed_buttons(gsg::ui::PlayHud& hud, std::uint32_t speed);

/// H shows the legend. It stays hidden otherwise: diplomacy already reaches
/// the bottom of the left column, so there is no chrome that is neither a
/// panel nor the globe.
void layout_playing_legend(gsg::ui::PlayHud& hud, gsg::ui::ControlsLegend& legend,
                           int width, int height);

void refresh_top_bar(gsg::ui::PlayHud& hud,
                     const gsg::ui::SimTimeController& sim_time, bool show_adm1,
                     const char* frame_text);

  // Value column is shared; keep a figure from running across the panel.
  // Count code points, not bytes, so a name is never cut inside a UTF-8
  // sequence ("Lourenço" must not end in half of "ç").
void set_overview_value(gsg::ui::PlayHud& hud, gsg::ui::WidgetId id,
                       const std::string& value);

// World state has no flag color. A stable palette entry keeps the swatch
// distinct per country without inventing a stored field.
[[nodiscard]] std::array<std::uint8_t, 3> country_swatch_rgb(
    std::string_view iso);

void set_swatch(gsg::ui::PlayHud& hud, std::string_view iso);

[[nodiscard]] const gsg::data::Country* find_data_country(
    const gsg::data::WorldData& data, std::string_view iso_or_id) noexcept;

[[nodiscard]] const char* government_text(gsg::data::GovernmentType type) noexcept;

void set_overview_politics(gsg::ui::PlayHud& hud, const gsg::data::Country* facts);

// Sourced figures per country for one indicator, from
// data/world/statistics/indicators.csv (PR #16 pack), keyed by ISO3. Optional
// at runtime: a missing or malformed file leaves the tags off rather than
// stopping the game.
using StatIndex = std::unordered_map<std::string, gsg::data::StatRow>;

[[nodiscard]] StatIndex load_stat_index(const std::string& world_dir, const std::string& indicator);

// Debt row value: the game's own debt, then the sourced reference value. The
// year and source are not shown here, so the value fits its column.
  // Four digits and up drop the decimal, so the figure stays in its column.
[[nodiscard]] std::string debt_value_text(double sim_debt,
                                          const StatIndex& index,
                                          const std::string& iso3);

// GDP per person in current US dollars, from the PR 16 pack, with its year. The
// game's own GDP is an index in game units, not money, so dividing it
// by population gives a number that means nothing. Without a sourced row the
// line says unavailable.
  // Value and year only, like the Debt row, so the text fits its column. The
  // tag is added only for an estimate, since a sourced value needs no mark.
[[nodiscard]] std::string gdp_per_person_text(const StatIndex& index,
                                              const std::string& iso3);

void clear_overview(gsg::ui::PlayHud& hud);

// The held milestone of each engine, shortest name first in importance.
[[nodiscard]] std::string engine_milestone(const gsg::CountryState& c, int engine);

// Economy, legitimacy and military lines on the country card (P3b): level,
// velocity (the player's only: other countries keep no history) and the
// milestone held. Trust takes the old Stability row.
  // stock_trends() keeps depth, doctrine, trust in that order.
void refresh_overview_engines(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                              const gsg::CountryState& c);

// The newest milestone of the last 30 days at the tab bar's right, the
// player's own first (P3b).
void refresh_milestone_notice(gsg::ui::PlayHud& hud, const gsg::WorldState& world);

// Inspector values sit in their own label beside the key label.
void set_insp_value(gsg::ui::Ui& ui, gsg::ui::WidgetId id,
                    const std::string& value);

} // namespace gsg::game
