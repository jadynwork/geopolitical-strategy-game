#include "gsg/game/charts.hpp"

#include "gsg/game/play_pages.hpp"
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/laws.hpp"
#include "gsg/sim/macro.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/text/utf8.hpp"
#include "gsg/ui/cause_list.hpp"
#include "gsg/ui/stat_label.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <numeric>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg::game {

[[nodiscard]] PlayerGraphs make_player_graphs() {
  PlayerGraphs graphs;
  graphs[k_graph_treasury] = {.name = "Treasury", .decimals = 1,
                              .page = gsg::ui::PlayTab::Policy};
  // P3c: the Military page plots doctrine, its engine, not population.
  graphs[k_graph_doctrine] = {.name = "Doctrine", .decimals = 3,
                                .page = gsg::ui::PlayTab::Military};
  graphs[k_graph_budget] = {.name = "Budget balance / yr", .decimals = 1,
                            .page = gsg::ui::PlayTab::Policy};
  graphs[k_graph_approval] = {.name = "Approval", .decimals = 3,
                              .page = gsg::ui::PlayTab::Policy};
  return graphs;
}

[[nodiscard]] gsg::ui::Rect graph_plot_rect(gsg::ui::Rect box) {
  return {box.x + 8, box.y + 24, box.width - 16, box.height - 32};
}

StockTrends& stock_trends() {
  static StockTrends trends;
  return trends;
}

void sample_stock_trends(const gsg::WorldState& world) {
  const auto* player = world.find_country(world.player_country());
  if (!player || !player->inertia.seeded) {
    return;
  }
  auto& t = stock_trends().stocks;
  t[0].push(player->inertia.industrial_depth);
  t[1].push(player->inertia.doctrine);
  t[2].push(player->inertia.institutional_trust);
}

// "+0.06/yr" from the last k_trend_days days, or "-" before then.
[[nodiscard]] std::string stock_velocity(const gsg::ui::SampleHistory& h) {
  if (h.size() <= k_trend_days) {
    return "-";
  }
  const double now = h.at(h.size() - 1).value_or(0.0);
  const double then = h.at(h.size() - 1 - k_trend_days).value_or(now);
  char buf[24];
  std::snprintf(buf, sizeof(buf), "%+.1f pts/yr",
                (now - then) * 100.0 * 365.0 / static_cast<double>(k_trend_days));
  return buf;
}

// One sample of each metric for the player country, once per simulated day.
// `economy_ran` is false at the start, before any day has settled: the period
// flows are then unset, and a sample would plot a fake zero.
void sample_player_graphs(PlayerGraphs& graphs, const gsg::WorldState& world,
                          bool economy_ran) {
  const auto* player = world.find_country(world.player_country());
  if (!player) {
    return;
  }
  graphs[k_graph_treasury].history.push(player->treasury);
  graphs[k_graph_doctrine].history.push(player->inertia.doctrine);
  if (economy_ran) {
    graphs[k_graph_budget].history.push(player->period.budget_balance *
                                        gsg::MacroParams::k_days_per_year);
  }
  graphs[k_graph_approval].history.push(player->approval);
  if (economy_ran) {
    sample_stock_trends(world);
  }
}

// Starts every graph with the current values, twice, so day one already shows
// a line (flat until the first day passes) instead of an empty panel.
void reset_player_graphs(PlayerGraphs& graphs, const gsg::WorldState& world) {
  for (auto& graph : graphs) {
    graph.history.clear();
  }
  // The economy has not run yet, so the budget graph stays empty until day one.
  sample_player_graphs(graphs, world, false);
  sample_player_graphs(graphs, world, false);
  for (auto& h : stock_trends().stocks) {
    h.clear();
  }
  sample_stock_trends(world);
}

// Lay one chart in `box` and set its caption.
void place_graph(const MetricGraphUi& graph, gsg::ui::Ui& ui,
                 gsg::ui::Rect box) {
  (void)ui.set_bounds(graph.panel, box);
  (void)ui.set_bounds(graph.label, {box.x + 8, box.y + 6, 0, 0});
  const auto series = gsg::ui::make_labeled_series(
      graph.name, graph.history.oldest_to_newest(), graph_plot_rect(box),
      graph.decimals);
  if (graph.history.empty()) {
    // No sample yet: say why the panel is empty instead of leaving it blank.
    (void)ui.set_label_text(graph.label,
                            std::string(graph.name) + "  (from day one)");
  } else {
    (void)ui.set_label_text(graph.label, series.caption);
  }
}

// Call after paint_ui so the lines sit on the panel fills.
void draw_player_graphs(gsg::draw::Image& image, const gsg::ui::Ui& ui,
                        const PlayerGraphs& graphs) {
  constexpr gsg::draw::Rgba k_line{110, 190, 240, 255};
  for (const auto& graph : graphs) {
    const auto* panel = ui.find(graph.panel);
    if (!panel || !panel->visible || graph.history.empty()) {
      continue;
    }
    const auto curve = gsg::ui::layout_line_graph(
        graph.history.oldest_to_newest(), graph_plot_rect(panel->bounds));
    if (curve.points.size() == 1) {
      // One sample has no line yet, so mark it with a dot.
      const auto p = curve.points.front();
      image.fill_rect(p.x - 2, p.y - 2, 5, 5, k_line);
    }
    for (std::size_t i = 1; i < curve.points.size(); ++i) {
      const auto a = curve.points[i - 1];
      const auto b = curve.points[i];
      const int dx = b.x - a.x;
      const int dy = b.y - a.y;
      const int steps = std::max({std::abs(dx), std::abs(dy), 1});
      for (int s = 0; s <= steps; ++s) {
        image.fill_rect(a.x + dx * s / steps, a.y + dy * s / steps, 2, 2,
                        k_line);
      }
    }
  }
}

[[nodiscard]] gsg::ui::PlayTab cause_page(gsg::CauseTopic topic) {
  switch (topic) {
  case gsg::CauseTopic::Unrest: return gsg::ui::PlayTab::Military;
  case gsg::CauseTopic::Trade:
  case gsg::CauseTopic::ExchangeRate: return gsg::ui::PlayTab::Trade;
  default: return gsg::ui::PlayTab::Policy;
  }
}

[[nodiscard]] CausePanels make_cause_panels(gsg::ui::Ui& ui) {
  CausePanels panels;
  for (std::size_t t = 0; t < panels.size(); ++t) {
    auto& c = panels[t];
    c.topic = static_cast<gsg::CauseTopic>(t);
    c.page = cause_page(c.topic);
    c.panel = ui.add_panel({0, 0, 0, 0}, 20);
    c.heading = ui.add_label(0, 0, "", 21, gsg::ui::TextStyle::Muted);
    for (auto& row : c.rows) {
      row = ui.add_label(0, 0, "", 21);
    }
  }
  return panels;
}

void place_cause_panel(CauseUi& cause, gsg::ui::Ui& ui, gsg::ui::Rect box) {
  (void)ui.set_bounds(cause.panel, box);
  (void)ui.set_bounds(cause.heading, {box.x + 8, box.y + 6, 0, 0});
  for (std::size_t i = 0; i < cause.rows.size(); ++i) {
    (void)ui.set_bounds(
        cause.rows[i],
        {box.x + 8, box.y + 30 + static_cast<int>(i) * k_cause_row_h, 0, 0});
  }
}

// Charts live in the submenu of the page they belong to, in a row under that
// page's cards, and the page's "why" panels sit side by side under them.
// Other pages hide them, and the globe page shows none.
void show_page_charts(gsg::ui::PlayHud& hud, const PlayerGraphs& graphs,
                      CausePanels& causes, int width) {
  const gsg::ui::PlayTab tab = hud.tab;
  const int inner_w = width - 2 * k_graph_margin;
  int count = 0;
  for (const auto& graph : graphs) {
    count += graph.page == tab ? 1 : 0;
  }
  int col = 0;
  for (const auto& graph : graphs) {
    const bool on = graph.page == tab;
    (void)hud.ui.set_visible(graph.panel, on);
    (void)hud.ui.set_visible(graph.label, on);
    if (!on) {
      continue;
    }
    const int gw = (inner_w - (count - 1) * k_chart_gap) / count;
    place_graph(graph, hud.ui,
                {k_graph_margin + col * (gw + k_chart_gap), hud.page_bottom, gw,
                 k_graph_h});
    ++col;
  }
  const int cause_top = hud.page_bottom + (count > 0 ? k_graph_h + k_chart_gap : 0);
  int on_page = 0;
  for (const auto& cause : causes) {
    on_page += cause.page == tab ? 1 : 0;
  }
  const int columns = std::max(1, std::min(on_page, k_cause_columns));
  const int cw = (inner_w - (columns - 1) * k_chart_gap) / columns;
  int slot = 0;
  for (auto& cause : causes) {
    const bool on = cause.page == tab;
    (void)hud.ui.set_visible(cause.panel, on);
    (void)hud.ui.set_visible(cause.heading, on);
    for (const auto row : cause.rows) {
      (void)hud.ui.set_visible(row, on);
    }
    if (!on) {
      continue;
    }
    const int c = slot % columns;
    const int r = slot / columns;
    place_cause_panel(cause, hud.ui,
                      {k_graph_margin + c * (cw + k_chart_gap),
                       cause_top + r * (k_cause_h + k_chart_gap), cw, k_cause_h});
    ++slot;
  }
}

void refresh_cause_panels(CausePanels& causes, gsg::ui::Ui& ui,
                          const gsg::WorldState& world) {
  for (auto& cause : causes) {
    const gsg::CauseReport report = gsg::cause_report(world, cause.topic);
    std::vector<gsg::ui::CauseLine> lines;
    lines.reserve(report.terms.size());
    for (const auto& t : report.terms) {
      lines.push_back({t.label, t.amount});
    }
    lines = gsg::ui::largest_causes(std::move(lines), cause.rows.size());
    (void)ui.set_label_text(cause.heading, report.heading);
    for (std::size_t i = 0; i < cause.rows.size(); ++i) {
      const std::string text =
          i < lines.size() ? gsg::ui::format_cause(lines[i], report.decimals) + report.unit
                           : std::string{};
      (void)ui.set_label_text(cause.rows[i], text);
    }
  }
}

} // namespace gsg::game
