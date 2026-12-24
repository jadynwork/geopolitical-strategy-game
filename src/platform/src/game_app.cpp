// The game window's setup, frame loop and globe picking (fix log item 27,
// split out of blank_main.cpp). Each screen's input and drawing is in its own
// file; see game_app.hpp.
#include "game_app.hpp"

using namespace gsg::game;

namespace gsg::app {
namespace {

[[nodiscard]] gsg::SimulationConfig paused_config() {
  gsg::SimulationConfig config{};
  config.start_paused = true;
  return config;
}

}  // namespace

GameApp::GameApp(gsg::platform::Window& window_in, gsg::render::Renderer& renderer_in,
                 std::unique_ptr<StartupData> startup_in)
    : window(window_in),
      renderer(renderer_in),
      startup(std::move(startup_in)),
      places(*startup->places),
      adm0_geom(startup->adm0_geom),
      adm1_geom(startup->adm1_geom),
      adm0_lod(startup->adm0_lod),
      adm1_lod(startup->adm1_lod),
      roster(startup->roster),
      country_choices(startup->country_choices),
      use_gpu(renderer.try_init_globe_gpu()),
      theater_stream(startup->terrain, &startup->features, renderer.make_ground_loader()),
      land_stream(startup->terrain, renderer.make_ground_loader()),
      debt_index(load_stat_index(GSG_DEFAULT_WORLD_DIR, "gov_gross_debt_pct_gdp")),
      gdp_pc_index(load_stat_index(GSG_DEFAULT_WORLD_DIR, "gdp_per_capita_usd")),
      sim(paused_config()),
      sim_time(paused_config().start_date),
      main_menu(build_main_menu(window.width(), window.height())),
      country_select(build_country_select(window.width(), window.height())),
      country_matches(match_countries(country_choices, country_query)),
      hud(gsg::ui::build_play_hud(window.width(), window.height())),
      framebuffer(window.width(), window.height()),
      space_backdrop(window.width(), window.height()),
      shared_borders(places.regions()),
      region_shapes(places.regions()) {
  reset_default_camera(camera);
  theater_stream.set_admin(&startup->admin);
  land_stream.set_admin(&startup->admin);
  // Higher-res sphere for the GPU path (transform-only while dragging).
  // Dense enough for the relief displacement of the terrain globe.
  const auto gpu_mesh = gsg::globe::make_uv_sphere(
      gsg::app::k_terrain_sphere_lat, gsg::app::k_terrain_sphere_lon, 1.f);
  if (use_gpu) {
    std::vector<gsg::render::GlobeGpuVertex> verts;
    std::vector<std::uint32_t> indices;
    mesh_to_gpu_sphere(gpu_mesh, verts, indices);
    renderer.upload_globe_sphere(verts, indices);
    border_geometry_to_gpu_lines(adm0_geom, verts, indices, k_gpu_border_radius);
    renderer.upload_globe_borders(verts, indices);
    std::cerr << "GPU globe path enabled\n";
    if (startup->terrain.loaded()) {
      const auto& wc = startup->terrain.world_color();
      const auto& wt = startup->terrain.world_terrain();
      const bool ok =
          renderer.upload_globe_texture(
              gsg::render::GlobeTextureSlot::WorldColor,
              gsg::app::dxgi_format(wc.format), wc.width, wc.height,
              gsg::app::texture_mips(wc)) &&
          renderer.upload_globe_texture(
              gsg::render::GlobeTextureSlot::WorldTerrain,
              gsg::app::dxgi_format(wt.format), wt.width, wt.height,
              gsg::app::texture_mips(wt));
      renderer.upload_globe_patch_grid(gsg::app::k_terrain_patch_cells);
      renderer.upload_globe_prop_meshes();
      std::cerr << (ok ? "GPU terrain globe enabled\n"
                       : "GPU terrain upload failed; plain globe\n");
    }
  } else {
    std::cerr << "GPU globe init failed; using CPU present_rgba fallback\n";
  }

  try {
    region_map = gsg::load_region_map(
        (std::filesystem::path{GSG_DEFAULT_WORLD_DIR} / "region_geo.csv")
            .string());
  } catch (const std::exception& ex) {
    std::cerr << "Companies: " << ex.what() << '\n';
  }

  refresh_country_page(country_select, country_choices, country_matches,
                       country_query, country_page);
  gsg::ui::build_controls_legend(hud.ui, legend, window.width(),
                                 window.height());
  layout_playing_legend(hud, legend, window.width(), window.height());
  player_graphs = make_player_graphs();
  for (auto& graph : player_graphs) {
    graph.panel = hud.ui.add_panel({0, 0, 0, 0}, 20);
    graph.label =
        hud.ui.add_label(0, 0, graph.name, 21, gsg::ui::TextStyle::Muted);
  }
  cause_panels = make_cause_panels(hud.ui);
}

int GameApp::run() {
  while (window.pump_events()) {
    const auto now = clock::now();
    const double dt =
        std::chrono::duration<double>(now - last_tick).count();
    last_tick = now;
    handle_resize();

    window.set_text_input(screen == AppScreen::CountrySelect);
    const auto keys = window.consume_keys();
    const auto pointer = window.consume_pointer();

    constexpr auto k_quit_window = std::chrono::seconds(5);
    if (keys.had_input && keys.quit && !battle) {
      // One stray key press must not cost the player the game.
      if (screen != AppScreen::Playing || (quit_asked && now - *quit_asked < k_quit_window)) {
        window.request_close();
      } else {
        quit_asked = now;
        gsg::ui::set_prompt(hud, "Press X again to quit", saved_text());
        dirty = true;
      }
    }
    if (quit_asked && now - *quit_asked >= k_quit_window) {
      quit_asked.reset();
      gsg::ui::set_prompt(hud, "", "");
      dirty = true;
    }

    // Tactical battle layer: while a battle is open it owns input and the
    // whole frame, and strategic time stands still.
    if (battle) {
      update_battle(keys, pointer, dt);
      continue;
    }

    if (screen == AppScreen::MainMenu) {
      update_main_menu(pointer);
    } else if (screen == AppScreen::CountrySelect) {
      update_country_select(keys, pointer);
    } else if (screen == AppScreen::Playing && update_playing(keys, pointer, dt)) {
      continue;
    }

    {
      // Held camera keys: arrows pan, [ ] turn, Page Up / Down tilt.
      const auto now = clock::now();
      const float dt = std::chrono::duration<float>(now - last_camera_keys).count();
      last_camera_keys = now;
      if (screen == AppScreen::Playing && hud.tab == gsg::ui::PlayTab::Globe &&
          region_view.on_keys(camera, window.held_keys(), dt, window.height())) {
        dirty = true;
        borders_need_refresh = true;
      }
    }

    if (window.is_minimized()) {
      continue;
    }

    if (screen == AppScreen::MainMenu || screen == AppScreen::CountrySelect) {
      draw_menus();
      continue;
    }
    if (dirty && screen == AppScreen::Playing) {
      draw_playing(pointer);
    }
  }
  return 0;
}

void GameApp::handle_resize() {
  if (!window.consume_resize() || window.is_minimized()) {
    return;
  }
  renderer.resize(window.width(), window.height());
  framebuffer = gsg::draw::Image(window.width(), window.height());
  space_backdrop_dirty = true;
  if (screen == AppScreen::MainMenu) {
    layout_main_menu(main_menu, window.width(), window.height(), game_open);
    (void)main_menu.ui.set_label_text(main_menu.status, menu_status);
  } else if (screen == AppScreen::CountrySelect) {
    country_select = build_country_select(window.width(), window.height());
    refresh_country_page(country_select, country_choices, country_matches,
                         country_query, country_page);
  }
  gsg::ui::layout_play_hud(hud, window.width(), window.height());
  layout_playing_legend(hud, legend, window.width(), window.height());
  dirty = true;
  borders_need_refresh = true;
}

// State/province borders (the sim regions) show in the region view.
void GameApp::ensure_adm1_uploaded() {
  if (use_gpu && !gpu_adm1_uploaded) {
    std::vector<gsg::render::GlobeGpuVertex> verts;
    std::vector<std::uint32_t> indices;
    border_geometry_to_gpu_lines(startup->adm1_geom, verts, indices,
                                 k_gpu_border_radius);
    renderer.upload_globe_adm1(verts, indices);
    gpu_adm1_uploaded = true;
  }
}

void GameApp::attach_forces() {
  if (region_map) {
    sim.world().forces().set_map(region_map);
  }
  // The player chooses Fight / Auto-resolve on the engagement card.
  sim.world().forces().set_auto_resolve_player(false);
  // One combat rule set (design doc): AI fights, the Auto-resolve button
  // and the war room's estimate all run the headless tactical battle,
  // the same rules as a fight the player commands. Loading a save
  // replaces the world, so this is set again on every attach.
  sim.world().forces().set_resolver([map = region_map](const gsg::EngagementInput& in) {
    const auto setup = to_battle_setup(in, map ? map->find(in.region) : nullptr);
    auto out = to_outcome(gsg::tactical::auto_resolve(setup));
    out.played_manually = false;
    return out;
  });
}

void GameApp::clear_highlights() {
  highlight_iso.clear();
  highlight_region_id.clear();
  country_hl_geom = {};
  region_hl_geom = {};
  country_hl_mesh = {};
  region_hl_mesh = {};
  country_hl_cache = {};
  region_hl_cache = {};
  if (use_gpu) {
    renderer.clear_globe_country_hl();
    renderer.clear_globe_region_hl();
    renderer.clear_globe_country_fill();
    renderer.clear_globe_region_fill();
  }
}

// The CPU path strokes the rings; the graphics card draws the mesh's edges.
void GameApp::build_highlight(const Outline& outline, gsg::globe::HighlightStyle style,
                              gsg::globe::BorderGeometry& geom,
                              gsg::globe::SelectionHighlight& mesh) const {
  style.ribbon = false;
  mesh = gsg::globe::build_selection_highlight(outline, style);
  geom = use_gpu ? gsg::globe::BorderGeometry{}
                 : gsg::globe::build_border_geometry(outline, 1.f);
}

void GameApp::upload_hl_gpu(bool country, bool region) {
  if (!use_gpu) {
    return;
  }
  if (country) {
    upload_selection_highlight(renderer, country_hl_mesh, true);
  }
  if (region) {
    upload_selection_highlight(renderer, region_hl_mesh, false);
  }
}

std::optional<PlaceSelection> GameApp::place_at(int x, int y) const {
  const auto pick = [&](int px, int py) {
    return gsg::globe::pick_globe(camera, px, py, window.width(), window.height(), 1.f);
  };
  const auto hit = pick(x, y);
  if (!hit) {
    return std::nullopt;
  }
  PlaceSelection sel;
  sel.hit = *hit;
  // How wide a pixel is here, over ten of them. Near the edge of the globe that
  // is more one way than the other, and the shorter way counts.
  constexpr double k_span_px = 10.0;
  constexpr double k_globe_km = 6371.0;
  const int step = std::max(
      1, static_cast<int>(std::lround(
             k_span_px * gsg::ui::scale_for_window(window.width(), window.height()))));
  double span_km = 0.0;
  const std::pair<int, int> ways[] = {{step, 0}, {-step, 0}, {0, step}, {0, -step}};
  for (const auto& [dx, dy] : ways) {
    if (const auto beside = pick(x + dx, y + dy)) {
      const double km = k_globe_km * gsg::globe::length(beside->point - hit->point);
      span_km = span_km > 0.0 ? std::min(span_km, km) : km;
    }
  }
  // From far away an island can be a pixel wide, so a click close to it counts.
  auto picked =
      places.pick(hit->latitude_deg, hit->longitude_deg, span_km / k_span_px);
  if (picked.latitude_deg != hit->latitude_deg || picked.longitude_deg != hit->longitude_deg) {
    sel.hit.latitude_deg = static_cast<float>(picked.latitude_deg);
    sel.hit.longitude_deg = static_cast<float>(picked.longitude_deg);
    sel.hit.point =
        gsg::globe::lat_lon_to_unit(sel.hit.latitude_deg, sel.hit.longitude_deg);
  }
  sel.place = std::move(picked.place);
  return sel;
}

std::string GameApp::region_at(int x, int y) const {
  const auto found = place_at(x, y);
  return found ? found->place.region_id : std::string();
}

std::string GameApp::region_of_latlon(double lat, double lon) const {
  return places.at(lat, lon).region_id;
}

// Select the country (and region) under a screen pixel: highlight it
// and show it in the country card. Off the globe clears the selection.
void GameApp::select_place_at(int px, int py) {
  if (auto found = place_at(px, py)) {
    selection = std::move(found);

    if (selection->place.found && !selection->place.iso.empty()) {
      const bool country_changed =
          selection->place.iso != highlight_iso;
      bool region_changed = false;
      if (country_changed) {
        highlight_iso = selection->place.iso;
        // The player's own country keeps its green layer; the target
        // layer stays empty so no orange covers it.
        const bool own = highlight_iso == sim.world().player_country();
        build_highlight(own ? Outline{} : country_highlight_outline(*startup, highlight_iso),
                        gsg::globe::country_highlight_style(), country_hl_geom,
                        country_hl_mesh);
        country_hl_cache = {};
      }
      if (selection->place.has_region &&
          !selection->place.region_id.empty()) {
        if (country_changed ||
            selection->place.region_id != highlight_region_id) {
          highlight_region_id = selection->place.region_id;
          build_highlight(region_highlight_outline(*startup, highlight_region_id),
                          gsg::globe::region_highlight_style(), region_hl_geom,
                          region_hl_mesh);
          region_hl_cache = {};
          region_changed = true;
        }
      } else {
        if (!highlight_region_id.empty()) {
          region_changed = true;
        }
        highlight_region_id.clear();
        region_hl_geom = {};
        region_hl_mesh = {};
        region_hl_cache = {};
      }
      upload_hl_gpu(country_changed, region_changed || country_changed);
    } else {
      clear_highlights();
    }
  } else {
    selection = std::nullopt;
    clear_highlights();
  }
  dirty = true;
  borders_need_refresh = true;
}

}  // namespace gsg::app
