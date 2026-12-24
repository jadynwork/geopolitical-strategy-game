#include "gsg/game/menus.hpp"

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

MainMenuUi build_main_menu(int width, int height, bool game_open) {
  MainMenuUi menu;
  menu.ui.set_scale(gsg::ui::scale_for_window(width, height));
  // One pixel over, so a rounded-down size leaves no gap at the edges.
  const int full_w = menu.ui.to_layout(width) + 1;
  const int full_h = menu.ui.to_layout(height) + 1;
  constexpr int k_name_px = 46;
  constexpr int k_button_w = 340;
  constexpr int k_button_h = 48;
  constexpr int k_pitch = k_button_h + 12;
  const int cell = gsg::text::cell_height();
  const int name_h = gsg::text::cell_height(k_name_px);
  const int buttons = game_open ? 4 : 3;
  const int total = name_h + 14 + cell + 40 + buttons * k_pitch + 10 + cell;
  int y = std::max(24, (full_h - total) / 2);

  const auto backdrop = menu.ui.add_panel({0, 0, full_w, full_h}, 0);
  (void)menu.ui.set_fill(backdrop, 12, 16, 22, 255);
  const auto accent_bar = menu.ui.add_panel({0, 0, full_w, 4}, 1);
  (void)menu.ui.set_fill(accent_bar, 120, 176, 232, 255);
  const auto centered = [&](std::string text, int top, int px, gsg::ui::TextStyle style) {
    const int w = gsg::text::measure(text, px).width;
    const auto id = menu.ui.add_label((full_w - w) / 2, top, std::move(text), 11, style);
    (void)menu.ui.set_text_size(id, px);
    return id;
  };
  menu.title = centered("Geopolitical Strategy Game", y, k_name_px, gsg::ui::TextStyle::Title);
  y += name_h + 14;
  (void)centered("Lead any country in the world, one day at a time", y, 0, gsg::ui::TextStyle::Muted);
  y += cell + 40;
  const int x = (full_w - k_button_w) / 2;
  const auto button = [&](const char* text) {
    const auto id = menu.ui.add_button({x, y, k_button_w, k_button_h}, text, 12);
    y += k_pitch;
    return id;
  };
  if (game_open) {
    menu.resume = button("Continue");
  }
  menu.new_game = button("New Game");
  menu.load_game = button("Load Game");
  menu.quit = button("Quit");
  // Status doubles as the place for load or save messages.
  menu.status = menu.ui.add_label(x, y + 10, "Build 1.0", 11, gsg::ui::TextStyle::Muted);
  // The main action is drawn in the accent colour.
  if (auto* start = menu.ui.find(game_open ? menu.resume : menu.new_game)) {
    start->selected = true;
  }
  return menu;
}

void layout_main_menu(MainMenuUi& menu, int width, int height, bool game_open) {
  menu = build_main_menu(width, height, game_open);
}

CountrySelectUi build_country_select(int width, int height) {
  CountrySelectUi sel;
  sel.ui.set_scale(gsg::ui::scale_for_window(width, height));
  width = sel.ui.to_layout(width);
  height = sel.ui.to_layout(height);
  constexpr int k_cols = 3;
  constexpr int k_rows = k_country_page_size / k_cols;
  static_assert(k_rows * k_cols == k_country_page_size);
  constexpr int k_pad = 24;
  constexpr int k_gap = 8;
  constexpr int k_row_h = 36;
  constexpr int k_nav_h = 36;
  constexpr int k_head = 56;
  const int panel_w = std::min(960, width - 2 * k_pad);
  const int panel_h = k_head + 44 + k_rows * (k_row_h + k_gap) + 16 + k_nav_h + k_pad;
  const int panel_x = (width - panel_w) / 2;
  const int panel_y = std::max(k_pad, (height - panel_h) / 2);
  // Rule below the title, above the search and page line.
  (void)sel.ui.add_panel({panel_x, panel_y, panel_w, panel_h}, 10, k_head);
  sel.title = sel.ui.add_label(panel_x + k_pad, panel_y + 16, "Choose your country", 11,
                               gsg::ui::TextStyle::Title);
  sel.line_y = panel_y + k_head + 14;
  sel.left_x = panel_x + k_pad;
  sel.right_x = panel_x + panel_w - k_pad;
  sel.search = sel.ui.add_label(sel.left_x, sel.line_y, "", 11, gsg::ui::TextStyle::Body);
  sel.page_label = sel.ui.add_label(sel.left_x, sel.line_y, "Page 1", 11,
                                    gsg::ui::TextStyle::Muted);
  sel.country_buttons.reserve(static_cast<std::size_t>(k_country_page_size));
  const int col_w = (panel_w - 2 * k_pad - (k_cols - 1) * k_gap) / k_cols;
  const int list_y = panel_y + k_head + 44;
  // Down each column, so names read in order the way a list does.
  for (int i = 0; i < k_country_page_size; ++i) {
    sel.country_buttons.push_back(sel.ui.add_button(
        {sel.left_x + (i / k_rows) * (col_w + k_gap), list_y + (i % k_rows) * (k_row_h + k_gap),
         col_w, k_row_h},
        "-", 12));
  }
  const int nav_y = panel_y + panel_h - k_pad - k_nav_h;
  sel.back = sel.ui.add_button({sel.left_x, nav_y, 120, k_nav_h}, "Back", 12);
  sel.next = sel.ui.add_button({sel.right_x - 120, nav_y, 120, k_nav_h}, "Next page", 12);
  sel.prev = sel.ui.add_button({sel.right_x - 248, nav_y, 120, k_nav_h}, "Previous page", 12);
  return sel;
}

// Lower-case ASCII copy, for case-blind search.
std::string ascii_lower(std::string text) {
  for (char& c : text) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return text;
}

// Indices into `choices` whose name or code contains `query`, in roster order.
// An empty query matches everything.
std::vector<std::size_t> match_countries(
    const std::vector<CountryChoice>& choices, const std::string& query) {
  const std::string needle = ascii_lower(query);
  std::vector<std::size_t> out;
  out.reserve(choices.size());
  for (std::size_t i = 0; i < choices.size(); ++i) {
    const auto& c = choices[i];
    if (needle.empty() || ascii_lower(c.name).find(needle) != std::string::npos ||
        ascii_lower(c.id).find(needle) != std::string::npos ||
        ascii_lower(c.iso2).find(needle) != std::string::npos) {
      out.push_back(i);
    }
  }
  return out;
}

void refresh_country_page(CountrySelectUi& sel,
                          const std::vector<CountryChoice>& choices,
                          const std::vector<std::size_t>& matches,
                          const std::string& query, int page) {
  const int page_count = std::max(
      1, (static_cast<int>(matches.size()) + k_country_page_size - 1) /
             k_country_page_size);
  const int clamped = std::clamp(page, 0, page_count - 1);

  // Left: what is typed, or a hint. Right: the page, kept at the right edge.
  std::string search_text =
      query.empty() ? std::string("Type to search")
                    : "Search: " + query + "_   " +
                          std::to_string(matches.size()) + " found";
  (void)sel.ui.set_label_text(sel.search, search_text);
  char page_buf[64];
  std::snprintf(page_buf, sizeof(page_buf), "Page %d of %d", clamped + 1,
                page_count);
  (void)sel.ui.set_label_text(sel.page_label, page_buf);
  const int page_w = gsg::text::measure(page_buf).width;
  (void)sel.ui.set_bounds(sel.page_label,
                          {sel.right_x - page_w, sel.line_y, 0, 0});

  // A step that leads nowhere is not offered.
  (void)sel.ui.set_visible(sel.prev, clamped > 0);
  (void)sel.ui.set_visible(sel.next, clamped + 1 < page_count);

  const int start = clamped * k_country_page_size;
  for (int i = 0; i < k_country_page_size; ++i) {
    const int slot = start + i;
    auto* widget = sel.ui.find(sel.country_buttons[static_cast<std::size_t>(i)]);
    if (!widget) {
      continue;
    }
    if (slot >= 0 && slot < static_cast<int>(matches.size())) {
      const auto& c = choices[matches[static_cast<std::size_t>(slot)]];
      widget->text = c.name.empty() ? c.id : c.name;
      widget->visible = true;
    } else {
      widget->text = "-";
      widget->visible = false;
    }
  }
}

} // namespace gsg::game
