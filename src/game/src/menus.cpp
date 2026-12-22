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

MainMenuUi build_main_menu(int width, int height) {
  MainMenuUi menu;
  const int card_w = 420;
  const int pad = 24;
  const int cell = gsg::text::cell_height();
  // Title, then a rule under it. Space above the title is kept close to the
  // space under it, so the header does not sit against the card's top edge.
  const int top_pad = 18;
  const int title_cell = gsg::text::cell_height(gsg::ui::k_title_px);
  const int title_band = top_pad + title_cell + 12;
  const int button_h = 40;
  const int pitch = button_h + 12;
  const int first_rel = title_band + 20;
  const int status_rel = first_rel + 2 * pitch + button_h + 22;
  const int card_h = status_rel + cell + pad;
  const int panel_x = std::max(pad, (width - card_w) / 2);
  const int panel_y = std::max(pad, (height - card_h) / 2);
  // Backdrop: a deep navy field with a thin accent bar along the top, behind
  // the card.
  const auto backdrop = menu.ui.add_panel({0, 0, width, height}, 0);
  (void)menu.ui.set_fill(backdrop, 12, 16, 22, 255);
  const auto accent_bar = menu.ui.add_panel({0, 0, width, 4}, 1);
  (void)menu.ui.set_fill(accent_bar, 120, 176, 232, 255);

  (void)menu.ui.add_panel({panel_x, panel_y, card_w, card_h}, 10, title_band);
  menu.title = menu.ui.add_label(panel_x + pad, panel_y + top_pad,
                                 "Geopolitical Strategy Game", 11,
                                 gsg::ui::TextStyle::Title);
  // Status doubles as the place for load or save messages.
  menu.status = menu.ui.add_label(panel_x + pad, panel_y + status_rel,
                                  "Build 1.0", 11, gsg::ui::TextStyle::Muted);
  const int button_w = card_w - pad * 2;
  const int first_y = panel_y + first_rel;
  menu.new_game = menu.ui.add_button(
      {panel_x + pad, first_y, button_w, button_h}, "New Game", 12);
  menu.load_game = menu.ui.add_button(
      {panel_x + pad, first_y + pitch, button_w, button_h}, "Load Game", 12);
  menu.quit = menu.ui.add_button(
      {panel_x + pad, first_y + 2 * pitch, button_w, button_h}, "Quit", 12);
  // The main action is drawn in the accent colour.
  if (auto* start = menu.ui.find(menu.new_game)) {
    start->selected = true;
  }
  return menu;
}

void layout_main_menu(MainMenuUi& menu, int width, int height) {
  menu = build_main_menu(width, height);
}

CountrySelectUi build_country_select(int width, int height) {
  CountrySelectUi sel;
  const int panel_w = 440;
  const int panel_h = 508;
  const int pad = 24;
  const int panel_x = std::max(pad, (width - panel_w) / 2);
  const int panel_y = std::max(pad, (height - panel_h) / 2);
  // Rule below the title, above the search and page line.
  (void)sel.ui.add_panel({panel_x, panel_y, panel_w, panel_h}, 10, 56);
  sel.title = sel.ui.add_label(panel_x + pad, panel_y + pad,
                               "Choose your country", 11,
                               gsg::ui::TextStyle::Title);
  sel.line_y = panel_y + 64;
  sel.left_x = panel_x + pad;
  sel.right_x = panel_x + panel_w - pad;
  sel.search = sel.ui.add_label(sel.left_x, sel.line_y, "", 11,
                                gsg::ui::TextStyle::Muted);
  sel.page_label = sel.ui.add_label(sel.left_x, sel.line_y, "Page 1", 11,
                                    gsg::ui::TextStyle::Muted);
  sel.country_buttons.reserve(static_cast<std::size_t>(k_country_page_size));
  const int list_w = panel_w - pad * 2;
  for (int i = 0; i < k_country_page_size; ++i) {
    const int by = panel_y + 92 + i * 29;
    sel.country_buttons.push_back(
        sel.ui.add_button({panel_x + pad, by, list_w, 25}, "-", 12));
  }
  const int nav_y = panel_y + panel_h - pad - 32;
  sel.prev = sel.ui.add_button({panel_x + pad, nav_y, 100, 32}, "Prev", 12);
  sel.next =
      sel.ui.add_button({panel_x + pad + 108, nav_y, 100, 32}, "Next", 12);
  sel.back = sel.ui.add_button(
      {panel_x + panel_w - pad - 100, nav_y, 100, 32}, "Back", 12);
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
      query.empty() ? std::string("Type a name or code to search")
                    : "Search: " + query + "_   " +
                          std::to_string(matches.size()) + " found";
  (void)sel.ui.set_label_text(sel.search, search_text);
  char page_buf[64];
  std::snprintf(page_buf, sizeof(page_buf), "Page %d / %d", clamped + 1,
                page_count);
  (void)sel.ui.set_label_text(sel.page_label, page_buf);
  const int page_w = gsg::text::measure(page_buf).width;
  (void)sel.ui.set_bounds(sel.page_label,
                          {sel.right_x - page_w, sel.line_y, 0, 0});

  const int start = clamped * k_country_page_size;
  for (int i = 0; i < k_country_page_size; ++i) {
    const int slot = start + i;
    auto* widget = sel.ui.find(sel.country_buttons[static_cast<std::size_t>(i)]);
    if (!widget) {
      continue;
    }
    if (slot >= 0 && slot < static_cast<int>(matches.size())) {
      const auto& c = choices[matches[static_cast<std::size_t>(slot)]];
      char label[96];
      std::snprintf(label, sizeof(label), "%s (%s)", c.name.c_str(),
                    c.id.c_str());
      widget->text = label;
      widget->visible = true;
    } else {
      widget->text = "-";
      widget->visible = false;
    }
  }
}

} // namespace gsg::game
