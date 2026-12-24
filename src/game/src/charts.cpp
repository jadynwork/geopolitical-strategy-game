#include "gsg/game/charts.hpp"

#include "gsg/game/budget.hpp"
#include "gsg/game/play_pages.hpp"
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/laws.hpp"
#include "gsg/sim/macro.hpp"
#include "gsg/sim/politics.hpp"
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

namespace {

using gsg::ui::PlayTab;
using gsg::ui::TextStyle;

constexpr int k_edge = 12;      ///< page margin at the left and right
constexpr int k_gap = 8;        ///< between cards
constexpr int k_card_pad = 10;
constexpr int k_row_h = 19;
constexpr int k_plot_h = 54;
constexpr int k_card_min_h = 120;
constexpr int k_card_max_h = 262;
constexpr int k_figure_h = 59;    ///< heading and big value, above the graph or causes
constexpr int k_lone_plot_h = 130;  ///< a graph with no causes under it
constexpr int k_value_px = 20;

using Trends = std::array<gsg::ui::SampleHistory, k_trend_count>;

[[nodiscard]] Trends& trends() {
  static Trends histories = [] {
    const gsg::ui::SampleHistory h{k_graph_history_days};
    return Trends{h, h, h, h, h, h, h, h};
  }();
  return histories;
}

void sample_trends(const gsg::WorldState& world, const gsg::CountryState& player) {
  auto& t = trends();
  if (player.inertia.seeded) {
    t[k_trend_depth].push(player.inertia.industrial_depth);
    t[k_trend_doctrine].push(player.inertia.doctrine);
    t[k_trend_trust].push(player.inertia.institutional_trust);
  }
  t[k_trend_treasury].push(player.treasury);
  t[k_trend_approval].push(player.approval);
  t[k_trend_unrest].push(mean_unrest(world, player.id));
  t[k_trend_army].push(player.army_strength);
  t[k_trend_debt].push(debt_to_gdp(world, player));
}

[[nodiscard]] gsg::ui::Rect plot_rect(gsg::ui::Rect box) {
  return {box.x + 5, box.y + 5, std::max(0, box.width - 10), std::max(0, box.height - 10)};
}

/// "+1.2%".
[[nodiscard]] std::string signed_text(double v, int decimals, const char* unit) {
  const std::string text = format_fixed(v, decimals);
  const bool zero = text.find_first_not_of("0.") == std::string::npos;
  return (zero || v < 0.0 ? "" : "+") + text + unit;
}

/// One report card's figure: the big value, the small note after it, and the
/// scale and unit its causes are shown in.
struct Report {
  std::string value = k_no_data;
  TextStyle tone = TextStyle::Heading;
  std::string note;
  TextStyle note_tone = TextStyle::Muted;
  double scale = 1.0;
  bool money = false;
  const char* unit = "%";
  bool up_is_good = true;
};

[[nodiscard]] double total(const std::vector<gsg::CauseTerm>& terms) {
  double sum = 0.0;
  for (const auto& t : terms) {
    sum += t.amount;
  }
  return sum;
}

[[nodiscard]] Report describe(const gsg::WorldState& world, const gsg::CountryState& c,
                              const CauseUi& card, const std::vector<gsg::CauseTerm>& terms) {
  const double year = gsg::MacroParams::k_days_per_year;
  Report r;
  const double sum = total(terms);
  const auto rate = [&](double now) {
    // The causes add up to the rate it is moving toward, in percent.
    r.value = format_fixed(now * 100.0, 1) + "%";
    r.up_is_good = false;
    if (std::fabs(sum - now * 100.0) >= 0.1) {
      r.note = "heading for " + format_fixed(sum, 1) + "%";
    }
  };
  if (!card.topic) {
    if (card.graph == static_cast<int>(k_graph_approval)) {
      r.value = format_percent(c.approval);
      r.tone = tone_low_bad(c.approval, 0.40, 0.25);
      const PoliticsLine politics = politics_line(world, c);
      // The Map page's card has the forecast too; there is no room for it here.
      r.note = politics.text.empty() ? "of the people back you"
                                     : politics.text.substr(0, politics.text.find_first_of(",:"));
      r.note_tone = politics.tone == TextStyle::Body ? TextStyle::Muted : politics.tone;
    } else {
      r.value = format_soldiers(c.army_strength);
      const auto& h = trends()[k_trend_army];
      if (h.size() > k_trend_days) {
        const double now = h.at(h.size() - 1).value_or(0.0);
        const double change = now - h.at(h.size() - 1 - k_trend_days).value_or(now);
        r.note = std::fabs(change) < 0.005 * c.army_strength
                     ? "steady"
                     : (change < 0.0 ? "-" : "+") + format_soldiers(std::fabs(change)) +
                           " in 30 days";
      }
    }
  } else {
    switch (*card.topic) {
      case gsg::CauseTopic::Treasury:
        r.money = true;
        r.scale = year;
        r.value = format_money(treasury_musd(world, c, c.treasury));
        // A borrowed deficit leaves the cash where it is, so name the borrowing.
        r.note = c.period.borrowing > 0.0
                     ? "borrows " +
                           format_money(treasury_musd(world, c, c.period.borrowing * year)) +
                           " a year"
                     : format_money_change(
                           treasury_musd(world, c, c.period.budget_balance * year)) +
                           " a year";
        r.tone = c.treasury < 0.0 ? TextStyle::Bad : TextStyle::Heading;
        break;
      case gsg::CauseTopic::Gdp:
        r.value = signed_text(sum, 1, "%");
        r.note = "growth a year";
        r.tone = sum < 0.0 ? TextStyle::Bad : TextStyle::Good;
        break;
      case gsg::CauseTopic::Inflation:
        rate(c.inflation);
        r.tone = tone_high_bad(c.inflation, 0.05, 0.10);
        break;
      case gsg::CauseTopic::InterestRate:
        rate(c.interest_rate);
        r.tone = tone_high_bad(c.interest_rate, 0.10, 0.15);
        break;
      case gsg::CauseTopic::Unrest: {
        // The sim's figures are a share per day; a month in points reads better.
        const double unrest = mean_unrest(world, c.id);
        r.scale = 100.0 * 30.0;
        r.value = format_percent(unrest);
        r.note = std::fabs(sum * r.scale) < 0.05
                     ? "steady"
                     : signed_text(sum * r.scale, 1, "") + " points a month";
        r.unit = "";
        r.tone = tone_high_bad(unrest, 0.30, 0.50);
        r.up_is_good = false;
        break;
      }
      case gsg::CauseTopic::Trade:
        r.money = true;
        r.scale = year;
        r.value = format_money_change(treasury_musd(world, c, sum * year));
        r.note = "a year";
        break;
      case gsg::CauseTopic::Debt: {
        const double ratio = debt_to_gdp(world, c);
        r.money = true;
        r.scale = year;
        r.up_is_good = false;
        r.value = format_money(treasury_musd(world, c, c.debt));
        r.note = format_percent(ratio) + " of GDP";
        r.tone = debt_tone(c, ratio);
        break;
      }
      case gsg::CauseTopic::ExchangeRate:
        r.value = signed_text(sum, 1, "%");
        r.note = sum < -0.05 ? "a year, weakening" : sum > 0.05 ? "a year, strengthening" : "a year, steady";
        break;
    }
  }
  if (r.tone == TextStyle::Body) {
    r.tone = TextStyle::Heading;
  }
  return r;
}

/// Cards with lines under the graph; the others give the graph the room.
[[nodiscard]] bool has_lines(const CauseUi& card) {
  return card.topic || card.graph == static_cast<int>(k_graph_approval);
}

/// Who backs the government: the four groups of its politics.
void show_factions(gsg::ui::Ui& ui, const CauseUi& card, const gsg::CountryState& c) {
  static constexpr const char* k_names[] = {"Business leaders", "Workers", "Security forces",
                                            "Farmers and villages"};
  static_assert(std::size(k_names) == gsg::k_faction_count);
  for (std::size_t i = 0; i < card.rows.size(); ++i) {
    const bool used = c.politics.seeded && i < gsg::k_faction_count;
    const double share = used ? c.politics.support[i] : 0.0;
    (void)ui.set_label_text(card.rows[i].name, used ? k_names[i] : "");
    (void)ui.set_label_style(card.rows[i].name, TextStyle::Body);
    (void)ui.set_label_text(card.rows[i].amount, used ? format_percent(share) : "");
    (void)ui.set_label_style(card.rows[i].amount, share >= 0.5 ? TextStyle::Good
                                                               : tone_low_bad(share, 0.40, 0.30));
  }
}

void show_row(gsg::ui::Ui& ui, const CauseUi::Row& row, const BudgetLine& line) {
  (void)ui.set_label_text(row.name, line.name);
  (void)ui.set_label_style(row.name, TextStyle::Body);
  (void)ui.set_label_text(row.amount, line.value);
  (void)ui.set_label_style(row.amount, line.tone);
}

/// Height a card needs for its figure, graph and causes.
[[nodiscard]] int content_height(const gsg::ui::Ui& ui, const CauseUi& card) {
  int h = k_figure_h + k_card_pad;
  if (card.graph >= 0) {
    h += has_lines(card) ? k_plot_h + 7 : k_lone_plot_h;
  }
  for (const auto& row : card.rows) {
    const auto* name = ui.find(row.name);
    h += name && !name->text.empty() ? k_row_h : 0;
  }
  return h;
}

void show_card(gsg::ui::Ui& ui, const CauseUi& card, bool on) {
  for (const auto id : {card.panel, card.heading, card.value, card.note}) {
    (void)ui.set_visible(id, on);
  }
  for (const auto& row : card.rows) {
    (void)ui.set_visible(row.name, on);
    (void)ui.set_visible(row.amount, on);
  }
}

} // namespace

[[nodiscard]] PlayerGraphs make_player_graphs() {
  PlayerGraphs graphs;
  graphs[k_graph_treasury].name = "Treasury";
  graphs[k_graph_army].name = "Army";
  graphs[k_graph_unrest].name = "Unrest";
  graphs[k_graph_unrest].min_span = 0.10;
  graphs[k_graph_approval].name = "Approval";
  graphs[k_graph_approval].min_span = 0.20;
  graphs[k_graph_debt].name = "Debt";
  graphs[k_graph_debt].min_span = 0.10;
  return graphs;
}

[[nodiscard]] gsg::ui::Trend stock_trend(std::size_t which, double min_change, bool up_is_good) {
  const auto& h = trends()[which];
  if (h.size() <= k_trend_days) {
    return gsg::ui::Trend::None;
  }
  const double now = h.at(h.size() - 1).value_or(0.0);
  const double change = now - h.at(h.size() - 1 - k_trend_days).value_or(now);
  if (!(std::fabs(change) > min_change)) {
    return gsg::ui::Trend::None;
  }
  if (change > 0.0) {
    return up_is_good ? gsg::ui::Trend::UpGood : gsg::ui::Trend::UpBad;
  }
  return up_is_good ? gsg::ui::Trend::DownBad : gsg::ui::Trend::DownGood;
}

void sample_player_graphs(PlayerGraphs& graphs, const gsg::WorldState& world,
                          bool economy_ran) {
  const auto* player = world.find_country(world.player_country());
  if (!player) {
    return;
  }
  auto& money = graphs[k_graph_treasury].history;
  if (economy_ran && money.size() == 2) {
    // The first day sets the budget up, so the sum before it is not a level
    // the treasury ever fell or rose from. Two samples take its place.
    money.clear();
    money.push(player->treasury);
    money.push(player->treasury);
  }
  money.push(player->treasury);
  // A treasury held steady by borrowing should look steady.
  graphs[k_graph_treasury].min_span = std::max(0.01, 0.10 * std::fabs(player->treasury));
  graphs[k_graph_army].history.push(player->army_strength);
  // A change of a percent or two should look small, whatever the army's size.
  graphs[k_graph_army].min_span = std::max(0.01, 0.25 * player->army_strength);
  graphs[k_graph_unrest].history.push(mean_unrest(world, player->id));
  graphs[k_graph_approval].history.push(player->approval);
  graphs[k_graph_debt].history.push(debt_to_gdp(world, *player));
  if (economy_ran) {
    sample_trends(world, *player);
  }
}

void reset_player_graphs(PlayerGraphs& graphs, const gsg::WorldState& world) {
  for (auto& graph : graphs) {
    graph.history.clear();
  }
  sample_player_graphs(graphs, world, false);
  sample_player_graphs(graphs, world, false);
  for (auto& h : trends()) {
    h.clear();
  }
  if (const auto* player = world.find_country(world.player_country())) {
    sample_trends(world, *player);
  }
}

namespace {

/// A pop-up lies over `panel`. Graphs go on after the UI, so one under a
/// pop-up would show through it.
[[nodiscard]] bool covered(const gsg::ui::Ui& ui, const gsg::ui::Widget& panel) {
  constexpr int k_page_layers = 20;  // panel, label, button and card layers of a page
  const auto& p = panel.bounds;
  return std::any_of(ui.widgets().begin(), ui.widgets().end(), [&](const gsg::ui::Widget& w) {
    const auto& b = w.bounds;
    return w.visible && w.kind == gsg::ui::WidgetKind::Panel && w.z >= panel.z + k_page_layers &&
           b.x < p.x + p.width && p.x < b.x + b.width && b.y < p.y + p.height &&
           p.y < b.y + b.height;
  });
}

}  // namespace

void draw_player_graphs(gsg::draw::Image& image, const gsg::ui::Ui& ui,
                        const PlayerGraphs& graphs) {
  constexpr gsg::draw::Rgba k_line{110, 190, 240, 255};
  constexpr gsg::draw::Rgba k_area{28, 48, 68, 255};
  for (const auto& graph : graphs) {
    const auto* panel = ui.find(graph.panel);
    if (!panel || !panel->visible || graph.history.empty() || covered(ui, *panel)) {
      continue;
    }
    // The graph is drawn on the window, past the UI painter, so it applies the
    // UI scale itself.
    const auto px = [&ui](int v) { return static_cast<int>(std::lround(v * ui.scale())); };
    gsg::ui::Rect plot = plot_rect(panel->bounds);
    plot = {px(plot.x), px(plot.y), px(plot.width), px(plot.height)};
    const int stroke = std::max(2, px(2));
    const int dot = px(2);
    const int floor_y = plot.y + plot.height;
    const auto samples = graph.history.oldest_to_newest();
    const auto [lo, hi] = std::minmax_element(samples.begin(), samples.end());
    if (graph.min_span > 0.0 && *hi - *lo < graph.min_span) {
      const int h = std::max(1, static_cast<int>(std::lround(plot.height * (*hi - *lo) / graph.min_span)));
      plot.y += (plot.height - h) / 2;
      plot.height = h;
    }
    const auto points = gsg::ui::layout_line_graph(samples, plot).points;
    for (std::size_t i = 1; i < points.size(); ++i) {
      const auto a = points[i - 1];
      const auto b = points[i];
      const int dx = b.x - a.x;
      const int dy = b.y - a.y;
      const int steps = std::max({std::abs(dx), std::abs(dy), 1});
      for (int s = 0; s <= steps; ++s) {
        const int x = a.x + dx * s / steps;
        const int y = a.y + dy * s / steps;
        image.fill_rect(x, y + stroke, 1, floor_y - y - stroke, k_area);
      }
    }
    // The line goes on after the whole area, so the area never covers it.
    for (std::size_t i = 1; i < points.size(); ++i) {
      const auto a = points[i - 1];
      const auto b = points[i];
      const int dx = b.x - a.x;
      const int dy = b.y - a.y;
      const int steps = std::max({std::abs(dx), std::abs(dy), 1});
      for (int s = 0; s <= steps; ++s) {
        image.fill_rect(a.x + dx * s / steps, a.y + dy * s / steps, stroke, stroke, k_line);
      }
    }
    if (!points.empty()) {
      // Today.
      image.fill_rect(points.back().x - dot, points.back().y - dot, 2 * dot + 1, 2 * dot + 1, k_line);
    }
  }
}

[[nodiscard]] CausePanels make_cause_panels(gsg::ui::Ui& ui) {
  using gsg::CauseTopic;
  const auto graph = [](std::size_t g) { return static_cast<int>(g); };
  CausePanels cards;
  std::size_t at = 0;
  const auto add = [&](const char* title, PlayTab page, std::optional<CauseTopic> topic, int g) {
    auto& c = cards[at++];
    c.title = title;
    c.page = page;
    c.topic = topic;
    c.graph = g;
  };
  add("Treasury", PlayTab::Policy, CauseTopic::Treasury, graph(k_graph_treasury));
  add("Debt", PlayTab::Policy, CauseTopic::Debt, graph(k_graph_debt));
  add("Approval", PlayTab::Policy, std::nullopt, graph(k_graph_approval));
  add("Economy", PlayTab::Policy, CauseTopic::Gdp, -1);
  add("Inflation", PlayTab::Policy, CauseTopic::Inflation, -1);
  add("Interest rate", PlayTab::Policy, CauseTopic::InterestRate, -1);
  add("Soldiers", PlayTab::Military, std::nullopt, graph(k_graph_army));
  add("Unrest", PlayTab::Military, CauseTopic::Unrest, graph(k_graph_unrest));
  add("Trade income", PlayTab::Trade, CauseTopic::Trade, -1);
  add("Currency", PlayTab::Trade, CauseTopic::ExchangeRate, -1);
  for (auto& c : cards) {
    c.panel = ui.add_panel({0, 0, 0, 0}, 20);
    c.heading = ui.add_label(0, 0, c.title, 21, TextStyle::Muted);
    c.value = ui.add_label(0, 0, "", 21, TextStyle::Heading);
    (void)ui.set_text_size(c.value, k_value_px);
    c.note = ui.add_label(0, 0, "", 21, TextStyle::Muted);
    for (auto& row : c.rows) {
      row.name = ui.add_label(0, 0, "", 21);
      row.amount = ui.add_label(0, 0, "", 21);
    }
  }
  return cards;
}

void show_page_charts(gsg::ui::PlayHud& hud, const PlayerGraphs& graphs,
                      CausePanels& causes, int width) {
  auto& ui = hud.ui;
  width = ui.to_layout(width);
  for (const auto& graph : graphs) {
    (void)ui.set_visible(graph.panel, false);
    (void)ui.set_visible(graph.label, false);
  }
  const auto on_page = [&](const CauseUi& c) { return c.page == hud.tab; };
  const int count = static_cast<int>(std::count_if(causes.begin(), causes.end(), on_page));
  const int top = hud.page_bottom;
  // One height for the row: what the fullest card needs, if the window has it.
  int wanted = 0;
  for (const auto& card : causes) {
    if (on_page(card)) {
      wanted = std::max(wanted, content_height(ui, card));
    }
  }
  const int room = std::clamp(hud.page_end - top, k_card_min_h, k_card_max_h);
  const int h = std::min(room, wanted);
  const auto width_of = [&](gsg::ui::WidgetId id) {
    const auto* w = ui.find(id);
    return w ? w->bounds.width : 0;
  };
  int slot = 0;
  for (auto& card : causes) {
    const bool on = on_page(card);
    show_card(ui, card, on);
    if (!on) {
      continue;
    }
    const int w = (width - 2 * k_edge - (count - 1) * k_gap) / count;
    const int x = k_edge + slot * (w + k_gap);
    ++slot;
    const int left = x + k_card_pad;
    const int right = x + w - k_card_pad;
    (void)ui.set_bounds(card.panel, {x, top, w, h});
    (void)ui.set_bounds(card.heading, {left, top + 8, 0, 0});
    const int value_y = top + 27;
    (void)ui.set_bounds(card.value, {left, value_y, 0, 0});
    const int note_x = left + width_of(card.value) + 8;
    if (const auto* note = ui.find(card.note)) {
      (void)ui.set_label_text(card.note, gsg::ui::elide(note->text, right - note_x));
    }
    (void)ui.set_bounds(card.note, {note_x, value_y + 6, 0, 0});
    int y = top + k_figure_h;
    if (card.graph >= 0) {
      const auto& graph = graphs[static_cast<std::size_t>(card.graph)];
      // Without causes under it, the graph takes the rest of the card.
      const int plot_h = has_lines(card) ? k_plot_h : top + h - k_card_pad - y;
      (void)ui.set_z(graph.panel, 21);
      (void)ui.set_fill(graph.panel, 16, 21, 29, 255);
      (void)ui.set_bounds(graph.panel, {left, y, right - left, plot_h});
      (void)ui.set_visible(graph.panel, true);
      y += plot_h + 7;
    }
    for (auto& row : card.rows) {
      const bool fits = y + k_row_h <= top + h - 4;
      (void)ui.set_visible(row.name, fits);
      (void)ui.set_visible(row.amount, fits);
      const int amount_w = width_of(row.amount);
      if (const auto* name = ui.find(row.name)) {
        (void)ui.set_label_text(row.name, gsg::ui::elide(name->text, right - amount_w - 8 - left));
      }
      (void)ui.set_bounds(row.name, {left, y, 0, 0});
      (void)ui.set_bounds(row.amount, {right - amount_w, y, 0, 0});
      y += k_row_h;
    }
  }
}

[[nodiscard]] std::string plain_cause(const gsg::CauseTerm& term) {
  const bool up = term.amount > 0.0;
  const std::string& t = term.label;
  if (t == "Output gap closing") return up ? "Recovering from a slump" : "Boom cooling off";
  if (t == "Economy above/below potential" || t == "Output gap") {
    return up ? "Economy running hot" : "Economy running cold";
  }
  if (t == "Food, energy and materials prices") return "Raw material prices";
  if (t == "Neutral rate plus inflation") return "Normal rate";
  if (t == "Inflation above target") return up ? "High inflation" : "Low inflation";
  if (t == "Debt risk premium" || t == "Risk premium") return "Lenders' worries";
  if (t == "Potential growth") return "Long-term growth";
  if (t == "Trend") return "Business trend";
  if (t == "Programs") return "Government programs";
  if (t == "Sector mix") return "Industry mix";
  if (t == "Long-run momentum") return "National strengths";
  if (t == "Net goods exports" || t == "Goods exports, net") return "Goods sold abroad";
  if (t == "Trade") return "Resource deals";
  if (t == "Upkeep") return "Running the state";
  if (t == "Interest paid") return "Interest on debt";
  if (t == "Debt repayment") return "Paying off debt";
  if (t == "Current account") return "Trade balance";
  if (t == "Price levels (PPP)") return "Prices at home";
  if (t == "Day-to-day noise") return "Day-to-day events";
  if (t == "Debt and fiscal stress") return "Debt worries";
  if (t == "Settling toward normal") return up ? "Old tensions" : "Calming down";
  if (t == "Long-standing conditions") return "Living conditions";
  return t;
}

void refresh_cause_panels(CausePanels& causes, gsg::ui::Ui& ui,
                          const gsg::WorldState& world) {
  const auto* player = world.find_country(world.player_country());
  for (auto& card : causes) {
    std::vector<gsg::CauseTerm> terms;
    if (card.topic) {
      terms = gsg::cause_report(world, *card.topic).terms;
    }
    const Report r = player ? describe(world, *player, card, terms) : Report{};
    (void)ui.set_label_text(card.value, r.value);
    (void)ui.set_label_style(card.value, r.tone);
    (void)ui.set_label_text(card.note, r.note);
    (void)ui.set_label_style(card.note, r.note_tone);
    if (player && card.graph == static_cast<int>(k_graph_approval)) {
      show_factions(ui, card, *player);
      // What the budget costs you with the public, under the groups.
      std::size_t at = gsg::k_faction_count;
      for (const auto& line : approval_budget_lines(*player)) {
        if (at < card.rows.size()) {
          show_row(ui, card.rows[at++], line);
        }
      }
      continue;
    }

    // Amounts too small to show as anything but zero are left out.
    std::vector<gsg::ui::CauseLine> lines;
    for (const auto& t : terms) {
      const double amount = r.money && player ? treasury_musd(world, *player, t.amount * r.scale)
                                              : t.amount * r.scale;
      lines.push_back({plain_cause(t), amount});
    }
    // The debt card ends with what lenders accept and when it is paid off.
    const auto after = player && card.topic == gsg::CauseTopic::Debt
                           ? debt_outlook_lines(world, *player)
                           : std::vector<BudgetLine>{};
    lines = gsg::ui::largest_causes(std::move(lines), card.rows.size() - after.size(), 0.05);
    for (std::size_t i = 0; i < card.rows.size(); ++i) {
      const auto& row = card.rows[i];
      if (i >= lines.size() && i - lines.size() < after.size()) {
        show_row(ui, row, after[i - lines.size()]);
        continue;
      }
      if (i >= lines.size()) {
        const bool none = i == 0 && card.topic;
        (void)ui.set_label_text(row.name, !none                                  ? ""
                                          : *card.topic == gsg::CauseTopic::Trade
                                              ? "Trade agreements pay in here"
                                              : "Nothing is moving it");
        (void)ui.set_label_style(row.name, none ? TextStyle::Muted : TextStyle::Body);
        (void)ui.set_label_text(row.amount, "");
        continue;
      }
      const double amount = lines[i].amount;
      (void)ui.set_label_text(row.name, lines[i].label);
      (void)ui.set_label_style(row.name, TextStyle::Body);
      (void)ui.set_label_text(row.amount, r.money ? format_money_change(amount)
                                                  : signed_text(amount, 1, r.unit));
      (void)ui.set_label_style(row.amount, (amount > 0.0) == r.up_is_good ? TextStyle::Good
                                                                          : TextStyle::Bad);
    }
  }
}

} // namespace gsg::game
