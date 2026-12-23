// Drawing the play screen: the globe (GPU or CPU), the region view's labels
// and overlays, the war-room map and the HUD (fix log item 27, split out of
// blank_main.cpp).
#include "game_app.hpp"

using namespace gsg::game;

namespace gsg::app {

void GameApp::refresh_state_labels() {
  const auto& regions = sim.world().regions();
  if (!state_labels.empty() && state_labels_from == regions.size()) {
    return;
  }
  state_labels.clear();
  state_labels_from = regions.size();
  const auto& rmap = sim.world().forces().map();
  if (!rmap) {
    return;
  }
  for (const auto& r : regions) {
    if (const auto* g = rmap->find(r.id)) {
      state_labels.push_back({r.id, r.name, g->lat, g->lon, g->area_km2});
    }
  }
}

// War damage and tired companies marked on the states of the region view.
// Only the player's own companies are counted.
std::vector<StateOverlay> GameApp::state_overlays() {
  std::vector<gsg::app::StateOverlay> out;
  const auto& world = sim.world();
  const auto& rmap = world.forces().map();
  if (!rmap) {
    return out;
  }
  std::unordered_map<std::string_view, int> tired;
  for (const auto& co : world.forces().companies()) {
    if (co.owner == world.player_country() && gsg::needs_rotation(co)) {
      ++tired[co.region];
    }
  }
  for (const auto& r : world.regions()) {
    const auto t = tired.find(r.id);
    const int need_rest = t == tired.end() ? 0 : t->second;
    if (r.war_damage < gsg::app::k_overlay_min_damage && need_rest == 0) {
      continue;
    }
    if (const auto* g = rmap->find(r.id)) {
      const auto outline = grouped.outlines.find(r.id);
      out.push_back({g->lat, g->lon, g->area_km2, r.war_damage, need_rest,
                     outline == grouped.outlines.end() ? nullptr : &outline->second});
    }
  }
  return out;
}

void GameApp::refresh_space_backdrop(const gsg::globe::OrbitCamera& cam, bool camera_moved) {
  const auto& date = sim_time.clock().current_date();
  const int doy =
      gsg::globe::day_of_year(date.year, date.month, date.day);
  const bool date_changed =
      date.year != space_year || doy != space_doy || space_backdrop_dirty;
  const bool size_changed = space_backdrop.width() != window.width() ||
                            space_backdrop.height() != window.height();

  if (use_gpu) {
    // World-space GPU meshes: rebuild only when the date (or first load)
    // changes. Camera orbit/zoom updates viewProj each frame - no
    // screen-space underlay, so drag stays transform-only. Every upload
    // waits for the graphics card, so while days fly past the planets move
    // twice a second, not with each day.
    const auto now = std::chrono::steady_clock::now();
    if (space_backdrop_dirty ||
        (date_changed && now - space_uploaded >= std::chrono::milliseconds(500))) {
      upload_space_backdrop_gpu(renderer, date.year, doy);
      space_uploaded = now;
      space_year = date.year;
      space_doy = doy;
      space_backdrop_dirty = false;
    }
    return;
  }

  // CPU path: reproject the world-space backdrop whenever the camera or
  // date moves so stars/planets slide with the orbit.
  if (!date_changed && !camera_moved && !size_changed) {
    return;
  }
  space_backdrop = gsg::draw::Image(window.width(), window.height());
  gsg::globe::draw_space_backdrop(space_backdrop, cam, date.year, doy);
  space_year = date.year;
  space_doy = doy;
  space_backdrop_dirty = false;
}

// Latitude / longitude to screen for the war-room overlay: the camera's
// view-projection plus a front-face test on the unit globe.
gsg::warroom::MapProjector GameApp::make_projector() {
  gsg::warroom::MapProjector proj;
  const int w = framebuffer.width();
  const int h = framebuffer.height();
  // Markers sit on the displaced terrain, as the map draws it.
  gsg::globe::SurfaceHeightFn height_fn;
  if (startup->terrain.loaded()) {
    const auto* terrain = &startup->terrain;
    height_fn = [terrain](double lat, double lon, float exaggeration) {
      return terrain->displacement_units(lat, lon, exaggeration);
    };
  }
  const auto cam = camera;
  proj.project = [cam, w, h, height_fn](double lat, double lon, float& x,
                                        float& y) {
    return gsg::globe::project_lat_lon(cam, w, h, lat, lon, x, y,
                                       height_fn);
  };
  proj.region_outline = [cam, w, h, height_fn, &grouped = grouped](
                            const std::string& region) {
    std::vector<std::vector<gsg::tacmap::Pt>> rings;
    const auto it = grouped.outlines.find(region);
    if (it == grouped.outlines.end()) {
      return rings;
    }
    for (const auto& ring : it->second) {
      const std::size_t n = ring.points.size();
      if (n < 3) {
        continue;
      }
      // At most ~240 points per ring: enough for a highlight.
      const std::size_t step = std::max<std::size_t>(1, n / 240);
      std::vector<gsg::tacmap::Pt> pts;
      bool ok = true;
      for (std::size_t i = 0; i < n && ok; i += step) {
        // Off-screen points still count (a big state runs past the
        // edges); only points past the horizon drop the ring.
        float px = std::numeric_limits<float>::quiet_NaN();
        float py = px;
        (void)gsg::globe::project_lat_lon(
            cam, w, h, ring.points[i].latitude_deg,
            ring.points[i].longitude_deg, px, py, height_fn);
        ok = std::isfinite(px) && std::isfinite(py) &&
             std::fabs(px) < 4.f * static_cast<float>(w) &&
             std::fabs(py) < 4.f * static_cast<float>(h);
        pts.push_back({px, py});
      }
      if (ok && pts.size() >= 3) {
        rings.push_back(std::move(pts));
      }
    }
    return rings;
  };
  const bool coarse = gsg::globe::map_altitude(cam) > gsg::globe::k_coarse_border_altitude;
  proj.shared_border = [&shared_borders = shared_borders, coarse](const std::string& a, const std::string& b) {
    return gsg::globe::to_lat_lon_pairs(shared_borders.between(a, b, coarse));
  };
  // Region view: companies stand on their state or province (the sim
  // region) at every zoom; moves and fights go state to state.
  if (region_view.active()) {
    // Up close the state's centre is often off screen: its companies
    // and fights gather near the middle of the view instead, on a
    // coarse grid so they do not slide with every small pan.
    const double focus_lat = region_view.center_lat();
    const double focus_lon = region_view.center_lon();
    const std::string focus_region = region_of_latlon(focus_lat, focus_lon);
    const double cell =
        std::max(0.02, static_cast<double>(gsg::globe::map_altitude(camera)) * 57.2958 * 0.5);
    proj.anchor = [cam, w, h, height_fn, focus_region, focus_lat, focus_lon, cell](
                      const std::string& region, double& lat, double& lon) {
      float x = 0.f;
      float y = 0.f;
      if (gsg::globe::project_lat_lon(cam, w, h, lat, lon, x, y, height_fn) &&
          x > 0.1f * w && x < 0.9f * w && y > 0.15f * h && y < 0.9f * h) {
        return false;
      }
      if (region.empty() || region != focus_region) {
        return false;
      }
      lat = (std::floor(focus_lat / cell) + 0.5) * cell;
      lon = (std::floor(focus_lon / cell) + 0.5) * cell;
      return true;
    };
  }
  // 0 at the whole-globe view, 1 at the closest regional zoom.
  proj.detail = gsg::globe::map_detail(camera);
  // Region view: full badges per state.
  proj.region_view = region_view.active();
  return proj;
}

void GameApp::draw_playing(const PointerFrame& pointer) {
  const bool primary_down = pointer.primary_down;
  const bool interactive = primary_down && pointer.dragging;
  refresh_space_backdrop(camera, /*camera_moved=*/true);

  // Diplomacy keeps the globe, because a target is picked on it. The
  // Policy, Military and Trade pages cover the window without it.
  if (hud.tab != gsg::ui::PlayTab::Globe &&
      hud.tab != gsg::ui::PlayTab::Diplomacy) {
    // The borders are redrawn when the globe comes back.
    framebuffer.clear(gsg::draw::Rgba{18, 22, 28, 255});
    refresh_playing_labels();
    show_page_charts(hud, player_graphs, cause_panels,
                     framebuffer.width());
    gsg::draw::paint_ui(framebuffer, hud.ui, theme);
    draw_player_graphs(framebuffer, hud.ui, player_graphs);
    renderer.present_rgba(framebuffer.bytes().data(), framebuffer.width(),
                          framebuffer.height());
    borders_need_refresh = true;
  } else if (use_gpu) {
    framebuffer.clear(gsg::draw::Rgba{0, 0, 0, 0});
    // Map camera: tilt and clip planes for this zoom, then stream the
    // nearest theater's imagery when zoomed in close.
    gsg::app::prepare_map_camera(camera, &startup->terrain);
    region_view.update(camera);
    if (region_view.active()) {
      const auto place = border_index.query(region_view.center_lat(),
                                            region_view.center_lon());
      std::string name;
      if (place.found) {
        name = place.region_name.empty()
                   ? place.country_name
                   : place.region_name + ", " + place.country_name;
      }
      region_view.set_place(std::move(name));
    }
    // Close-up theater imagery belongs to the region view.
    const gsg::terrain::Theater* theater =
        region_view.active() ? theater_stream.update(camera) : nullptr;
    region_view.set_theater(theater);
    if (theater && theater->id != uploaded_theater) {
      renderer.upload_globe_texture(
          gsg::render::GlobeTextureSlot::TheaterColor,
          gsg::app::dxgi_format(theater->color.format),
          theater->color.width, theater->color.height,
          gsg::app::texture_mips(theater->color));
      renderer.upload_globe_texture(
          gsg::render::GlobeTextureSlot::TheaterHeight,
          gsg::app::dxgi_format(theater->height.format),
          theater->height.width, theater->height.height,
          gsg::app::texture_mips(theater->height));
      std::uint32_t buildings = 0;
      const auto props = gsg::app::prop_instances(*theater, buildings);
      renderer.upload_globe_props(props, buildings);
      uploaded_theater = theater->id;
    }
    const float map_aspect = static_cast<float>(window.width()) /
                             static_cast<float>(window.height());
    auto constants = make_globe_constants(camera, map_aspect);
    gsg::app::apply_map_constants(constants, camera, &startup->terrain,
                                  theater);
    // Coastlines from the borders under the camera (built in the
    // background; the frame keeps redrawing until it is in).
    if (const auto* lp = land_stream.update(camera)) {
      const auto mips = gsg::app::land_patch_mips(*lp);
      renderer.upload_globe_texture(gsg::render::GlobeTextureSlot::LandPatch,
                                    DXGI_FORMAT_R8G8B8A8_UNORM, lp->size, lp->size, mips);
      std::vector<gsg::render::GlobeGpuColorVertex> state_verts;
      std::vector<std::uint32_t> state_indices;
      gsg::app::build_state_lines(*lp, state_verts, state_indices);
      renderer.upload_globe_state_lines(state_verts, state_indices);
    }
    land_stream.apply(constants, camera);
    // State and province lines in the region view, at every zoom.
    constants.state_lines_alpha =
        region_view.active() && constants.land_on ? 1.f : 0.f;
    constants.region_mode = region_view.active();
    if (region_view.active()) {
      refresh_state_labels();
      gsg::app::draw_state_overlays(
          framebuffer, camera, state_overlays(), constants.sector_alpha,
          [&terrain = startup->terrain](double lat, double lon, float ex) {
            return terrain.loaded() ? terrain.displacement_units(lat, lon, ex) : 0.f;
          });
      gsg::app::draw_state_labels(framebuffer, camera, startup->terrain, state_labels,
                                  highlight_region_id, constants.sector_alpha);
    }
    region_view.draw_overlay(framebuffer);
    if (selection) {
      const float aspect = static_cast<float>(framebuffer.width()) /
                           static_cast<float>(framebuffer.height());
      const auto vp = camera.view_projection_matrix(aspect);
      float px = 0.f;
      float py = 0.f;
      if (gsg::globe::project_to_pixel(vp, selection->hit.point,
                                       framebuffer.width(),
                                       framebuffer.height(), px, py)) {
        draw_marker(framebuffer, static_cast<int>(std::lround(px)),
                    static_cast<int>(std::lround(py)),
                    gsg::draw::Rgba{255, 80, 80, 255});
      }
    }

    refresh_playing_labels();
    show_page_charts(hud, player_graphs, cause_panels,
                     framebuffer.width());
    const bool war_layer = hud.tab == gsg::ui::PlayTab::Globe;
    if (war_layer) {
      warroom.paint_map(framebuffer, sim.world(), make_projector(),
                        war_time());
    }
    gsg::draw::paint_ui(framebuffer, hud.ui, theme);
    draw_player_graphs(framebuffer, hud.ui, player_graphs);
    // A pop-up takes the war room cards' place while it is open.
    if (war_layer && !hud.country_menu.open && !hud.decision.open) {
      warroom.paint_panels(framebuffer, sim.world());
    }

    renderer.present_globe(constants, show_adm1 && gpu_adm1_uploaded,
                           framebuffer.bytes().data(),
                           framebuffer.width(), framebuffer.height());
    borders_need_refresh = false;
  } else {
    const bool update_borders = borders_need_refresh;
    const gsg::globe::BorderGeometry* chl =
        country_hl_geom.rings.empty() ? nullptr : &country_hl_geom;
    const gsg::globe::BorderGeometry* rhl =
        region_hl_geom.rings.empty() ? nullptr : &region_hl_geom;
    redraw_scene(framebuffer, camera, space_backdrop, adm0_geom, adm0_lod,
                 adm0_cache, adm1_geom, adm1_lod, adm1_cache, chl,
                 country_hl_cache, &country_hl_mesh, &player_hl_mesh, rhl,
                 region_hl_cache,
                 &region_hl_mesh, show_adm1, update_borders, interactive,
                 nullptr, selection);
    refresh_playing_labels();
    show_page_charts(hud, player_graphs, cause_panels,
                     framebuffer.width());
    const bool war_layer = hud.tab == gsg::ui::PlayTab::Globe;
    if (war_layer) {
      warroom.paint_map(framebuffer, sim.world(), make_projector(),
                        war_time());
    }
    gsg::draw::paint_ui(framebuffer, hud.ui, theme);
    draw_player_graphs(framebuffer, hud.ui, player_graphs);
    // A pop-up takes the war room cards' place while it is open.
    if (war_layer && !hud.country_menu.open && !hud.decision.open) {
      warroom.paint_panels(framebuffer, sim.world());
    }
    if (update_borders) {
      borders_need_refresh = false;
    }
    renderer.present_rgba(framebuffer.bytes().data(), framebuffer.width(),
                          framebuffer.height());
  }
  dirty = false;
  // Pulsing selection, marching dashes and the contact marker animate
  // while something is selected or contested (GPU path only: the CPU
  // fallback redraws the whole globe per frame).
  if (use_gpu && hud.tab == gsg::ui::PlayTab::Globe &&
      (warroom.selected_company() != 0 ||
       warroom.wants_pause(sim.world()) ||
       !sim.world().forces().engagements().empty())) {
    dirty = true;
  }
  // Keep drawing while detail for the spot under the camera is still
  // building, so it pops in as soon as it is ready.
  if (use_gpu && screen == AppScreen::Playing &&
      (land_stream.busy() || (region_view.active() && theater_stream.busy()))) {
    dirty = true;
  }
}

}  // namespace gsg::app
