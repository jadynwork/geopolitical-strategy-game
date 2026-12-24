// Page charts: the player's history, trend arrows and the report cards.
// Split out of src/platform/src/blank_main.cpp (fix log item 27). Portable:
// no Win32 or DirectX, so the pages can be built and drawn on Linux.
#pragma once

#include "gsg/draw/image.hpp"
#include "gsg/sim/explain.hpp"
#include "gsg/sim/world_state.hpp"
#include "gsg/ui/line_graph.hpp"
#include "gsg/ui/play_hud.hpp"
#include "gsg/ui/sample_history.hpp"
#include "gsg/ui/ui.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gsg::game {

// History of the player's key figures, one sample per simulated day. It is not
// saved: enter_playing reseeds it on a new game and on load.
constexpr std::size_t k_graph_history_days = 365;

constexpr std::size_t k_graph_treasury = 0;
constexpr std::size_t k_graph_army = 1;
constexpr std::size_t k_graph_unrest = 2;
constexpr std::size_t k_graph_approval = 3;
constexpr std::size_t k_graph_debt = 4;
constexpr std::size_t k_graph_count = 5;

/// One line graph. It is drawn inside the report card that covers the same
/// subject; `panel` is the plot's background and `label` stays empty.
struct MetricGraphUi {
  gsg::ui::SampleHistory history{k_graph_history_days};
  gsg::ui::WidgetId panel = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId label = gsg::ui::k_invalid_id;
  const char* name = "";
  /// Smallest range the full height stands for, so a drift of a point or two
  /// does not look like a collapse. 0 always uses the full height.
  double min_span = 0.0;
};

using PlayerGraphs = std::array<MetricGraphUi, k_graph_count>;

[[nodiscard]] PlayerGraphs make_player_graphs();

// The player's figures that carry a direction arrow (P3a). Not drawn and not
// saved; reset with the graphs.
constexpr std::size_t k_trend_depth = 0;
constexpr std::size_t k_trend_doctrine = 1;
constexpr std::size_t k_trend_trust = 2;
constexpr std::size_t k_trend_treasury = 3;
constexpr std::size_t k_trend_approval = 4;
constexpr std::size_t k_trend_unrest = 5;
constexpr std::size_t k_trend_army = 6;
constexpr std::size_t k_trend_debt = 7;
constexpr std::size_t k_trend_count = 8;

// Days of history before an arrow shows (D-016: no fake day-one figure).
constexpr std::size_t k_trend_days = 30;

/// Direction of one figure over the last k_trend_days days. `None` before then,
/// and while it moved by less than `min_change`.
[[nodiscard]] gsg::ui::Trend stock_trend(std::size_t which, double min_change,
                                         bool up_is_good = true);

/// One sample of each figure for the player's country, once per simulated day.
/// `economy_ran` is false at the start, before any day has settled.
void sample_player_graphs(PlayerGraphs& graphs, const gsg::WorldState& world,
                          bool economy_ran);

/// Starts every graph with the current values, twice, so day one already shows
/// a line (flat until the first day passes) instead of an empty panel.
void reset_player_graphs(PlayerGraphs& graphs, const gsg::WorldState& world);

/// Call after paint_ui so the lines sit on the panel fills.
void draw_player_graphs(gsg::draw::Image& image, const gsg::ui::Ui& ui,
                        const PlayerGraphs& graphs);

// Report cards along the bottom of a page: one figure, its graph when it has a
// history, and what is pushing it up or down (fix log item 13). The causes come
// from gsg::cause_report, which reads the sim's own ephemeral figures, so
// nothing here is saved.
constexpr std::size_t k_cause_rows = 6;

struct CauseUi {
  const char* title = "";
  /// The page that shows this card.
  gsg::ui::PlayTab page = gsg::ui::PlayTab::Policy;
  /// What explains the figure, if the sim breaks it down.
  std::optional<gsg::CauseTopic> topic;
  /// Its history in PlayerGraphs, or -1.
  int graph = -1;
  gsg::ui::WidgetId panel = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId heading = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId value = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId note = gsg::ui::k_invalid_id;
  struct Row {
    gsg::ui::WidgetId name = gsg::ui::k_invalid_id;
    gsg::ui::WidgetId amount = gsg::ui::k_invalid_id;
  };
  std::array<Row, k_cause_rows> rows{};
};

constexpr std::size_t k_report_card_count = gsg::k_cause_topic_count + 2;
using CausePanels = std::array<CauseUi, k_report_card_count>;

[[nodiscard]] CausePanels make_cause_panels(gsg::ui::Ui& ui);

/// Lay the open page's report cards side by side under its other cards, down to
/// the bottom of the window, and hide the rest.
void show_page_charts(gsg::ui::PlayHud& hud, const PlayerGraphs& graphs,
                      CausePanels& causes, int width);

/// Fill every report card from the player's country.
void refresh_cause_panels(CausePanels& causes, gsg::ui::Ui& ui,
                          const gsg::WorldState& world);

/// A cause in words a player knows: "Output gap closing" with a negative amount
/// becomes "Boom cooling off".
[[nodiscard]] std::string plain_cause(const gsg::CauseTerm& term);

} // namespace gsg::game
