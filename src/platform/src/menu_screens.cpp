// The main menu and the country list: starting a new game or loading one
// (fix log item 27, split out of blank_main.cpp).
#include "game_app.hpp"

using namespace gsg::game;

namespace gsg::app {

void GameApp::update_main_menu(const PointerFrame& pointer) {
  const bool primary_down = pointer.primary_down;
  gsg::ui::PointerInput pin{pointer.x, pointer.y, primary_down};
  main_menu.ui.update(pin);
  if (pointer.click) {
    const auto hit =
        main_menu.ui.hit_test(pointer.click_x, pointer.click_y);
    if (game_open && hit == main_menu.resume) {
      resume_game();
    } else if (hit == main_menu.new_game) {
      screen = AppScreen::CountrySelect;
      country_page = 0;
      country_query.clear();
      country_matches = match_countries(country_choices, country_query);
      country_select =
          build_country_select(window.width(), window.height());
      refresh_country_page(country_select, country_choices, country_matches,
                           country_query, country_page);
      dirty = true;
    } else if (hit == main_menu.load_game) {
      try_load_game();
    } else if (hit == main_menu.quit) {
      window.request_close();
    }
  }
  dirty = true;
}

void GameApp::update_country_select(const KeyFrame& keys, const PointerFrame& pointer) {
  const bool primary_down = pointer.primary_down;
  // Typed letters filter the list. Backspace removes one, Enter starts
  // the first match, and Escape clears the search before going back.
  bool search_changed = false;
  for (const char c : window.consume_typed_text()) {
    if (c == '\b') {
      if (!country_query.empty()) {
        country_query.pop_back();
        search_changed = true;
      }
    } else if (c == '\r') {
      if (!country_matches.empty()) {
        start_new_game_with_country(
            country_choices[country_matches.front()]);
      }
    } else if (country_query.size() < 20) {
      country_query.push_back(c);
      search_changed = true;
    }
  }
  if (keys.menu_back && !country_query.empty()) {
    country_query.clear();
    search_changed = true;
  } else if (keys.menu_back) {
    return_to_menu();
  }
  if (search_changed) {
    country_matches = match_countries(country_choices, country_query);
    country_page = 0;
    refresh_country_page(country_select, country_choices, country_matches,
                         country_query, country_page);
    dirty = true;
  }
  gsg::ui::PointerInput pin{pointer.x, pointer.y, primary_down};
  country_select.ui.update(pin);
  if (pointer.click) {
    const auto hit =
        country_select.ui.hit_test(pointer.click_x, pointer.click_y);
    const int page_count = std::max(
        1, (static_cast<int>(country_matches.size()) +
            k_country_page_size - 1) /
               k_country_page_size);
    if (hit == country_select.back) {
      return_to_menu();
    } else if (hit == country_select.prev) {
      country_page = std::max(0, country_page - 1);
      refresh_country_page(country_select, country_choices, country_matches,
                           country_query, country_page);
      dirty = true;
    } else if (hit == country_select.next) {
      country_page = std::min(page_count - 1, country_page + 1);
      refresh_country_page(country_select, country_choices, country_matches,
                           country_query, country_page);
      dirty = true;
    } else {
      for (std::size_t i = 0; i < country_select.country_buttons.size();
           ++i) {
        if (hit != country_select.country_buttons[i]) {
          continue;
        }
        const int idx = country_page * k_country_page_size +
                        static_cast<int>(i);
        if (idx >= 0 && idx < static_cast<int>(country_matches.size())) {
          start_new_game_with_country(
              country_choices[country_matches[static_cast<std::size_t>(idx)]]);
        }
        break;
      }
    }
  }
  dirty = true;
}

namespace {

/// The sourced statistics; empty when the file is missing or damaged.
[[nodiscard]] std::vector<gsg::data::StatRow> load_stat_rows() {
  std::string error;
  auto rows = gsg::data::load_statistics_file(
      (std::filesystem::path{GSG_DEFAULT_WORLD_DIR}.parent_path() / "statistics" /
       "indicators.csv")
          .string(),
      error);
  if (!error.empty()) {
    rows.clear();
  }
  return rows;
}

}  // namespace

void GameApp::start_new_game_with_country(const CountryChoice& choice) {
  gsg::SimulationConfig cfg{};
  cfg.start_paused = true;
  game_open = false;
  saved_on.reset();
  sim = gsg::Simulation{cfg};
  sim.load_world_data(roster);
  {
    // Sourced statistics seed the external sector (trade, exchange rate,
    // reserves; economy stage 5). Optional: without the file, no country
    // trades through that model.
    const auto stat_rows = load_stat_rows();
    if (!stat_rows.empty()) {
      (void)sim.world().seed_external_sector(stat_rows);
    }
    // Program levels start neutral even without the pack; sourced research
    // overrides where the pack has it (D-017).
    (void)sim.world().seed_starting_programs(stat_rows);
  }
  if (!sim.world().set_player_country(choice.id)) {
    menu_status = "Could not set player country.";
    screen = AppScreen::MainMenu;
    layout_main_menu(main_menu, window.width(), window.height(), game_open);
    (void)main_menu.ui.set_label_text(main_menu.status, menu_status);
    dirty = true;
    return;
  }
  attach_forces();
  if (region_map) {
    // Farmland and deposits decide who is short of what (D-059).
    (void)sim.world().seed_goods_output(*region_map);
  }
  gsg::seed_starting_forces(sim.world());
  sim_time = gsg::ui::SimTimeController(cfg.start_date);
  enter_playing();
}

void GameApp::try_load_game() {
  if (!save_exists()) {
    menu_status = "No save file found (gsg_save.txt).";
    (void)main_menu.ui.set_label_text(main_menu.status, menu_status);
    dirty = true;
    return;
  }
  try {
    gsg::SimulationConfig cfg{};
    cfg.start_paused = true;
    // Loaded beside the open game, so a bad file does not cost the player it.
    gsg::Simulation loaded{cfg};
    gsg::load_simulation(loaded, k_save_path);
    if (loaded.world().player_country().empty()) {
      menu_status = "Save has no player country.";
      (void)main_menu.ui.set_label_text(main_menu.status, menu_status);
      dirty = true;
      return;
    }
    sim = std::move(loaded);
    attach_forces();
    // A save from an earlier build gets what the game has gained since.
    (void)sim.world().fill_in_older_save(roster, load_stat_rows(), region_map.get());
    saved_on = sim.clock().current_date();
    enter_playing();
  } catch (const std::exception& ex) {
    menu_status = std::string("Load failed: ") + ex.what();
    if (menu_status.size() > 48) {
      menu_status.resize(48);
    }
    (void)main_menu.ui.set_label_text(main_menu.status, menu_status);
    dirty = true;
  }
}

std::string GameApp::saved_text() const {
  return saved_on ? "Last saved " + format_date(*saved_on) : "This game is not saved";
}

void GameApp::resume_game() {
  screen = AppScreen::Playing;
  const auto& player_id = sim.world().player_country();
  if (const auto center = country_center_direction(places, player_id)) {
    selection = player_selection(*center, player_id, sim.world());
  }
  space_backdrop_dirty = true;
  borders_need_refresh = true;
  dirty = true;
}

void GameApp::return_to_menu() {
  day_runner.abandon();
  screen = AppScreen::MainMenu;
  quit_asked.reset();
  gsg::ui::set_prompt(hud, "", "");
  // The game waits behind the menu; Continue goes back to it.
  sim_time.pause();
  menu_status = game_open ? saved_text() : "Build 1.0";
  layout_main_menu(main_menu, window.width(), window.height(), game_open);
  (void)main_menu.ui.set_label_text(main_menu.status, menu_status);
  selection = std::nullopt;
  grab_point.reset();
  was_primary_down = false;
  gsg::ui::set_play_tab(hud, gsg::ui::PlayTab::Globe);
  clear_highlights();
  dirty = true;
}

void GameApp::draw_menus() {
  framebuffer.clear(gsg::draw::Rgba{18, 22, 28, 255});
  if (screen == AppScreen::MainMenu) {
    gsg::draw::paint_ui(framebuffer, main_menu.ui, theme);
  } else {
    gsg::draw::paint_ui(framebuffer, country_select.ui, theme);
  }
  renderer.present_rgba(framebuffer.bytes().data(), framebuffer.width(),
                        framebuffer.height());
  dirty = false;
}

}  // namespace gsg::app
