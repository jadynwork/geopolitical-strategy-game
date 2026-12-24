// Main menu and country select screens.
// Split out of src/platform/src/blank_main.cpp (fix log item 27). Portable:
// no Win32 or DirectX, so the pages can be built and drawn on Linux.
#pragma once

#include "gsg/ui/ui.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gsg::game {

constexpr int k_country_page_size = 24;

struct CountryChoice {
  std::string id;
  std::string iso2;
  std::string name;
};

struct MainMenuUi {
  gsg::ui::Ui ui;
  gsg::ui::WidgetId title = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId status = gsg::ui::k_invalid_id;
  /// Back to the game the player left. Only there while one is open.
  gsg::ui::WidgetId resume = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId new_game = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId load_game = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId quit = gsg::ui::k_invalid_id;
};

struct CountrySelectUi {
  gsg::ui::Ui ui;
  gsg::ui::WidgetId title = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId search = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId page_label = gsg::ui::k_invalid_id;
  int line_y = 0;   ///< top of the search and page line
  int left_x = 0;   ///< left edge of the content column
  int right_x = 0;  ///< right edge of the content column
  gsg::ui::WidgetId prev = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId next = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId back = gsg::ui::k_invalid_id;
  std::vector<gsg::ui::WidgetId> country_buttons;
};

  // Title, then a rule under it. Space above the title is kept close to the
  // space under it, so the header does not sit against the card's top edge.
  // Backdrop: a deep navy field with a thin accent bar along the top, behind
  // the card.
  // Status doubles as the place for load or save messages.
  // The main action is drawn in the accent colour.
// `game_open`: a game is still running behind the menu, so it offers Continue.
MainMenuUi build_main_menu(int width, int height, bool game_open = false);

void layout_main_menu(MainMenuUi& menu, int width, int height, bool game_open = false);

  // Rule below the title, above the search and page line.
CountrySelectUi build_country_select(int width, int height);

// Lower-case ASCII copy, for case-blind search.
std::string ascii_lower(std::string text);

// Indices into `choices` whose name or code contains `query`, in roster order.
// An empty query matches everything.
std::vector<std::size_t> match_countries(
    const std::vector<CountryChoice>& choices, const std::string& query);

  // Left: what is typed, or a hint. Right: the page, kept at the right edge.
void refresh_country_page(CountrySelectUi& sel,
                          const std::vector<CountryChoice>& choices,
                          const std::vector<std::size_t>& matches,
                          const std::string& query, int page);

} // namespace gsg::game
