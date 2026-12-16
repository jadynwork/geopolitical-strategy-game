#include "gsg/borders/borders.hpp"
#include "gsg/borders/lookup.hpp"
#include "gsg/draw/image.hpp"
#include "gsg/draw/paint.hpp"
#include "gsg/globe/border_overlay.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/controls.hpp"
#include "gsg/globe/mesh.hpp"
#include "gsg/globe/pick.hpp"
#include "gsg/globe/shade.hpp"
#include "gsg/globe/solar.hpp"
#include "gsg/platform/window.hpp"
#include "gsg/render/globe_gpu.hpp"
#include "gsg/render/renderer.hpp"
#include "gsg/ui/controls_legend.hpp"
#include "gsg/ui/sim_time.hpp"
#include "gsg/ui/ui.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>
#include <iostream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#ifndef GSG_BORDERS_MANIFEST
#error "GSG_BORDERS_MANIFEST must be set to the border manifest path"
#endif

namespace {

constexpr gsg::draw::Rgba k_adm0_color{230, 235, 245, 255};
constexpr gsg::draw::Rgba k_adm1_color{130, 145, 160, 255};
/// Selected-country outline: warm amber, thicker than normal ADM0.
constexpr gsg::draw::Rgba k_country_hl_color{255, 196, 64, 255};
/// Selected-region outline: cool cyan, distinct from amber and normal borders.
constexpr gsg::draw::Rgba k_region_hl_color{64, 210, 230, 255};
constexpr int k_adm0_stroke = 2;
constexpr int k_adm1_stroke = 1;
constexpr int k_country_hl_stroke = 3;
constexpr int k_region_hl_stroke = 2;

struct PlaceSelection {
  gsg::globe::GlobeHit hit{};
  gsg::borders::LookupResult place{};
};

[[nodiscard]] std::string display_or_id(const std::string& name,
                                        const std::string& id) {
  if (!name.empty()) {
    return name;
  }
  if (!id.empty()) {
    return id;
  }
  return "(unknown)";
}

[[nodiscard]] std::string country_status_text(
    const gsg::borders::LookupResult& place) {
  if (!place.found) {
    return "Ocean";
  }
  return display_or_id(place.country_name, place.iso);
}

[[nodiscard]] std::string region_status_text(
    const gsg::borders::LookupResult& place) {
  if (!place.found) {
    return "—";
  }
  if (!place.has_region) {
    return "No region";
  }
  return display_or_id(place.region_name, place.region_id);
}

void draw_marker(gsg::draw::Image& image, int cx, int cy,
                 gsg::draw::Rgba color) {
  image.fill_rect(cx - 4, cy - 1, 9, 3, color);
  image.fill_rect(cx - 1, cy - 4, 3, 9, color);
}

/// Flatten border rings to a GPU line list (full detail). Long chords are
/// subdivided onto the sphere so peninsula shortcuts stay on the surface.
/// Vertices stay on the sphere (scale 1): any outward nudge projects past the
/// silhouette at the limb as detached white coastline strokes.
void border_geometry_to_gpu_lines(
    const gsg::globe::BorderGeometry& geom,
    std::vector<gsg::render::GlobeGpuVertex>& out_verts,
    std::vector<std::uint32_t>& out_indices, float radius_scale = 1.0f) {
  out_verts.clear();
  out_indices.clear();
  out_verts.reserve(geom.vertex_count * 2);
  out_indices.reserve(geom.vertex_count * 4);

  auto push_point = [&](gsg::globe::Vec3 p) -> std::uint32_t {
    const auto n = gsg::globe::normalize(p);
    const auto q = n * radius_scale;
    const auto id = static_cast<std::uint32_t>(out_verts.size());
    out_verts.push_back(
        gsg::render::GlobeGpuVertex{q.x, q.y, q.z, n.x, n.y, n.z});
    return id;
  };

  constexpr float k_max_chord = 0.045f;  // ~2.6° on the unit sphere
  for (const auto& ring : geom.rings) {
    if (ring.size() < 2) {
      continue;
    }
    for (std::size_t i = 0; i + 1 < ring.size(); ++i) {
      const auto a = gsg::globe::normalize(ring[i]);
      const auto b = gsg::globe::normalize(ring[i + 1]);
      const float chord = gsg::globe::length(b - a);
      const int steps =
          std::max(1, static_cast<int>(std::ceil(chord / k_max_chord)));
      std::uint32_t prev = push_point(a);
      for (int s = 1; s <= steps; ++s) {
        const float t = static_cast<float>(s) / static_cast<float>(steps);
        const auto p = gsg::globe::normalize(a * (1.f - t) + b * t);
        const std::uint32_t cur = push_point(p);
        out_indices.push_back(prev);
        out_indices.push_back(cur);
        prev = cur;
      }
    }
  }
}

void mesh_to_gpu_sphere(const gsg::globe::Mesh& mesh,
                        std::vector<gsg::render::GlobeGpuVertex>& out_verts,
                        std::vector<std::uint32_t>& out_indices) {
  out_verts.resize(mesh.positions.size());
  for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
    const auto& p = mesh.positions[i];
    const auto& n = mesh.normals[i];
    out_verts[i] = {p.x, p.y, p.z, n.x, n.y, n.z};
  }
  out_indices = mesh.indices;
}

gsg::render::GlobeGpuConstants make_globe_constants(
    const gsg::globe::OrbitCamera& camera, float aspect) {
  gsg::render::GlobeGpuConstants c{};
  const auto vp = camera.view_projection_matrix(aspect);
  std::memcpy(c.view_proj, vp.m, sizeof(c.view_proj));
  const auto eye = camera.eye_position();
  c.eye[0] = eye.x;
  c.eye[1] = eye.y;
  c.eye[2] = eye.z;
  c.center[0] = camera.target.x;
  c.center[1] = camera.target.y;
  c.center[2] = camera.target.z;
  c.radius_sq = 1.f;
  // Earth is lit from the sun's world position (not a fixed up-light).
  const auto light = gsg::globe::solar_earth_light_direction();
  c.light_dir[0] = light.x;
  c.light_dir[1] = light.y;
  c.light_dir[2] = light.z;
  c.ambient = 0.50f;
  const auto sun = gsg::globe::solar_sun_position();
  c.sun_pos[0] = sun.x;
  c.sun_pos[1] = sun.y;
  c.sun_pos[2] = sun.z;
  return c;
}

void upload_space_backdrop_gpu(gsg::render::Renderer& renderer,
                               std::int32_t year, int doy) {
  const auto meshes = gsg::globe::build_space_backdrop_gpu_meshes(year, doy);
  std::vector<gsg::render::GlobeGpuColorVertex> stars(meshes.stars.size());
  for (std::size_t i = 0; i < meshes.stars.size(); ++i) {
    const auto& v = meshes.stars[i];
    stars[i] = {v.x, v.y, v.z, v.nx, v.ny, v.nz, v.r, v.g, v.b};
  }
  renderer.upload_space_stars(stars);

  // Never draw orbit path lines.
  renderer.clear_space_orbits();

  auto to_color_verts =
      [](const std::vector<gsg::globe::SpaceBackdropVertex>& in) {
        std::vector<gsg::render::GlobeGpuColorVertex> out(in.size());
        for (std::size_t i = 0; i < in.size(); ++i) {
          const auto& v = in[i];
          out[i] = {v.x, v.y, v.z, v.nx, v.ny, v.nz, v.r, v.g, v.b};
        }
        return out;
      };

  const auto sun = to_color_verts(meshes.sun);
  renderer.upload_space_sun(sun, meshes.sun_indices);
  const auto glow = to_color_verts(meshes.sun_glow);
  renderer.upload_space_sun_glow(glow, meshes.sun_glow_indices);
  const auto bodies = to_color_verts(meshes.bodies);
  renderer.upload_space_bodies(bodies, meshes.body_indices);
  const auto rings = to_color_verts(meshes.rings);
  renderer.upload_space_rings(rings, meshes.ring_indices);
}

[[nodiscard]] gsg::globe::LatLonRing ring_to_latlon(
    const gsg::borders::Ring& ring) {
  gsg::globe::LatLonRing out;
  out.points.reserve(ring.points.size());
  for (const auto& p : ring.points) {
    out.points.push_back(gsg::globe::LatLon{static_cast<float>(p.lat),
                                            static_cast<float>(p.lon)});
  }
  return out;
}

[[nodiscard]] std::vector<gsg::globe::LatLonRing> adm0_rings_from_dataset(
    const gsg::borders::Dataset& dataset) {
  std::vector<gsg::globe::LatLonRing> rings;
  rings.reserve(4096);
  for (const auto& country : dataset.countries) {
    for (const auto& ring : country.rings) {
      rings.push_back(ring_to_latlon(ring));
    }
  }
  return rings;
}

[[nodiscard]] std::vector<gsg::globe::LatLonRing> adm1_rings_from_dataset(
    const gsg::borders::Dataset& dataset) {
  std::vector<gsg::globe::LatLonRing> rings;
  rings.reserve(16384);
  for (const auto& country : dataset.countries) {
    for (const auto& region : country.regions) {
      for (const auto& ring : region.rings) {
        rings.push_back(ring_to_latlon(ring));
      }
    }
  }
  return rings;
}

[[nodiscard]] std::vector<gsg::globe::LatLonRing> adm0_rings_for_iso(
    const gsg::borders::Dataset& dataset, const std::string& iso) {
  std::vector<gsg::globe::LatLonRing> rings;
  const auto* country = gsg::borders::find_country(dataset, iso);
  if (!country) {
    return rings;
  }
  rings.reserve(country->rings.size());
  for (const auto& ring : country->rings) {
    rings.push_back(ring_to_latlon(ring));
  }
  return rings;
}

[[nodiscard]] std::vector<gsg::globe::LatLonRing> adm1_rings_for_region(
    const gsg::borders::Dataset& dataset, const std::string& iso,
    const std::string& region_id) {
  std::vector<gsg::globe::LatLonRing> rings;
  const auto* country = gsg::borders::find_country(dataset, iso);
  if (!country || region_id.empty()) {
    return rings;
  }
  for (const auto& region : country->regions) {
    if (region.id != region_id) {
      continue;
    }
    rings.reserve(region.rings.size());
    for (const auto& ring : region.rings) {
      rings.push_back(ring_to_latlon(ring));
    }
    break;
  }
  return rings;
}

void blit_image(gsg::draw::Image& dst, const gsg::draw::Image& src) {
  if (dst.width() != src.width() || dst.height() != src.height()) {
    return;
  }
  std::memcpy(dst.bytes().data(), src.bytes().data(),
              src.bytes().size());
}

void redraw_scene(gsg::draw::Image& image, const gsg::globe::OrbitCamera& camera,
                  const gsg::draw::Image& space_backdrop,
                  const gsg::globe::BorderGeometry& adm0,
                  const gsg::globe::BorderGeometry& adm0_lod,
                  gsg::globe::BorderOverlayCache& adm0_cache,
                  const gsg::globe::BorderGeometry& adm1,
                  const gsg::globe::BorderGeometry& adm1_lod,
                  gsg::globe::BorderOverlayCache& adm1_cache,
                  const gsg::globe::BorderGeometry* country_hl,
                  gsg::globe::BorderOverlayCache& country_hl_cache,
                  const gsg::globe::BorderGeometry* region_hl,
                  gsg::globe::BorderOverlayCache& region_hl_cache,
                  bool show_adm1, bool update_borders, bool interactive,
                  double* out_border_ms,
                  const std::optional<PlaceSelection>& selection,
                  const gsg::ui::SimTimeController& sim_time,
                  gsg::ui::Ui& status_ui, gsg::ui::WidgetId status_label,
                  gsg::ui::WidgetId place_label, gsg::ui::WidgetId region_label,
                  gsg::ui::WidgetId adm1_label, gsg::ui::WidgetId time_label) {
  // Space backdrop (stars + distant planets) first; globe shades over it.
  blit_image(image, space_backdrop);
  gsg::globe::ShadeStyle shade{};
  shade.clear_background = false;
  shade.light_direction = gsg::globe::solar_earth_light_direction();
  // Night ambient high enough that country fills stay distinguishable.
  shade.ambient = 0.50f;
  // Drag frames: 2×2 shade samples (~4× fewer rays). Idle stays full quality.
  gsg::globe::draw_shaded_globe(image, camera, shade, 1.f,
                                interactive ? 2 : 1);

  double border_ms = 0.0;
  if (update_borders) {
    const gsg::globe::BorderGeometry& adm0_src =
        interactive ? adm0_lod : adm0;
    const gsg::globe::BorderGeometry& adm1_src =
        interactive ? adm1_lod : adm1;
    if (show_adm1) {
      if (gsg::globe::ensure_border_overlay(adm1_cache, adm1_src, camera,
                                            image.width(), image.height(),
                                            k_adm1_color, 1.f, k_adm1_stroke,
                                            interactive)) {
        border_ms += adm1_cache.last_project_ms;
      }
      if (adm1_cache.valid) {
        gsg::globe::blit_border_overlay(image, adm1_cache.overlay);
      }
    }
    if (gsg::globe::ensure_border_overlay(adm0_cache, adm0_src, camera,
                                          image.width(), image.height(),
                                          k_adm0_color, 1.f, k_adm0_stroke,
                                          interactive)) {
      border_ms += adm0_cache.last_project_ms;
    }
    if (adm0_cache.valid) {
      gsg::globe::blit_border_overlay(image, adm0_cache.overlay);
    }
    // Country then region highlights — region stays visible even if ADM1
    // layer is toggled off.
    if (country_hl && !country_hl->rings.empty()) {
      if (gsg::globe::ensure_border_overlay(country_hl_cache, *country_hl,
                                            camera, image.width(),
                                            image.height(), k_country_hl_color,
                                            1.f, k_country_hl_stroke,
                                            interactive)) {
        border_ms += country_hl_cache.last_project_ms;
      }
      if (country_hl_cache.valid) {
        gsg::globe::blit_border_overlay(image, country_hl_cache.overlay);
      }
    }
    if (region_hl && !region_hl->rings.empty()) {
      if (gsg::globe::ensure_border_overlay(region_hl_cache, *region_hl, camera,
                                            image.width(), image.height(),
                                            k_region_hl_color, 1.f,
                                            k_region_hl_stroke, interactive)) {
        border_ms += region_hl_cache.last_project_ms;
      }
      if (region_hl_cache.valid) {
        gsg::globe::blit_border_overlay(image, region_hl_cache.overlay);
      }
    }
  } else {
    // Keep last overlays visible while a rebuild is deferred.
    if (show_adm1 && adm1_cache.valid) {
      gsg::globe::blit_border_overlay(image, adm1_cache.overlay);
    }
    if (adm0_cache.valid) {
      gsg::globe::blit_border_overlay(image, adm0_cache.overlay);
    }
    if (country_hl_cache.valid) {
      gsg::globe::blit_border_overlay(image, country_hl_cache.overlay);
    }
    if (region_hl_cache.valid) {
      gsg::globe::blit_border_overlay(image, region_hl_cache.overlay);
    }
  }
  if (out_border_ms) {
    *out_border_ms = border_ms;
  }

  if (selection) {
    const float aspect = static_cast<float>(image.width()) /
                         static_cast<float>(image.height());
    const auto vp = camera.view_projection_matrix(aspect);
    float px = 0.f;
    float py = 0.f;
    if (gsg::globe::project_to_pixel(vp, selection->hit.point, image.width(),
                                     image.height(), px, py)) {
      draw_marker(image, static_cast<int>(std::lround(px)),
                  static_cast<int>(std::lround(py)),
                  gsg::draw::Rgba{255, 80, 80, 255});
    }
  }

  if (selection) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "Lat %+.2f  Lon %+.2f",
                  selection->hit.latitude_deg, selection->hit.longitude_deg);
    (void)status_ui.set_label_text(status_label, buf);
    (void)status_ui.set_label_text(place_label,
                                   country_status_text(selection->place));
    (void)status_ui.set_label_text(region_label,
                                   region_status_text(selection->place));
  } else {
    (void)status_ui.set_label_text(status_label, "No selection");
    (void)status_ui.set_label_text(place_label, "—");
    (void)status_ui.set_label_text(region_label, "—");
  }
  (void)status_ui.set_label_text(adm1_label,
                                 show_adm1 ? "Regions ON (R)" : "Regions OFF (R)");
  (void)status_ui.set_label_text(time_label, sim_time.status_line());

  gsg::draw::UiTheme theme{};
  theme.panel = {28, 32, 38, 255};
  theme.label = {230, 230, 230, 255};
  gsg::draw::paint_ui(image, status_ui, theme);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  try {
    gsg::platform::WindowDesc desc;
    desc.title = L"Geopolitical Strategy Game";
    desc.width = 1280;
    desc.height = 720;

    gsg::platform::Window window(desc);
    gsg::render::Renderer renderer(window.hwnd(), window.width(),
                                   window.height());

    gsg::globe::OrbitCamera camera;
    gsg::globe::apply_globe_view_framing(camera);
    // Higher-res sphere for the GPU path (transform-only while dragging).
    const auto gpu_mesh = gsg::globe::make_uv_sphere(48, 64, 1.f);

    const auto dataset = gsg::borders::load_manifest(GSG_BORDERS_MANIFEST);
    const gsg::borders::BorderIndex border_index(dataset);
    const auto adm0_geom =
        gsg::globe::build_border_geometry(adm0_rings_from_dataset(dataset), 1.f);
    const auto adm1_geom =
        gsg::globe::build_border_geometry(adm1_rings_from_dataset(dataset), 1.f);
    const auto adm0_lod = gsg::globe::build_lod_border_geometry(
        adm0_geom, gsg::globe::k_interactive_border_stride);
    const auto adm1_lod = gsg::globe::build_lod_border_geometry(
        adm1_geom, gsg::globe::k_interactive_border_stride);
    gsg::globe::BorderOverlayCache adm0_cache;
    gsg::globe::BorderOverlayCache adm1_cache;
    gsg::globe::BorderOverlayCache country_hl_cache;
    gsg::globe::BorderOverlayCache region_hl_cache;
    gsg::globe::BorderGeometry country_hl_geom;
    gsg::globe::BorderGeometry region_hl_geom;
    std::string highlight_iso;
    std::string highlight_region_id;
    bool show_adm1 = false;

    const bool use_gpu = renderer.try_init_globe_gpu();
    bool gpu_adm1_uploaded = false;
    bool gpu_adm1_lod_uploaded = false;
    bool gpu_ui_ready = false;
    int drag_border_tick = 0;
    if (use_gpu) {
      std::vector<gsg::render::GlobeGpuVertex> verts;
      std::vector<std::uint32_t> indices;
      mesh_to_gpu_sphere(gpu_mesh, verts, indices);
      renderer.upload_globe_sphere(verts, indices);
      // Full-detail ADM0 for idle frames.
      border_geometry_to_gpu_lines(adm0_geom, verts, indices);
      renderer.upload_globe_borders(verts, indices);
      // LOD ADM0 uploaded once: drag frames draw this mesh (transform-only),
      // ~20× fewer line indices than full chord-subdivided ADM0.
      border_geometry_to_gpu_lines(adm0_lod, verts, indices);
      renderer.upload_globe_borders_lod(verts, indices);
      std::cerr << "GPU globe path enabled (full+LOD ADM0 borders)\n";
    } else {
      std::cerr << "GPU globe init failed; using CPU present_rgba fallback\n";
    }

    gsg::ui::SimTimeController sim_time(gsg::CalendarDate{2026, 1, 1});

    gsg::ui::Ui status_ui;
    (void)status_ui.add_panel({8, 8, 280, 108}, /*z=*/10);
    const auto status_label =
        status_ui.add_label(16, 12, "No selection", /*z=*/11);
    const auto place_label = status_ui.add_label(16, 28, "—", /*z=*/11);
    const auto region_label = status_ui.add_label(16, 44, "—", /*z=*/11);
    const auto adm1_label =
        status_ui.add_label(16, 60, "Regions OFF (R)", /*z=*/11);
    const auto time_label =
        status_ui.add_label(16, 76, sim_time.status_line(), /*z=*/11);
    const auto frame_label =
        status_ui.add_label(16, 92, "frame -- ms", /*z=*/11);

    gsg::ui::ControlsLegend legend;
    gsg::ui::build_controls_legend(status_ui, legend, window.width(),
                                   window.height());

    std::optional<PlaceSelection> selection;

    gsg::draw::Image framebuffer(window.width(), window.height());
    gsg::draw::Image space_backdrop(window.width(), window.height());
    bool space_backdrop_dirty = true;
    std::int32_t space_year = 0;
    int space_doy = -1;
    bool dirty = true;
    bool borders_need_refresh = true;
    bool was_primary_down = false;
    double last_gpu_frame_ms = 0.0;
    std::optional<gsg::globe::Vec3> grab_point;

    auto refresh_space_backdrop = [&](const gsg::globe::OrbitCamera& cam,
                                      bool camera_moved) {
      const auto& date = sim_time.clock().current_date();
      const int doy =
          gsg::globe::day_of_year(date.year, date.month, date.day);
      const bool date_changed =
          date.year != space_year || doy != space_doy || space_backdrop_dirty;
      const bool size_changed = space_backdrop.width() != window.width() ||
                                space_backdrop.height() != window.height();

      if (use_gpu) {
        // World-space GPU meshes: rebuild only when the date (or first load)
        // changes. Camera orbit/zoom updates viewProj each frame — no
        // screen-space underlay, so drag stays transform-only.
        if (date_changed) {
          upload_space_backdrop_gpu(renderer, date.year, doy);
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
    };

    using clock = std::chrono::steady_clock;
    auto last_tick = clock::now();
    auto last_ui_hud_tick = clock::now();

    auto clear_highlights = [&] {
      highlight_iso.clear();
      highlight_region_id.clear();
      country_hl_geom = {};
      region_hl_geom = {};
      country_hl_cache = {};
      region_hl_cache = {};
      if (use_gpu) {
        renderer.clear_globe_country_hl();
        renderer.clear_globe_region_hl();
      }
    };

    auto upload_hl_gpu = [&](bool country, bool region) {
      if (!use_gpu) {
        return;
      }
      std::vector<gsg::render::GlobeGpuVertex> verts;
      std::vector<std::uint32_t> indices;
      if (country) {
        if (country_hl_geom.rings.empty()) {
          renderer.clear_globe_country_hl();
        } else {
          border_geometry_to_gpu_lines(country_hl_geom, verts, indices, 1.003f);
          renderer.upload_globe_country_hl(verts, indices);
        }
      }
      if (region) {
        if (region_hl_geom.rings.empty()) {
          renderer.clear_globe_region_hl();
        } else {
          border_geometry_to_gpu_lines(region_hl_geom, verts, indices, 1.004f);
          renderer.upload_globe_region_hl(verts, indices);
        }
      }
    };

    while (window.pump_events()) {
      const auto now = clock::now();
      const double dt =
          std::chrono::duration<double>(now - last_tick).count();
      last_tick = now;
      if (sim_time.update(dt) > 0) {
        dirty = true;
      }

      if (window.consume_resize() && !window.is_minimized()) {
        renderer.resize(window.width(), window.height());
        framebuffer = gsg::draw::Image(window.width(), window.height());
        space_backdrop_dirty = true;
        gsg::ui::layout_controls_legend(status_ui, legend, window.width(),
                                        window.height());
        dirty = true;
        borders_need_refresh = true;
      }

      const auto keys = window.consume_keys();
      if (keys.had_input) {
        if (keys.quit) {
          window.request_close();
        }
        if (keys.toggle_legend) {
          (void)gsg::ui::toggle_controls_legend(status_ui, legend);
          dirty = true;
        }
        if (keys.toggle_adm1) {
          show_adm1 = !show_adm1;
          borders_need_refresh = true;
          if (use_gpu && show_adm1 && !gpu_adm1_uploaded) {
            std::vector<gsg::render::GlobeGpuVertex> verts;
            std::vector<std::uint32_t> indices;
            border_geometry_to_gpu_lines(adm1_geom, verts, indices);
            renderer.upload_globe_adm1(verts, indices);
            gpu_adm1_uploaded = true;
            if (!gpu_adm1_lod_uploaded) {
              border_geometry_to_gpu_lines(adm1_lod, verts, indices);
              renderer.upload_globe_adm1_lod(verts, indices);
              gpu_adm1_lod_uploaded = true;
            }
          }
        }
        if (keys.toggle_pause) {
          sim_time.toggle_pause();
        }
        if (keys.speed_1) {
          sim_time.set_speed_days_per_second(
              gsg::ui::SimTimeController::k_speed_day);
        }
        if (keys.speed_7) {
          sim_time.set_speed_days_per_second(
              gsg::ui::SimTimeController::k_speed_week);
        }
        if (keys.speed_30) {
          sim_time.set_speed_days_per_second(
              gsg::ui::SimTimeController::k_speed_month);
        }
        if (keys.speed_faster) {
          sim_time.cycle_speed_faster();
        }
        if (keys.speed_slower) {
          sim_time.cycle_speed_slower();
        }
        dirty = true;
      }

      const auto pointer = window.consume_pointer();
      const bool primary_down = pointer.primary_down;
      if (pointer.had_input) {
        if (pointer.wheel_delta != 0.f) {
          gsg::globe::apply_orbit_zoom(camera, pointer.wheel_delta);
          dirty = true;
          borders_need_refresh = true;
        }

        if (primary_down && pointer.dragging) {
          if (!grab_point) {
            if (const auto hit = gsg::globe::pick_globe(
                    camera, pointer.x, pointer.y, window.width(),
                    window.height(), 1.f)) {
              grab_point = hit->point;
            }
          }
          if (grab_point) {
            if (gsg::globe::apply_grab_orbit(camera, *grab_point, pointer.x,
                                             pointer.y, window.width(),
                                             window.height(), 1.f)) {
              dirty = true;
              borders_need_refresh = true;
            }
          } else if (std::fabs(pointer.dx) > 0.f ||
                     std::fabs(pointer.dy) > 0.f) {
            // Missed the sphere at grab start — fall back to yaw/pitch deltas.
            gsg::globe::OrbitControlInput input{};
            input.dx = pointer.dx;
            input.dy = pointer.dy;
            input.primary_down = true;
            gsg::globe::apply_orbit_controls(camera, input);
            dirty = true;
            borders_need_refresh = true;
          }
        } else if (!primary_down) {
          grab_point.reset();
        }

        if (pointer.click) {
          const auto hit =
              gsg::globe::pick_globe(camera, pointer.click_x, pointer.click_y,
                                    window.width(), window.height(), 1.f);
          if (hit) {
            PlaceSelection sel;
            sel.hit = *hit;
            sel.place = border_index.query(
                static_cast<double>(hit->latitude_deg),
                static_cast<double>(hit->longitude_deg));
            selection = std::move(sel);

            if (selection->place.found && !selection->place.iso.empty()) {
              const bool country_changed =
                  selection->place.iso != highlight_iso;
              bool region_changed = false;
              if (country_changed) {
                highlight_iso = selection->place.iso;
                country_hl_geom = gsg::globe::build_border_geometry(
                    adm0_rings_for_iso(dataset, highlight_iso), 1.f);
                country_hl_cache = {};
              }
              if (selection->place.has_region &&
                  !selection->place.region_id.empty()) {
                if (country_changed ||
                    selection->place.region_id != highlight_region_id) {
                  highlight_region_id = selection->place.region_id;
                  region_hl_geom = gsg::globe::build_border_geometry(
                      adm1_rings_for_region(dataset, highlight_iso,
                                            highlight_region_id),
                      1.f);
                  region_hl_cache = {};
                  region_changed = true;
                }
              } else {
                if (!highlight_region_id.empty()) {
                  region_changed = true;
                }
                highlight_region_id.clear();
                region_hl_geom = {};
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
      }

      // Leaving drag: rebuild full-stroke overlays (interactive→idle key).
      if (was_primary_down && !primary_down) {
        borders_need_refresh = true;
        dirty = true;
        grab_point.reset();
      }
      was_primary_down = primary_down;

      if (window.is_minimized()) {
        continue;
      }

      if (dirty) {
        const bool interactive = primary_down && pointer.dragging;
        const auto frame_t0 = clock::now();
        // GPU: world meshes rebuild on date only; camera is viewProj each frame.
        // CPU: reproject world backdrop whenever this frame is dirty.
        refresh_space_backdrop(camera, /*camera_moved=*/true);

        if (use_gpu) {
          // Selection marker tracks the grab point under the cursor, so any
          // selected view must rebuild the UI overlay each drag frame. Without
          // a selection, skip the CPU→GPU UI memcpy and only refresh the HUD
          // frame-time label ~4 Hz.
          const bool selection_ui = selection.has_value();
          const bool hud_due =
              !interactive ||
              std::chrono::duration<double, std::milli>(clock::now() -
                                                        last_ui_hud_tick)
                      .count() >= 250.0;
          const bool rebuild_ui =
              !gpu_ui_ready || selection_ui || hud_due || !interactive;

          if (rebuild_ui) {
            framebuffer.clear(gsg::draw::Rgba{0, 0, 0, 0});
            if (selection) {
              char buf[64];
              std::snprintf(buf, sizeof(buf), "Lat %+.2f  Lon %+.2f",
                            selection->hit.latitude_deg,
                            selection->hit.longitude_deg);
              (void)status_ui.set_label_text(status_label, buf);
              (void)status_ui.set_label_text(
                  place_label, country_status_text(selection->place));
              (void)status_ui.set_label_text(
                  region_label, region_status_text(selection->place));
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
            } else {
              (void)status_ui.set_label_text(status_label, "No selection");
              (void)status_ui.set_label_text(place_label, "—");
              (void)status_ui.set_label_text(region_label, "—");
            }
            (void)status_ui.set_label_text(
                adm1_label, show_adm1 ? "Regions ON (R)" : "Regions OFF (R)");
            (void)status_ui.set_label_text(time_label, sim_time.status_line());

            char frame_buf[64];
            std::snprintf(frame_buf, sizeof(frame_buf),
                          interactive ? "GPU drag %.1f ms" : "GPU frame %.1f ms",
                          last_gpu_frame_ms);
            (void)status_ui.set_label_text(frame_label, frame_buf);

            gsg::draw::UiTheme theme{};
            theme.panel = {28, 32, 38, 255};
            theme.label = {230, 230, 230, 255};
            gsg::draw::paint_ui(framebuffer, status_ui, theme);
            last_ui_hud_tick = clock::now();
          }

          const float aspect = static_cast<float>(window.width()) /
                               static_cast<float>(window.height());
          const auto constants = make_globe_constants(camera, aspect);
          // Drag: LOD border meshes (no reupload). Idle: full-detail meshes.
          renderer.present_globe(constants, show_adm1 && gpu_adm1_uploaded,
                                 rebuild_ui ? framebuffer.bytes().data()
                                            : nullptr,
                                 framebuffer.width(), framebuffer.height(),
                                 /*interactive_lod=*/interactive,
                                 /*upload_ui=*/rebuild_ui);
          gpu_ui_ready = true;
          last_gpu_frame_ms =
              std::chrono::duration<double, std::milli>(clock::now() - frame_t0)
                  .count();
          borders_need_refresh = false;
        } else {
          // Mid-drag: reproject borders every other frame; blit the previous
          // overlay so countries never vanish while the camera turns.
          bool update_borders = borders_need_refresh;
          if (interactive && update_borders) {
            ++drag_border_tick;
            if ((drag_border_tick & 1) != 0 &&
                adm0_cache.valid) {
              update_borders = false;
            }
          } else if (!interactive) {
            drag_border_tick = 0;
          }
          const gsg::globe::BorderGeometry* chl =
              country_hl_geom.rings.empty() ? nullptr : &country_hl_geom;
          const gsg::globe::BorderGeometry* rhl =
              region_hl_geom.rings.empty() ? nullptr : &region_hl_geom;
          double border_ms = 0.0;
          redraw_scene(framebuffer, camera, space_backdrop, adm0_geom,
                       adm0_lod, adm0_cache, adm1_geom, adm1_lod, adm1_cache,
                       chl, country_hl_cache, rhl, region_hl_cache, show_adm1,
                       update_borders, interactive, &border_ms, selection,
                       sim_time, status_ui, status_label, place_label,
                       region_label, adm1_label, time_label);
          const double frame_ms =
              std::chrono::duration<double, std::milli>(clock::now() - frame_t0)
                  .count();
          char frame_buf[64];
          if (interactive) {
            std::snprintf(frame_buf, sizeof(frame_buf),
                          "CPU drag %.0f ms (borders %.0f)", frame_ms,
                          border_ms);
          } else {
            std::snprintf(frame_buf, sizeof(frame_buf),
                          "CPU frame %.0f ms (borders %.0f)", frame_ms,
                          border_ms);
          }
          (void)status_ui.set_label_text(frame_label, frame_buf);
          {
            gsg::draw::UiTheme theme{};
            theme.panel = {28, 32, 38, 255};
            theme.label = {230, 230, 230, 255};
            gsg::draw::paint_ui(framebuffer, status_ui, theme);
          }
          if (update_borders) {
            borders_need_refresh = false;
          }
          renderer.present_rgba(framebuffer.bytes().data(), framebuffer.width(),
                                framebuffer.height());
        }
        dirty = false;
      }
    }
    return 0;
  } catch (const std::exception& ex) {
    std::cerr << "Fatal: " << ex.what() << '\n';
    MessageBoxA(nullptr, ex.what(), "Geopolitical Strategy Game",
                MB_OK | MB_ICONERROR);
    return 1;
  }
}
