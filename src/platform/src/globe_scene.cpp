// Split out of blank_main.cpp (fix log item 27).
#include "globe_scene.hpp"
#include "startup.hpp"

#include "gsg/globe/controls.hpp"
#include "gsg/globe/map_view.hpp"
#include "gsg/globe/pick.hpp"
#include "gsg/globe/polyline.hpp"
#include "gsg/globe/shade.hpp"
#include "gsg/globe/solar.hpp"
#include "gsg/borders/lookup.hpp"
#include "map_render.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

using namespace gsg::game;

namespace gsg::app {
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

}  // namespace

void reset_default_camera(gsg::globe::OrbitCamera& camera) noexcept {
  // Match the globe build: large Earth from +X (Africa / lon 0), sun upper-left.
  camera.target = {0.f, 0.f, 0.f};
  camera.yaw_radians = 1.570796327f;
  camera.pitch_radians = 0.f;
  camera.distance = 2.8f;
  camera.fovy_radians = 0.785398163f;
}

void draw_marker(gsg::draw::Image& image, int cx, int cy,
                 gsg::draw::Rgba color) {
  image.fill_rect(cx - 4, cy - 1, 9, 3, color);
  image.fill_rect(cx - 1, cy - 4, 3, 9, color);
}

/// Flatten border rings to a GPU line list (full detail). Long chords are
/// subdivided onto the sphere so peninsula shortcuts stay on the surface.
/// Each segment stores the other endpoint in NORMAL so PSLine can reject
/// far-side source segments whose chords hug the silhouette.
void border_geometry_to_gpu_lines(
    const gsg::globe::BorderGeometry& geom,
    std::vector<gsg::render::GlobeGpuVertex>& out_verts,
    std::vector<std::uint32_t>& out_indices, float radius_scale) {
  out_verts.clear();
  out_indices.clear();
  out_verts.reserve(geom.vertex_count * 4);
  out_indices.reserve(geom.vertex_count * 4);

  auto push_segment = [&](gsg::globe::Vec3 a, gsg::globe::Vec3 b) {
    const auto na = gsg::globe::normalize(a);
    const auto nb = gsg::globe::normalize(b);
    const auto qa = na * radius_scale;
    const auto qb = nb * radius_scale;
    const auto i0 = static_cast<std::uint32_t>(out_verts.size());
    // POSITION = this end, NORMAL = other end (consumed by VSLine / PSLine).
    out_verts.push_back(
        gsg::render::GlobeGpuVertex{qa.x, qa.y, qa.z, qb.x, qb.y, qb.z});
    out_verts.push_back(
        gsg::render::GlobeGpuVertex{qb.x, qb.y, qb.z, qa.x, qa.y, qa.z});
    out_indices.push_back(i0);
    out_indices.push_back(i0 + 1);
  };

  constexpr float k_max_chord = 0.02f;  // finer arcs → fewer deep limb chords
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
      gsg::globe::Vec3 prev = a;
      for (int s = 1; s <= steps; ++s) {
        const float t = static_cast<float>(s) / static_cast<float>(steps);
        const auto cur = gsg::globe::normalize(a * (1.f - t) + b * t);
        push_segment(prev, cur);
        prev = cur;
      }
    }
  }
}

void highlight_mesh_to_gpu(const gsg::globe::HighlightMesh& mesh,
                          std::vector<gsg::render::GlobeGpuVertex>& out_verts,
                          std::vector<std::uint32_t>& out_indices) {
  out_verts.resize(mesh.positions.size());
  for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
    const auto& p = mesh.positions[i];
    // NORMAL is unused by the highlight shader; keep it non-zero.
    out_verts[i] = {p.x, p.y, p.z, p.x, p.y, p.z};
  }
  out_indices = mesh.indices;
}

void upload_selection_highlight(gsg::render::Renderer& renderer,
                                const gsg::globe::SelectionHighlight& hl,
                                bool country) {
  std::vector<gsg::render::GlobeGpuVertex> verts;
  std::vector<std::uint32_t> indices;
  auto upload_part = [&](const gsg::globe::HighlightMesh& mesh, bool fill) {
    if (mesh.indices.empty() || mesh.positions.empty()) {
      if (country && fill) {
        renderer.clear_globe_country_fill();
      } else if (country) {
        renderer.clear_globe_country_hl();
      } else if (fill) {
        renderer.clear_globe_region_fill();
      } else {
        renderer.clear_globe_region_hl();
      }
      return;
    }
    if (fill) {
      highlight_mesh_to_gpu(mesh, verts, indices);
      if (country) {
        renderer.upload_globe_country_fill(verts, indices);
      } else {
        renderer.upload_globe_region_fill(verts, indices);
      }
      return;
    }
    // Outlines are screen-width lines along the ring edges.
    std::vector<gsg::render::GlobeGpuColorVertex> lines;
    gsg::app::build_thick_lines(hl.edges, lines, indices);
    if (country) {
      renderer.upload_globe_country_hl(lines, indices);
    } else {
      renderer.upload_globe_region_hl(lines, indices);
    }
  };
  upload_part(hl.fill, true);
  upload_part(hl.outline, false);
}

// The player's own country has its own layer, so picking another country never
// removes the player's highlight.
void upload_player_highlight(gsg::render::Renderer& renderer,
                             const gsg::globe::SelectionHighlight& hl) {
  std::vector<gsg::render::GlobeGpuVertex> verts;
  std::vector<std::uint32_t> indices;
  if (hl.fill.indices.empty() || hl.fill.positions.empty()) {
    renderer.clear_globe_player_fill();
  } else {
    highlight_mesh_to_gpu(hl.fill, verts, indices);
    renderer.upload_globe_player_fill(verts, indices);
  }
  if (hl.edges.empty()) {
    renderer.clear_globe_player_hl();
  } else {
    std::vector<gsg::render::GlobeGpuColorVertex> lines;
    gsg::app::build_thick_lines(hl.edges, lines, indices);
    renderer.upload_globe_player_hl(lines, indices);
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

namespace {
void blit_image(gsg::draw::Image& dst, const gsg::draw::Image& src) {
  if (dst.width() != src.width() || dst.height() != src.height()) {
    return;
  }
  std::memcpy(dst.bytes().data(), src.bytes().data(),
              src.bytes().size());
}
}  // namespace

void sync_sim_time_from_sim(gsg::ui::SimTimeController& sim_time,
                            const gsg::Simulation& sim) {
  sim_time.clock().set_state(sim.clock().current_date(), sim.clock().day_index(),
                             sim.clock().paused(), sim.clock().speed());
}

void sync_sim_from_sim_time(gsg::Simulation& sim,
                            const gsg::ui::SimTimeController& sim_time) {
  sim.clock().set_state(
      sim_time.clock().current_date(), sim_time.clock().day_index(),
      sim_time.clock().paused(), sim_time.clock().speed());
}

void apply_player_country_highlight(
    const gsg::borders::Dataset& dataset, const std::string& player_id,
    gsg::globe::SelectionHighlight& player_hl_mesh, bool use_gpu,
    gsg::render::Renderer& renderer) {
  const auto rings = adm0_rings_for_iso(dataset, player_id);
  player_hl_mesh = gsg::globe::build_selection_highlight(
      rings, gsg::globe::country_highlight_style());
  if (use_gpu) {
    upload_player_highlight(renderer, player_hl_mesh);
  }
}

/// Unit direction from the globe centre to the middle of a country's outline.
[[nodiscard]] std::optional<gsg::globe::Vec3> country_center_direction(
    const gsg::borders::Dataset& dataset, const std::string& iso) {
  gsg::globe::Vec3 sum{0.f, 0.f, 0.f};
  int count = 0;
  for (const auto& ring : adm0_rings_for_iso(dataset, iso)) {
    for (const auto& p : ring.points) {
      sum = sum + gsg::globe::lat_lon_to_unit(p.latitude_deg, p.longitude_deg);
      ++count;
    }
  }
  if (count == 0) {
    return std::nullopt;
  }
  const gsg::globe::Vec3 dir = gsg::globe::normalize(sum);
  if (dir.x == 0.f && dir.y == 0.f && dir.z == 0.f) {
    return std::nullopt;
  }
  return dir;
}

/// Orbit yaw and pitch that look at `dir` from the camera's eye. Inverse of
/// OrbitCamera::eye_position for a unit direction.
void point_camera_at(gsg::globe::OrbitCamera& camera,
                     const gsg::globe::Vec3& dir) {
  camera.pitch_radians = std::asin(std::clamp(dir.y, -1.f, 1.f));
  camera.yaw_radians = std::atan2(dir.x, dir.z);
}

/// Selection for the player's country, so the inspector and diplomacy cards
/// describe it before anything is clicked.
[[nodiscard]] std::optional<PlaceSelection> player_selection(
    const gsg::globe::Vec3& dir, const std::string& iso,
    const gsg::WorldState& world) {
  constexpr float k_rad_to_deg = 57.29577951f;
  PlaceSelection sel;
  sel.hit.latitude_deg = std::asin(std::clamp(dir.y, -1.f, 1.f)) * k_rad_to_deg;
  sel.hit.longitude_deg = std::atan2(-dir.z, dir.x) * k_rad_to_deg;
  sel.hit.point = dir;
  sel.place.found = true;
  sel.place.iso = iso;
  const auto* player = world.find_country(iso);
  sel.place.country_name = player ? player->name : std::string{};
  return sel;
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
                  const gsg::globe::SelectionHighlight* country_hl_mesh,
                  const gsg::globe::SelectionHighlight* player_hl_mesh,
                  const gsg::globe::BorderGeometry* region_hl,
                  gsg::globe::BorderOverlayCache& region_hl_cache,
                  const gsg::globe::SelectionHighlight* region_hl_mesh,
                  bool show_adm1, bool update_borders, bool interactive,
                  double* out_border_ms,
                  const std::optional<PlaceSelection>& selection) {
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

  // The player's country first, then the target, so a target shows on top.
  // Teal, not the amber of a click: the player's country stays marked in its
  // own colour whatever is selected. Matches the GPU layer in globe_gpu.cpp.
  if (player_hl_mesh && !player_hl_mesh->fill.indices.empty()) {
    gsg::globe::paint_highlight_mesh(image, camera, player_hl_mesh->fill,
                                     gsg::draw::Rgba{64, 240, 180, 130});
  }
  if (player_hl_mesh && !player_hl_mesh->outline.indices.empty()) {
    gsg::globe::paint_highlight_mesh(image, camera, player_hl_mesh->outline,
                                     gsg::draw::Rgba{120, 255, 200, 255});
  }
  // Warm fill under the strokes so the CPU fallback matches the GPU shell.
  if (country_hl_mesh && !country_hl_mesh->fill.indices.empty()) {
    gsg::globe::paint_highlight_mesh(image, camera, country_hl_mesh->fill,
                                     gsg::globe::k_country_fill_tint);
  }
  if (region_hl_mesh && !region_hl_mesh->fill.indices.empty()) {
    gsg::globe::paint_highlight_mesh(image, camera, region_hl_mesh->fill,
                                     gsg::globe::k_region_fill_tint);
  }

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
    // Country then region highlights - region stays visible even if ADM1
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

}

}  // namespace gsg::app
