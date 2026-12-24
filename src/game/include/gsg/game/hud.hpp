// Play HUD basics: number formats, place names, the top bar and the milestone
// tag.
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

/// Shown for a figure the game has no data for.
constexpr const char* k_no_data = "-";

[[nodiscard]] std::string display_or_id(const std::string& name,
                                        const std::string& id);

[[nodiscard]] std::string country_status_text(
    const gsg::borders::LookupResult& place);

void set_button_text(gsg::ui::Ui& ui, gsg::ui::WidgetId id, const char* text);

  // A tiny negative rounds to "-0.0"; show it as zero.
[[nodiscard]] std::string format_fixed(double v, int decimals);

// A 0-to-1 share (unrest, approval, a slider level) as a whole percentage.
[[nodiscard]] std::string format_percent(double share);

// Population in a short form, so a large count does not run into the next
// column: 1.46B, 42.6M, 384K, or the whole number below a thousand.
[[nodiscard]] std::string format_people(double n);
/// An army in soldiers ("1.4M") from its strength in points of 10,000.
[[nodiscard]] std::string format_soldiers(double strength);

/// Money from millions of dollars, three figures at most: "$4.2T", "$180B",
/// "-$62M".
[[nodiscard]] std::string format_money(double musd);

/// Whole dollars with separators: "$85,373".
[[nodiscard]] std::string format_dollars(double usd);

/// Money from millions with its sign always shown: "+$43M".
[[nodiscard]] std::string format_money_change(double musd);

/// `units` of a country's treasury in millions of dollars, the scale the war
/// room prices units in, so money reads the same on every screen.
[[nodiscard]] double treasury_musd(const gsg::WorldState& world,
                                   const gsg::CountryState& country, double units);

/// The same for the cash a treasury holds. The army's pay can take it a little
/// below zero until the state borrows the next morning. No cash is $0 then, and
/// the loan shows in the debt.
[[nodiscard]] double cash_musd(const gsg::WorldState& world, const gsg::CountryState& country,
                               double units);

/// "1 May 2026".
/// What the next change of government depends on, for any country: "Election in
/// 5 months", "Coup risk: the army may seize power". Empty when there is nothing to say.
struct PoliticsLine {
  std::string text;
  gsg::ui::TextStyle tone = gsg::ui::TextStyle::Body;
};
[[nodiscard]] PoliticsLine politics_line(const gsg::WorldState& world, const gsg::CountryState& c);

[[nodiscard]] std::string format_date(const gsg::CalendarDate& date);

/// Mean unrest over the regions a country owns, 0 to 1.
[[nodiscard]] double mean_unrest(const gsg::WorldState& world, std::string_view country);

/// Tone of a figure where high is bad (unrest, exhaustion) or low is bad
/// (approval, readiness): plain until `warn`, amber, then red from `bad`.
[[nodiscard]] gsg::ui::TextStyle tone_high_bad(double v, double warn, double bad) noexcept;
[[nodiscard]] gsg::ui::TextStyle tone_low_bad(double v, double warn, double bad) noexcept;

void mark_speed_buttons(gsg::ui::PlayHud& hud, std::uint32_t speed);

/// H shows the legend. It stays hidden otherwise: diplomacy already reaches
/// the bottom of the left column, so there is no chrome that is neither a
/// panel nor the globe.
void layout_playing_legend(gsg::ui::PlayHud& hud, gsg::ui::ControlsLegend& legend,
                           int width, int height);

/// Date, speed, and the player's treasury, approval, unrest and army with the
/// direction each has moved over the last month.
void refresh_top_bar(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                     const gsg::ui::SimTimeController& sim_time);

// World state has no flag color. A stable palette entry keeps the swatch
// distinct per country without inventing a stored field.
[[nodiscard]] std::array<std::uint8_t, 3> country_swatch_rgb(
    std::string_view iso);

/// Colour a swatch for a country: green for the player's own, as on the globe.
void set_country_swatch(gsg::ui::PlayHud& hud, gsg::ui::WidgetId swatch,
                        const gsg::WorldState& world, std::string_view iso);

[[nodiscard]] const gsg::data::Country* find_data_country(
    const gsg::data::WorldData& data, std::string_view iso_or_id) noexcept;

[[nodiscard]] const char* government_text(gsg::data::GovernmentType type) noexcept;

// Sourced figures per country for one indicator, from
// data/world/statistics/indicators.csv (PR #16 pack), keyed by ISO3. Optional
// at runtime: a missing or malformed file leaves the tags off rather than
// stopping the game.
using StatIndex = std::unordered_map<std::string, gsg::data::StatRow>;

[[nodiscard]] StatIndex load_stat_index(const std::string& world_dir, const std::string& indicator);

/// National strengths, in the order of gsg::Engine.
/// The milestone a country holds on one of them, the highest first, or "".
[[nodiscard]] std::string engine_milestone(const gsg::CountryState& c, int engine);

struct NextMilestone {
  const char* name = "";
  double at = -1.0;  ///< level that reaches it, below 0 when all are held
};
[[nodiscard]] NextMilestone next_milestone(const gsg::CountryState& c, int engine);

/// Meter for a national strength: its level, where today's policy is taking it
/// (the paler part of the bar), the next milestone (the tick), and the
/// milestone held. The arrow needs the player's own history.
[[nodiscard]] gsg::ui::MeterView engine_meter(const gsg::WorldState& world,
                                              const gsg::CountryState& c, int engine);

/// The tag right of the tabs: a threat of war, else hired troops that went
/// home, else the newest milestone of the last 30 days, the player's own first
/// (P3b).
void refresh_milestone_notice(gsg::ui::PlayHud& hud, const gsg::WorldState& world);

} // namespace gsg::game
