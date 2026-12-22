// Page charts: the player graphs, stock trends and the "why" cause panels.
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
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gsg::game {

// Player-country graphs under the top bar on the right, stacked downward. The
// histories are not saved: enter_playing reseeds them on new game and on load.
constexpr std::size_t k_graph_history_days = 365;

constexpr int k_graph_margin = 12;

constexpr int k_graph_h = 120;

constexpr int k_chart_gap = 8;

constexpr std::size_t k_graph_treasury = 0;

constexpr std::size_t k_graph_doctrine = 1;

constexpr std::size_t k_graph_budget = 2;

constexpr std::size_t k_graph_approval = 3;

constexpr std::size_t k_graph_count = 4;

struct MetricGraphUi {
  gsg::ui::SampleHistory history{k_graph_history_days};
  gsg::ui::WidgetId panel = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId label = gsg::ui::k_invalid_id;
  const char* name = "";
  int decimals = 1;
  /// The page whose submenu shows this chart.
  gsg::ui::PlayTab page = gsg::ui::PlayTab::Globe;
};

using PlayerGraphs = std::array<MetricGraphUi, k_graph_count>;

  // P3c: the Military page plots doctrine, its engine, not population.
[[nodiscard]] PlayerGraphs make_player_graphs();

[[nodiscard]] gsg::ui::Rect graph_plot_rect(gsg::ui::Rect box);

// The player's three stocks, once per simulated day, for the velocity in the
// Policy page's section headings (P3a). Not drawn and not saved; reset with
// the graphs.
struct StockTrends {
  std::array<gsg::ui::SampleHistory, 3> stocks{gsg::ui::SampleHistory{k_graph_history_days},
                                               gsg::ui::SampleHistory{k_graph_history_days},
                                               gsg::ui::SampleHistory{k_graph_history_days}};
};

StockTrends& stock_trends();

// Days of history before a velocity shows (D-016: no fake day-one figure).
constexpr std::size_t k_trend_days = 30;

void sample_stock_trends(const gsg::WorldState& world);

// "+0.06/yr" from the last k_trend_days days, or "-" before then.
[[nodiscard]] std::string stock_velocity(const gsg::ui::SampleHistory& h);

// One sample of each metric for the player country, once per simulated day.
// `economy_ran` is false at the start, before any day has settled: the period
// flows are then unset, and a sample would plot a fake zero.
void sample_player_graphs(PlayerGraphs& graphs, const gsg::WorldState& world,
                          bool economy_ran);

// Starts every graph with the current values, twice, so day one already shows
// a line (flat until the first day passes) instead of an empty panel.
  // The economy has not run yet, so the budget graph stays empty until day one.
void reset_player_graphs(PlayerGraphs& graphs, const gsg::WorldState& world);

// Lay one chart in `box` and set its caption.
    // No sample yet: say why the panel is empty instead of leaving it blank.
void place_graph(const MetricGraphUi& graph, gsg::ui::Ui& ui,
                 gsg::ui::Rect box);

// Call after paint_ui so the lines sit on the panel fills.
      // One sample has no line yet, so mark it with a dot.
void draw_player_graphs(gsg::draw::Image& image, const gsg::ui::Ui& ui,
                        const PlayerGraphs& graphs);

// "Why did this move" panels (fix log item 13): treasury, GDP, inflation and
// the interest rate on the Policy page, trade and the exchange rate on the
// Trade page, unrest on the Military page. The terms come from
// gsg::cause_report, which reads the sim's own ephemeral cause figures, so
// nothing here is saved.
constexpr int k_cause_rows = 6;

constexpr int k_cause_row_h = 18;

constexpr int k_cause_h = 34 + k_cause_rows * k_cause_row_h;

/// Most "why" panels side by side in one row.
constexpr int k_cause_columns = 4;

struct CauseUi {
  gsg::ui::WidgetId panel = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId heading = gsg::ui::k_invalid_id;
  std::array<gsg::ui::WidgetId, k_cause_rows> rows{};
  gsg::CauseTopic topic = gsg::CauseTopic::Treasury;
  /// The page whose submenu shows this panel.
  gsg::ui::PlayTab page = gsg::ui::PlayTab::Globe;
};

using CausePanels = std::array<CauseUi, gsg::k_cause_topic_count>;

[[nodiscard]] gsg::ui::PlayTab cause_page(gsg::CauseTopic topic);

[[nodiscard]] CausePanels make_cause_panels(gsg::ui::Ui& ui);

void place_cause_panel(CauseUi& cause, gsg::ui::Ui& ui, gsg::ui::Rect box);

// Charts live in the submenu of the page they belong to, in a row under that
// page's cards, and the page's "why" panels sit side by side under them.
// Other pages hide them, and the globe page shows none.
void show_page_charts(gsg::ui::PlayHud& hud, const PlayerGraphs& graphs,
                      CausePanels& causes, int width);

void refresh_cause_panels(CausePanels& causes, gsg::ui::Ui& ui,
                          const gsg::WorldState& world);

} // namespace gsg::game
