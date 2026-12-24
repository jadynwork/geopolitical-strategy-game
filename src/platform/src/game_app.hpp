#pragma once
// The game window after loading: the main menu, the country list, the play
// screen and the battle layer, with the state they share. Each screen's input
// and drawing lives in its own file (fix log item 27, split out of
// blank_main.cpp):
//   game_app.cpp      setup, the frame loop, picking places on the globe
//   menu_screens.cpp  main menu, country list, new game, load
//   play_screen.cpp   input on the play screen, its pages and pop-ups
//   play_draw.cpp     drawing the play screen and the war-room map
//   battle_layer.cpp  the tactical battle while one is open

#include "gsg/data/loader.hpp"
#include "gsg/text/raster.hpp"
#include "gsg/draw/image.hpp"
#include "gsg/draw/paint.hpp"
#include "gsg/globe/border_overlay.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/controls.hpp"
#include "gsg/globe/ground_view.hpp"
#include "gsg/globe/highlight.hpp"
#include "gsg/globe/map_view.hpp"
#include "gsg/globe/region_shapes.hpp"
#include "gsg/globe/shared_border.hpp"
#include "gsg/globe/mesh.hpp"
#include "gsg/globe/pick.hpp"
#include "gsg/globe/polyline.hpp"
#include "gsg/globe/shade.hpp"
#include "gsg/globe/solar.hpp"
#include "gsg/platform/window.hpp"
#include "gsg/render/globe_gpu.hpp"
#include "gsg/render/renderer.hpp"
#include "gsg/sim/day_runner.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/terrain/synth.hpp"
#include "gsg/terrain/terrain.hpp"
#include "map_render.hpp"
#include "state_overlays.hpp"
#include "region_view.hpp"
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/explain.hpp"
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/laws.hpp"
#include "gsg/sim/macro.hpp"
#include "gsg/sim/politics.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/sim/rules.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/tactical/engagement.hpp"
#include "gsg/tactical/screen.hpp"
#include "gsg/text/utf8.hpp"
#include "gsg/data/statistics.hpp"
#include "gsg/ui/cause_list.hpp"
#include "gsg/ui/stat_label.hpp"
#include "gsg/ui/controls_legend.hpp"
#include "gsg/ui/line_graph.hpp"
#include "gsg/ui/play_hud.hpp"
#include "gsg/ui/sample_history.hpp"
#include "gsg/ui/sim_time.hpp"
#include "gsg/ui/ui.hpp"
#include "gsg/warroom/demo.hpp"
#include "gsg/warroom/warroom.hpp"
#include "gsg/game/play_pages.hpp"
#include "globe_scene.hpp"
#include "startup.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <execution>
#include <exception>
#include <filesystem>
#include <sstream>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg::app {

enum class AppScreen { MainMenu, CountrySelect, Playing };

class GameApp {
 public:
  GameApp(gsg::platform::Window& window, gsg::render::Renderer& renderer,
          std::unique_ptr<StartupData> startup);
  GameApp(const GameApp&) = delete;
  GameApp& operator=(const GameApp&) = delete;

  /// Runs until the window closes.
  int run();

 private:
  using clock = std::chrono::steady_clock;
  using KeyFrame = gsg::platform::KeyFrame;
  using PointerFrame = gsg::platform::PointerFrame;

  // game_app.cpp
  void handle_resize();
  void ensure_adm1_uploaded();
  void attach_forces();
  void clear_highlights();
  void build_highlight(const Outline& outline, gsg::globe::HighlightStyle style,
                       gsg::globe::BorderGeometry& geom,
                       gsg::globe::SelectionHighlight& mesh) const;
  void upload_hl_gpu(bool country, bool region);
  /// Sim region under a screen pixel ("" off the globe or over sea).
  [[nodiscard]] std::string region_at(int x, int y) const;
  /// The place under a screen pixel, or a tiny island a few pixels beside it.
  /// Empty off the globe.
  [[nodiscard]] std::optional<gsg::game::PlaceSelection> place_at(int x, int y) const;
  /// Sim region at a latitude / longitude ("" over sea).
  [[nodiscard]] std::string region_of_latlon(double lat, double lon) const;
  void select_place_at(int px, int py);

  // menu_screens.cpp
  void update_main_menu(const PointerFrame& pointer);
  void update_country_select(const KeyFrame& keys, const PointerFrame& pointer);
  void start_new_game_with_country(const gsg::game::CountryChoice& choice);
  void try_load_game();
  void return_to_menu();
  /// Back from the main menu to the game that was left.
  void resume_game();
  /// "Last saved 1 May 2026", or that the open game was never saved.
  [[nodiscard]] std::string saved_text() const;
  void draw_menus();

  // play_screen.cpp
  void enter_playing();
  void refresh_playing_labels();
  void toggle_decisions_panel();
  void try_save_game();
  void show_country_menu(const std::string& target_id, int mx, int my);
  [[nodiscard]] std::string selected_region() const;
  void refresh_country_menu();
  void finish_offer(std::optional<bool> accept);
  /// True when the rest of the frame is skipped (a battle opened, or the
  /// player left for the menu).
  bool update_playing(const KeyFrame& keys, const PointerFrame& pointer, double dt);
  void play_keys(const KeyFrame& keys);
  void click_play_hud(std::optional<gsg::ui::WidgetId> hit);
  void drag_globe(const PointerFrame& pointer);

  // play_draw.cpp
  void refresh_state_labels();
  [[nodiscard]] std::vector<StateOverlay> state_overlays();
  void refresh_space_backdrop(const gsg::globe::OrbitCamera& cam, bool camera_moved);
  [[nodiscard]] gsg::warroom::MapProjector make_projector();
  void draw_playing(const PointerFrame& pointer);

  // battle_layer.cpp
  [[nodiscard]] float war_time() const;
  void enable_battle_gpu(gsg::tactical::BattleScreen& b);
  void update_battle(const KeyFrame& keys, const PointerFrame& pointer, double dt);

  gsg::platform::Window& window;
  gsg::render::Renderer& renderer;
  std::unique_ptr<StartupData> startup;
  const gsg::game::MapPlaces& places;
  const gsg::globe::BorderGeometry& adm0_geom;
  const gsg::globe::BorderGeometry& adm1_geom;
  const gsg::globe::BorderGeometry& adm0_lod;
  const gsg::globe::BorderGeometry& adm1_lod;
  const gsg::data::WorldData& roster;
  const std::vector<gsg::game::CountryChoice>& country_choices;

  gsg::globe::OrbitCamera camera;
  gsg::globe::BorderOverlayCache adm0_cache;
  gsg::globe::BorderOverlayCache adm1_cache;
  gsg::globe::BorderOverlayCache country_hl_cache;
  gsg::globe::BorderOverlayCache region_hl_cache;
  gsg::globe::BorderGeometry country_hl_geom;
  gsg::globe::BorderGeometry region_hl_geom;
  gsg::globe::SelectionHighlight country_hl_mesh;
  gsg::globe::SelectionHighlight player_hl_mesh;
  gsg::globe::SelectionHighlight region_hl_mesh;
  std::string highlight_iso;
  std::string highlight_region_id;
  bool show_adm1 = false;

  const bool use_gpu;
  bool gpu_adm1_uploaded = false;
  TheaterStream theater_stream;
  LandPatchStream land_stream;
  // Globe (strategic overview) or region (bird's-eye sector map) state.
  RegionView region_view;
  clock::time_point last_camera_keys = clock::now();

  const gsg::game::StatIndex debt_index;
  const gsg::game::StatIndex gdp_pc_index;

  gsg::Simulation sim;
  // States and provinces named in the region view (built on first use and
  // again when the world's region list changes, e.g. after a load).
  std::vector<StateLabel> state_labels;
  std::size_t state_labels_from = 0;
  gsg::ui::SimTimeController sim_time;
  gsg::DayRunner day_runner;

  // Region graph for companies (neighbours, terrain, deposits). Shared by
  // every game started in this window; a missing file leaves companies
  // without movement or income, which the war room reports.
  std::shared_ptr<const gsg::RegionMap> region_map;
  gsg::warroom::WarRoom warroom;
  std::string hover_region;
  const clock::time_point app_start = clock::now();

  AppScreen screen = AppScreen::MainMenu;
  gsg::game::MainMenuUi main_menu;
  gsg::game::CountrySelectUi country_select;
  int country_page = 0;
  std::string country_query;
  std::vector<std::size_t> country_matches;
  std::string menu_status = "Build 1.0";
  // A game is loaded in `sim`, also while the main menu is up.
  bool game_open = false;
  // Its date when it was last saved or loaded.
  std::optional<gsg::CalendarDate> saved_on;
  // X was pressed once; a second press within a few seconds quits.
  std::optional<clock::time_point> quit_asked;
  // Stops the clock once when lenders begin to cut services.
  gsg::game::LenderWatch lender_watch;

  gsg::ui::PlayHud hud;
  gsg::ui::ControlsLegend legend;
  gsg::game::PlayerGraphs player_graphs;
  gsg::game::CausePanels cause_panels;

  std::optional<gsg::game::PlaceSelection> selection;

  gsg::draw::Image framebuffer;
  gsg::draw::Image space_backdrop;
  bool space_backdrop_dirty = true;
  std::int32_t space_year = 0;
  int space_doy = -1;
  clock::time_point space_uploaded{};
  bool dirty = true;
  bool borders_need_refresh = true;
  bool was_primary_down = false;
  std::optional<gsg::globe::Vec3> grab_point;

  // The other side's answer to the last diplomatic action, shown on the
  // status line while the same country stays selected, for 30 days.
  struct DiploReply {
    std::string text;
    std::string target;
    std::uint64_t day = 0;
  } diplo_reply;
  gsg::game::CrisisFocus crisis_focus;
  gsg::game::MarketFocus market_focus;
  gsg::game::IntelFocus intel_focus;
  gsg::game::NuclearFocus nuclear_focus;
  gsg::game::BodiesFocus bodies_focus;
  // Time was running when an offer came in, so it runs on once answered.
  bool resume_after_offer = false;
  int law_hint = -1;  // law row under the pointer; its effects show instead

  // Opaque charcoal panels, quiet edges, amber selection. Defined once
  // on UiTheme so the menu and the in-game column match.
  gsg::draw::UiTheme theme{};
  // Borders between neighbouring states, for the crisis lines, and state
  // outlines for highlights and war damage.
  gsg::globe::SharedBorders shared_borders;
  gsg::globe::RegionShapes region_shapes;

  clock::time_point last_tick = clock::now();

  // Tactical battle layer (second rendering layer). `last_battle_result`
  // holds the outcome of the latest fight until the strategic side applies it.
  std::unique_ptr<gsg::tactical::BattleScreen> battle;
  std::optional<gsg::tactical::EngagementResult> last_battle_result;
  std::uint64_t battle_counter = 0;
  // Engagement the open battle was started for (0 = sample battle).
  std::uint32_t battle_engagement = 0;
  // Fix log item 23: the battle view draws on DX12 when its pipeline
  // builds (real sun shadows, same look as the CPU renderer). The CPU
  // renderer stays as the fallback; GSG_BATTLE_CPU=1 forces it.
  bool battle_gpu_ok = true;
  bool battle_gpu_tried = false;
};

}  // namespace gsg::app
