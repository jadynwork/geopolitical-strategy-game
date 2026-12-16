#include "gsg/borders/borders.hpp"
#include "gsg/borders/lookup.hpp"
#include "gsg/data/loader.hpp"
#include "gsg/draw/image.hpp"
#include "gsg/draw/paint.hpp"
#include "gsg/globe/border_overlay.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/controls.hpp"
#include "gsg/globe/highlight.hpp"
#include "gsg/globe/mesh.hpp"
#include "gsg/globe/pick.hpp"
#include "gsg/globe/shade.hpp"
#include "gsg/globe/solar.hpp"
#include "gsg/platform/window.hpp"
#include "gsg/render/globe_gpu.hpp"
#include "gsg/render/renderer.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/ui/controls_legend.hpp"
#include "gsg/ui/sim_time.hpp"
#include "gsg/ui/ui.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef GSG_BORDERS_MANIFEST
#error "GSG_BORDERS_MANIFEST must be set to the border manifest path"
#endif

#ifndef GSG_DEFAULT_WORLD_DIR
#error "GSG_DEFAULT_WORLD_DIR must be set to the world roster directory"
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

constexpr const char* k_save_path = "gsg_save.txt";
constexpr int k_country_page_size = 12;

enum class AppScreen { MainMenu, CountrySelect, Playing };

struct PlaceSelection {
  gsg::globe::GlobeHit hit{};
  gsg::borders::LookupResult place{};
};

struct CountryChoice {
  std::string id;
  std::string iso2;
  std::string name;
};

/// Empty status-panel placeholder. Font is printable ASCII only (no em dash).
constexpr const char* k_empty_place = "-";

/// Unit-sphere GPU borders. Do not sink below 1.0 (blanked ADM0) and do not
/// push outward (projects past the limb as detached white strokes).
/// Selection highlight is NOT a PSLine shell: PSLine clips anything past
/// radius^2 * 1.0002, which discarded the old 1.003/1.004 highlight lines.
/// Highlights are triangle meshes from build_selection_highlight.
constexpr float k_gpu_border_radius = 1.0f;

void reset_default_camera(gsg::globe::OrbitCamera& camera) noexcept {
  // Match the globe build: large Earth from +X (Africa / lon 0), sun upper-left.
  camera.target = {0.f, 0.f, 0.f};
  camera.yaw_radians = 1.570796327f;
  camera.pitch_radians = 0.f;
  camera.distance = 2.8f;
  camera.fovy_radians = 0.785398163f;
}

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
    return k_empty_place;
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
/// Each segment stores the other endpoint in NORMAL so PSLine can reject
/// far-side source segments whose chords hug the silhouette.
void border_geometry_to_gpu_lines(
    const gsg::globe::BorderGeometry& geom,
    std::vector<gsg::render::GlobeGpuVertex>& out_verts,
    std::vector<std::uint32_t>& out_indices, float radius_scale = 1.0f) {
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
    // NORMAL is unused by PSHighlight; keep it non-zero so VSMain's
    // normalize() stays finite.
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
    highlight_mesh_to_gpu(mesh, verts, indices);
    if (country && fill) {
      renderer.upload_globe_country_fill(verts, indices);
    } else if (country) {
      renderer.upload_globe_country_hl(verts, indices);
    } else if (fill) {
      renderer.upload_globe_region_fill(verts, indices);
    } else {
      renderer.upload_globe_region_hl(verts, indices);
    }
  };
  upload_part(hl.fill, true);
  upload_part(hl.outline, false);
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

[[nodiscard]] gsg::data::WorldData load_roster_world() {
  namespace fs = std::filesystem;
  const fs::path world_dir{GSG_DEFAULT_WORLD_DIR};
  const auto countries = world_dir / "countries.gsd";
  const auto regions = world_dir / "regions.gsd";
  const auto result =
      gsg::data::load_world(countries.string(), regions.string());
  if (!result.ok() || !result.world) {
    std::string msg = "Failed to load world roster from ";
    msg += world_dir.string();
    if (!result.errors.empty()) {
      msg += ": ";
      msg += result.errors.front().message;
    }
    throw std::runtime_error(msg);
  }
  return *result.world;
}

[[nodiscard]] std::vector<CountryChoice> build_country_choices(
    const gsg::data::WorldData& world) {
  std::vector<CountryChoice> out;
  out.reserve(world.countries.size());
  for (const auto& c : world.countries) {
    out.push_back(CountryChoice{c.id, c.iso2, c.name});
  }
  std::sort(out.begin(), out.end(),
            [](const CountryChoice& a, const CountryChoice& b) {
              if (a.name != b.name) {
                return a.name < b.name;
              }
              return a.id < b.id;
            });
  return out;
}

[[nodiscard]] bool save_exists() {
  return std::filesystem::exists(k_save_path);
}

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

[[nodiscard]] std::string format_summary_hud_line(
    const gsg::CountrySummary& s, int line) {
  char buf[128];
  switch (line) {
    case 0:
      std::snprintf(buf, sizeof(buf), "%s (%s)", s.name.c_str(), s.id.c_str());
      return buf;
    case 1:
      std::snprintf(buf, sizeof(buf), "Date %s", s.date.to_string().c_str());
      return buf;
    case 2:
      std::snprintf(buf, sizeof(buf), "Treasury %.1f", s.treasury);
      return buf;
    case 3:
      std::snprintf(buf, sizeof(buf), "Debt %.1f  GDP %.1f", s.debt, s.gdp);
      return buf;
    case 4:
      std::snprintf(buf, sizeof(buf), "Unrest %.3f  Rebel %zu", s.unrest,
                    s.rebelling_regions);
      return buf;
    default:
      return {};
  }
}

void apply_player_country_highlight(
    const gsg::borders::Dataset& dataset, const std::string& player_id,
    std::string& highlight_iso, gsg::globe::BorderGeometry& country_hl_geom,
    gsg::globe::SelectionHighlight& country_hl_mesh,
    gsg::globe::BorderOverlayCache& country_hl_cache, bool use_gpu,
    gsg::render::Renderer& renderer) {
  highlight_iso = player_id;
  const auto rings = adm0_rings_for_iso(dataset, highlight_iso);
  country_hl_geom = gsg::globe::build_border_geometry(rings, 1.f);
  country_hl_mesh = gsg::globe::build_selection_highlight(
      rings, gsg::globe::country_highlight_style());
  country_hl_cache = {};
  if (use_gpu) {
    upload_selection_highlight(renderer, country_hl_mesh, true);
  }
}

struct MainMenuUi {
  gsg::ui::Ui ui;
  gsg::ui::WidgetId title = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId status = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId new_game = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId load_game = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId quit = gsg::ui::k_invalid_id;
};

struct CountrySelectUi {
  gsg::ui::Ui ui;
  gsg::ui::WidgetId title = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId page_label = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId prev = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId next = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId back = gsg::ui::k_invalid_id;
  std::vector<gsg::ui::WidgetId> country_buttons;
};

MainMenuUi build_main_menu(int width, int height) {
  MainMenuUi menu;
  const int panel_w = 320;
  const int panel_h = 220;
  const int panel_x = std::max(8, (width - panel_w) / 2);
  const int panel_y = std::max(8, (height - panel_h) / 2);
  (void)menu.ui.add_panel({panel_x, panel_y, panel_w, panel_h}, 10);
  menu.title =
      menu.ui.add_label(panel_x + 24, panel_y + 16, "Geopolitical Strategy", 11);
  menu.status = menu.ui.add_label(panel_x + 24, panel_y + 40, "Build 1.0", 11);
  menu.new_game =
      menu.ui.add_button({panel_x + 40, panel_y + 72, 240, 28}, "New Game", 12);
  menu.load_game = menu.ui.add_button({panel_x + 40, panel_y + 112, 240, 28},
                                      "Load Game", 12);
  menu.quit =
      menu.ui.add_button({panel_x + 40, panel_y + 152, 240, 28}, "Quit", 12);
  return menu;
}

void layout_main_menu(MainMenuUi& menu, int width, int height) {
  menu = build_main_menu(width, height);
}

CountrySelectUi build_country_select(int width, int height) {
  CountrySelectUi sel;
  const int panel_w = 420;
  const int panel_h = 420;
  const int panel_x = std::max(8, (width - panel_w) / 2);
  const int panel_y = std::max(8, (height - panel_h) / 2);
  (void)sel.ui.add_panel({panel_x, panel_y, panel_w, panel_h}, 10);
  sel.title =
      sel.ui.add_label(panel_x + 20, panel_y + 14, "Choose your country", 11);
  sel.page_label = sel.ui.add_label(panel_x + 20, panel_y + 34, "Page 1", 11);
  sel.country_buttons.reserve(static_cast<std::size_t>(k_country_page_size));
  for (int i = 0; i < k_country_page_size; ++i) {
    const int by = panel_y + 58 + i * 26;
    sel.country_buttons.push_back(
        sel.ui.add_button({panel_x + 20, by, 380, 22}, "-", 12));
  }
  const int nav_y = panel_y + panel_h - 44;
  sel.prev = sel.ui.add_button({panel_x + 20, nav_y, 100, 26}, "Prev", 12);
  sel.next = sel.ui.add_button({panel_x + 130, nav_y, 100, 26}, "Next", 12);
  sel.back = sel.ui.add_button({panel_x + 300, nav_y, 100, 26}, "Back", 12);
  return sel;
}

void refresh_country_page(CountrySelectUi& sel,
                          const std::vector<CountryChoice>& choices,
                          int page) {
  const int page_count = std::max(
      1, (static_cast<int>(choices.size()) + k_country_page_size - 1) /
             k_country_page_size);
  const int clamped = std::clamp(page, 0, page_count - 1);
  char page_buf[64];
  std::snprintf(page_buf, sizeof(page_buf), "Page %d / %d", clamped + 1,
                page_count);
  (void)sel.ui.set_label_text(sel.page_label, page_buf);

  const int start = clamped * k_country_page_size;
  for (int i = 0; i < k_country_page_size; ++i) {
    const int idx = start + i;
    auto* widget = sel.ui.find(sel.country_buttons[static_cast<std::size_t>(i)]);
    if (!widget) {
      continue;
    }
    if (idx >= 0 && idx < static_cast<int>(choices.size())) {
      const auto& c = choices[static_cast<std::size_t>(idx)];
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

/// Domestic policy knobs the decisions panel edits (player country only).
enum class DecisionField : std::uint8_t {
  Agriculture,
  Energy,
  Materials,
  Research,
  Military,
  Tax,
  Stability,
  Education,
  Healthcare,
};

struct DecisionRow {
  DecisionField field = DecisionField::Agriculture;
  const char* name = "";
  gsg::ui::WidgetId name_label = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId value_label = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId minus_btn = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId plus_btn = gsg::ui::k_invalid_id;
};

struct DecisionsUi {
  gsg::ui::Ui ui;
  bool open = false;
  gsg::ui::WidgetId panel = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId title = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId close_btn = gsg::ui::k_invalid_id;
  std::vector<DecisionRow> rows;
  gsg::ui::WidgetId foreign_title = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId foreign_status = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId sanction_btn = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId lift_btn = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId aid_btn = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId war_btn = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId peace_btn = gsg::ui::k_invalid_id;
};

constexpr double k_decision_step = 0.05;
constexpr double k_aid_amount = 10.0;

[[nodiscard]] const gsg::CountryState* find_sim_country(
    const gsg::WorldState& world, std::string_view iso_or_id) noexcept {
  if (iso_or_id.empty()) {
    return nullptr;
  }
  if (const auto* by_id = world.find_country(iso_or_id)) {
    return by_id;
  }
  for (const auto& c : world.countries()) {
    if (c.iso2 == iso_or_id) {
      return &c;
    }
  }
  return nullptr;
}

[[nodiscard]] double read_decision_value(const gsg::CountryState& c,
                                         DecisionField field) noexcept {
  switch (field) {
    case DecisionField::Agriculture:
      return c.agriculture_spending;
    case DecisionField::Energy:
      return c.energy_spending;
    case DecisionField::Materials:
      return c.materials_spending;
    case DecisionField::Research:
      return c.research_spending;
    case DecisionField::Military:
      return c.military_spending;
    case DecisionField::Tax:
      return c.tax_rate;
    case DecisionField::Stability:
      return c.stability_spending;
    case DecisionField::Education:
      return c.education_investment;
    case DecisionField::Healthcare:
      return c.healthcare_investment;
  }
  return 0.0;
}

bool apply_decision_value(gsg::WorldState& world, std::string_view country_id,
                          DecisionField field, double value) noexcept {
  switch (field) {
    case DecisionField::Agriculture:
      return world.set_agriculture_spending(country_id, value);
    case DecisionField::Energy:
      return world.set_energy_spending(country_id, value);
    case DecisionField::Materials:
      return world.set_materials_spending(country_id, value);
    case DecisionField::Research:
      return world.set_research_spending(country_id, value);
    case DecisionField::Military:
      return world.set_military_spending(country_id, value);
    case DecisionField::Tax:
      return world.set_tax_rate(country_id, value);
    case DecisionField::Stability:
      return world.set_stability_spending(country_id, value);
    case DecisionField::Education:
      return world.set_education_investment(country_id, value);
    case DecisionField::Healthcare:
      return world.set_healthcare_investment(country_id, value);
  }
  return false;
}

[[nodiscard]] std::string format_decision_value(double v) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%.2f", v);
  return buf;
}

DecisionsUi build_decisions_ui() {
  DecisionsUi d;
  constexpr int panel_x = 8;
  constexpr int panel_y = 184;
  constexpr int panel_w = 360;
  constexpr int row_h = 22;
  constexpr int rows_n = 9;
  constexpr int foreign_block = 96;
  const int panel_h = 36 + rows_n * row_h + foreign_block + 36;

  d.panel = d.ui.add_panel({panel_x, panel_y, panel_w, panel_h}, 30);
  d.title = d.ui.add_label(panel_x + 10, panel_y + 8, "Decisions (you)", 31);
  d.close_btn =
      d.ui.add_button({panel_x + panel_w - 70, panel_y + 6, 60, 18}, "Close", 32);

  static constexpr DecisionField k_fields[] = {
      DecisionField::Agriculture, DecisionField::Energy,
      DecisionField::Materials,   DecisionField::Research,
      DecisionField::Military,    DecisionField::Tax,
      DecisionField::Stability,   DecisionField::Education,
      DecisionField::Healthcare,
  };
  static constexpr const char* k_names[] = {
      "Agriculture", "Energy",    "Materials", "Research", "Military",
      "Tax rate",    "Stability", "Education", "Healthcare",
  };
  d.rows.reserve(rows_n);
  for (int i = 0; i < rows_n; ++i) {
    const int y = panel_y + 32 + i * row_h;
    DecisionRow row;
    row.field = k_fields[i];
    row.name = k_names[i];
    row.name_label = d.ui.add_label(panel_x + 10, y + 4, k_names[i], 31);
    row.value_label = d.ui.add_label(panel_x + 130, y + 4, "0.00", 31);
    row.minus_btn =
        d.ui.add_button({panel_x + 190, y, 28, 18}, "-", 32);
    row.plus_btn =
        d.ui.add_button({panel_x + 224, y, 28, 18}, "+", 32);
    d.rows.push_back(row);
  }

  const int fy = panel_y + 32 + rows_n * row_h + 8;
  d.foreign_title =
      d.ui.add_label(panel_x + 10, fy, "Foreign: select a country", 31);
  d.foreign_status = d.ui.add_label(panel_x + 10, fy + 16, "-", 31);
  d.sanction_btn =
      d.ui.add_button({panel_x + 10, fy + 36, 100, 20}, "Sanction", 32);
  d.lift_btn =
      d.ui.add_button({panel_x + 118, fy + 36, 100, 20}, "Lift sanct.", 32);
  d.aid_btn =
      d.ui.add_button({panel_x + 226, fy + 36, 100, 20}, "Send aid", 32);
  d.war_btn =
      d.ui.add_button({panel_x + 10, fy + 60, 100, 20}, "Declare war", 32);
  d.peace_btn =
      d.ui.add_button({panel_x + 118, fy + 60, 100, 20}, "Make peace", 32);

  d.open = false;
  // Hide until opened (set via set_decisions_open).
  (void)d.ui.set_visible(d.panel, false);
  (void)d.ui.set_visible(d.title, false);
  (void)d.ui.set_visible(d.close_btn, false);
  for (const auto& row : d.rows) {
    (void)d.ui.set_visible(row.name_label, false);
    (void)d.ui.set_visible(row.value_label, false);
    (void)d.ui.set_visible(row.minus_btn, false);
    (void)d.ui.set_visible(row.plus_btn, false);
  }
  (void)d.ui.set_visible(d.foreign_title, false);
  (void)d.ui.set_visible(d.foreign_status, false);
  (void)d.ui.set_visible(d.sanction_btn, false);
  (void)d.ui.set_visible(d.lift_btn, false);
  (void)d.ui.set_visible(d.aid_btn, false);
  (void)d.ui.set_visible(d.war_btn, false);
  (void)d.ui.set_visible(d.peace_btn, false);
  return d;
}

void set_decisions_open(DecisionsUi& d, bool open) {
  d.open = open;
  (void)d.ui.set_visible(d.panel, open);
  (void)d.ui.set_visible(d.title, open);
  (void)d.ui.set_visible(d.close_btn, open);
  for (const auto& row : d.rows) {
    (void)d.ui.set_visible(row.name_label, open);
    (void)d.ui.set_visible(row.value_label, open);
    (void)d.ui.set_visible(row.minus_btn, open);
    (void)d.ui.set_visible(row.plus_btn, open);
  }
  (void)d.ui.set_visible(d.foreign_title, open);
  (void)d.ui.set_visible(d.foreign_status, open);
  (void)d.ui.set_visible(d.sanction_btn, open);
  (void)d.ui.set_visible(d.lift_btn, open);
  (void)d.ui.set_visible(d.aid_btn, open);
  (void)d.ui.set_visible(d.war_btn, open);
  (void)d.ui.set_visible(d.peace_btn, open);
}

void refresh_decisions_values(DecisionsUi& d, const gsg::WorldState& world) {
  const auto& player_id = world.player_country();
  const auto* player = world.find_country(player_id);
  for (const auto& row : d.rows) {
    if (!player) {
      (void)d.ui.set_label_text(row.value_label, "-");
      continue;
    }
    (void)d.ui.set_label_text(
        row.value_label, format_decision_value(read_decision_value(*player, row.field)));
  }
}

void refresh_decisions_foreign(DecisionsUi& d, const gsg::WorldState& world,
                               const std::optional<PlaceSelection>& selection) {
  const auto& player_id = world.player_country();
  if (!selection || !selection->place.found || selection->place.iso.empty()) {
    (void)d.ui.set_label_text(d.foreign_title, "Foreign: select a country");
    (void)d.ui.set_label_text(d.foreign_status, "Click the globe to aim");
    return;
  }
  const auto* target =
      find_sim_country(world, selection->place.iso);
  if (!target) {
    (void)d.ui.set_label_text(d.foreign_title, "Foreign: unknown country");
    (void)d.ui.set_label_text(d.foreign_status, "-");
    return;
  }
  if (!player_id.empty() && target->id == player_id) {
    (void)d.ui.set_label_text(d.foreign_title, "Foreign: (your country)");
    (void)d.ui.set_label_text(d.foreign_status, "Select another country");
    return;
  }
  char title[96];
  std::snprintf(title, sizeof(title), "Foreign: %s",
                display_or_id(target->name, target->id).c_str());
  (void)d.ui.set_label_text(d.foreign_title, title);

  const bool sanctioned =
      !player_id.empty() && world.sanctioning(player_id, target->id);
  const bool wartime =
      !player_id.empty() && world.at_war(player_id, target->id);
  char status[96];
  std::snprintf(status, sizeof(status), "Sanction %s  War %s",
                sanctioned ? "ON" : "off", wartime ? "ON" : "off");
  (void)d.ui.set_label_text(d.foreign_status, status);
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
                  const gsg::globe::BorderGeometry* region_hl,
                  gsg::globe::BorderOverlayCache& region_hl_cache,
                  const gsg::globe::SelectionHighlight* region_hl_mesh,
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

  // Warm fill under the strokes so the CPU fallback matches the GPU shell.
  // Outline ribbons are the GPU path; here the thicker amber/cyan strokes
  // (below) are the outline, drawn after this tint.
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
    (void)status_ui.set_label_text(place_label, "-");
    (void)status_ui.set_label_text(region_label, "-");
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
    reset_default_camera(camera);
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
    gsg::globe::SelectionHighlight country_hl_mesh;
    gsg::globe::SelectionHighlight region_hl_mesh;
    std::string highlight_iso;
    std::string highlight_region_id;
    bool show_adm1 = false;

    const bool use_gpu = renderer.try_init_globe_gpu();
    bool gpu_adm1_uploaded = false;
    if (use_gpu) {
      std::vector<gsg::render::GlobeGpuVertex> verts;
      std::vector<std::uint32_t> indices;
      mesh_to_gpu_sphere(gpu_mesh, verts, indices);
      renderer.upload_globe_sphere(verts, indices);
      // Full-detail ADM0 on the GPU (no LOD while dragging).
      border_geometry_to_gpu_lines(adm0_geom, verts, indices, k_gpu_border_radius);
      renderer.upload_globe_borders(verts, indices);
      std::cerr << "GPU globe path enabled (full-detail ADM0 borders)\n";
    } else {
      std::cerr << "GPU globe init failed; using CPU present_rgba fallback\n";
    }

    const auto roster = load_roster_world();
    const auto country_choices = build_country_choices(roster);

    gsg::SimulationConfig sim_config{};
    sim_config.start_paused = true;
    gsg::Simulation sim{sim_config};
    gsg::ui::SimTimeController sim_time(sim_config.start_date);

    AppScreen screen = AppScreen::MainMenu;
    MainMenuUi main_menu = build_main_menu(window.width(), window.height());
    CountrySelectUi country_select =
        build_country_select(window.width(), window.height());
    int country_page = 0;
    refresh_country_page(country_select, country_choices, country_page);
    std::string menu_status = "Build 1.0";

    gsg::ui::Ui status_ui;
    (void)status_ui.add_panel({8, 8, 300, 168}, /*z=*/10);
    const auto status_label =
        status_ui.add_label(16, 12, "No selection", /*z=*/11);
    const auto place_label = status_ui.add_label(16, 28, "-", /*z=*/11);
    const auto region_label = status_ui.add_label(16, 44, "-", /*z=*/11);
    const auto adm1_label =
        status_ui.add_label(16, 60, "Regions OFF (R)", /*z=*/11);
    const auto time_label =
        status_ui.add_label(16, 76, sim_time.status_line(), /*z=*/11);
    const auto player_line0 =
        status_ui.add_label(16, 96, "Player -", /*z=*/11);
    const auto player_line1 =
        status_ui.add_label(16, 112, "Treasury -", /*z=*/11);
    const auto player_line2 =
        status_ui.add_label(16, 128, "Debt -", /*z=*/11);
    const auto frame_label =
        status_ui.add_label(16, 148, "frame -- ms", /*z=*/11);
    const auto save_btn =
        status_ui.add_button({320, 8, 72, 22}, "Save", /*z=*/12);
    const auto menu_btn =
        status_ui.add_button({400, 8, 72, 22}, "Menu", /*z=*/12);
    const auto decisions_btn =
        status_ui.add_button({480, 8, 96, 22}, "Decisions", /*z=*/12);

    DecisionsUi decisions = build_decisions_ui();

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

    auto clear_highlights = [&] {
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
    };

    auto upload_hl_gpu = [&](bool country, bool region) {
      if (!use_gpu) {
        return;
      }
      if (country) {
        upload_selection_highlight(renderer, country_hl_mesh, true);
      }
      if (region) {
        upload_selection_highlight(renderer, region_hl_mesh, false);
      }
    };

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
        // changes. Camera orbit/zoom updates viewProj each frame - no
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

    auto update_player_hud = [&] {
      const auto& player_id = sim.world().player_country();
      if (player_id.empty()) {
        (void)status_ui.set_label_text(player_line0, "Player (none)");
        (void)status_ui.set_label_text(player_line1, "Treasury -");
        (void)status_ui.set_label_text(player_line2, "Debt -  GDP -");
        return;
      }
      const auto summary = gsg::make_country_summary(
          sim.world(), sim_time.clock().current_date(), player_id);
      if (!summary) {
        (void)status_ui.set_label_text(player_line0, "Player (unknown)");
        (void)status_ui.set_label_text(player_line1, "Treasury -");
        (void)status_ui.set_label_text(player_line2, "Debt -  GDP -");
        return;
      }
      (void)status_ui.set_label_text(player_line0,
                                     format_summary_hud_line(*summary, 0));
      char tbuf[96];
      std::snprintf(tbuf, sizeof(tbuf), "Treasury %.1f", summary->treasury);
      (void)status_ui.set_label_text(player_line1, tbuf);
      std::snprintf(tbuf, sizeof(tbuf), "Debt %.1f  GDP %.1f", summary->debt,
                    summary->gdp);
      (void)status_ui.set_label_text(player_line2, tbuf);
    };

    auto enter_playing = [&] {
      screen = AppScreen::Playing;
      selection = std::nullopt;
      grab_point.reset();
      was_primary_down = false;
      set_decisions_open(decisions, false);
      // Always reopen on the default Africa framing with sun + planets visible.
      reset_default_camera(camera);
      clear_highlights();
      const auto& player_id = sim.world().player_country();
      if (!player_id.empty()) {
        apply_player_country_highlight(dataset, player_id, highlight_iso,
                                       country_hl_geom, country_hl_mesh,
                                       country_hl_cache, use_gpu, renderer);
      }
      sync_sim_time_from_sim(sim_time, sim);
      space_year = 0;
      space_doy = -1;
      space_backdrop_dirty = true;
      borders_need_refresh = true;
      dirty = true;
    };

    auto return_to_menu = [&] {
      screen = AppScreen::MainMenu;
      menu_status = "Build 1.0";
      layout_main_menu(main_menu, window.width(), window.height());
      (void)main_menu.ui.set_label_text(main_menu.status, menu_status);
      selection = std::nullopt;
      grab_point.reset();
      was_primary_down = false;
      set_decisions_open(decisions, false);
      clear_highlights();
      dirty = true;
    };

    auto toggle_decisions_panel = [&] {
      set_decisions_open(decisions, !decisions.open);
      if (decisions.open) {
        refresh_decisions_values(decisions, sim.world());
        refresh_decisions_foreign(decisions, sim.world(), selection);
      }
      dirty = true;
    };

    auto start_new_game_with_country = [&](const CountryChoice& choice) {
      gsg::SimulationConfig cfg{};
      cfg.start_paused = true;
      sim = gsg::Simulation{cfg};
      sim.load_world_data(roster);
      if (!sim.world().set_player_country(choice.id)) {
        menu_status = "Could not set player country.";
        screen = AppScreen::MainMenu;
        layout_main_menu(main_menu, window.width(), window.height());
        (void)main_menu.ui.set_label_text(main_menu.status, menu_status);
        dirty = true;
        return;
      }
      sim_time = gsg::ui::SimTimeController(cfg.start_date);
      enter_playing();
    };

    auto try_load_game = [&] {
      if (!save_exists()) {
        menu_status = "No save file found (gsg_save.txt).";
        (void)main_menu.ui.set_label_text(main_menu.status, menu_status);
        dirty = true;
        return;
      }
      try {
        gsg::SimulationConfig cfg{};
        cfg.start_paused = true;
        sim = gsg::Simulation{cfg};
        gsg::load_simulation(sim, k_save_path);
        if (sim.world().player_country().empty()) {
          menu_status = "Save has no player country.";
          (void)main_menu.ui.set_label_text(main_menu.status, menu_status);
          dirty = true;
          return;
        }
        enter_playing();
        menu_status = "Loaded gsg_save.txt";
      } catch (const std::exception& ex) {
        menu_status = std::string("Load failed: ") + ex.what();
        if (menu_status.size() > 48) {
          menu_status.resize(48);
        }
        (void)main_menu.ui.set_label_text(main_menu.status, menu_status);
        dirty = true;
      }
    };

    auto try_save_game = [&] {
      try {
        sync_sim_from_sim_time(sim, sim_time);
        gsg::save_simulation(sim, k_save_path);
        (void)status_ui.set_label_text(frame_label, "Saved gsg_save.txt");
      } catch (const std::exception& ex) {
        (void)status_ui.set_label_text(frame_label,
                                       std::string("Save failed: ") + ex.what());
      }
      dirty = true;
    };

    gsg::draw::UiTheme theme{};
    theme.panel = {28, 32, 38, 255};
    theme.label = {230, 230, 230, 255};
    theme.button_normal = {70, 90, 110, 255};
    theme.button_hover = {90, 120, 150, 255};
    theme.button_pressed = {50, 70, 90, 255};
    theme.button_text = {240, 240, 240, 255};

    using clock = std::chrono::steady_clock;
    auto last_tick = clock::now();

    while (window.pump_events()) {
      const auto now = clock::now();
      const double dt =
          std::chrono::duration<double>(now - last_tick).count();
      last_tick = now;

      if (window.consume_resize() && !window.is_minimized()) {
        renderer.resize(window.width(), window.height());
        framebuffer = gsg::draw::Image(window.width(), window.height());
        space_backdrop_dirty = true;
        if (screen == AppScreen::MainMenu) {
          layout_main_menu(main_menu, window.width(), window.height());
          (void)main_menu.ui.set_label_text(main_menu.status, menu_status);
        } else if (screen == AppScreen::CountrySelect) {
          country_select = build_country_select(window.width(), window.height());
          refresh_country_page(country_select, country_choices, country_page);
        } else {
          gsg::ui::layout_controls_legend(status_ui, legend, window.width(),
                                          window.height());
        }
        dirty = true;
        borders_need_refresh = true;
      }

      const auto keys = window.consume_keys();
      const auto pointer = window.consume_pointer();
      const bool primary_down = pointer.primary_down;

      if (keys.had_input && keys.quit) {
        window.request_close();
      }

      if (screen == AppScreen::MainMenu) {
        gsg::ui::PointerInput pin{pointer.x, pointer.y, primary_down};
        main_menu.ui.update(pin);
        if (pointer.click) {
          const auto hit =
              main_menu.ui.hit_test(pointer.click_x, pointer.click_y);
          if (hit == main_menu.new_game) {
            screen = AppScreen::CountrySelect;
            country_page = 0;
            country_select =
                build_country_select(window.width(), window.height());
            refresh_country_page(country_select, country_choices, country_page);
            dirty = true;
          } else if (hit == main_menu.load_game) {
            try_load_game();
          } else if (hit == main_menu.quit) {
            window.request_close();
          }
        }
        dirty = true;
      } else if (screen == AppScreen::CountrySelect) {
        if (keys.menu_back) {
          return_to_menu();
        }
        gsg::ui::PointerInput pin{pointer.x, pointer.y, primary_down};
        country_select.ui.update(pin);
        if (pointer.click) {
          const auto hit =
              country_select.ui.hit_test(pointer.click_x, pointer.click_y);
          const int page_count = std::max(
              1, (static_cast<int>(country_choices.size()) +
                  k_country_page_size - 1) /
                     k_country_page_size);
          if (hit == country_select.back) {
            return_to_menu();
          } else if (hit == country_select.prev) {
            country_page = std::max(0, country_page - 1);
            refresh_country_page(country_select, country_choices, country_page);
            dirty = true;
          } else if (hit == country_select.next) {
            country_page = std::min(page_count - 1, country_page + 1);
            refresh_country_page(country_select, country_choices, country_page);
            dirty = true;
          } else {
            for (std::size_t i = 0; i < country_select.country_buttons.size();
                 ++i) {
              if (hit != country_select.country_buttons[i]) {
                continue;
              }
              const int idx = country_page * k_country_page_size +
                              static_cast<int>(i);
              if (idx >= 0 && idx < static_cast<int>(country_choices.size())) {
                start_new_game_with_country(
                    country_choices[static_cast<std::size_t>(idx)]);
              }
              break;
            }
          }
        }
        dirty = true;
      } else if (screen == AppScreen::Playing) {
        // Wall-clock → day ticks via SimTimeController, then catch the live
        // simulation up so economy/politics advance with the displayed date.
        if (sim_time.update(dt) > 0) {
          dirty = true;
        }
        while (sim.clock().day_index() < sim_time.clock().day_index()) {
          sim.world().advance_day(sim.rng());
          sim.clock().tick_one_day();
        }
        sim.clock().set_paused(sim_time.clock().paused());
        sim.clock().set_speed(sim_time.clock().speed());

        if (keys.had_input) {
          if (keys.toggle_legend) {
            (void)gsg::ui::toggle_controls_legend(status_ui, legend);
            dirty = true;
          }
          if (keys.toggle_decisions) {
            toggle_decisions_panel();
          }
          if (keys.toggle_adm1) {
            show_adm1 = !show_adm1;
            borders_need_refresh = true;
            if (use_gpu && show_adm1 && !gpu_adm1_uploaded) {
              std::vector<gsg::render::GlobeGpuVertex> verts;
              std::vector<std::uint32_t> indices;
              border_geometry_to_gpu_lines(adm1_geom, verts, indices,
                                           k_gpu_border_radius);
              renderer.upload_globe_adm1(verts, indices);
              gpu_adm1_uploaded = true;
            }
            dirty = true;
          }
          if (keys.toggle_pause) {
            sim_time.toggle_pause();
            dirty = true;
          }
          if (keys.speed_1) {
            sim_time.set_speed_days_per_second(
                gsg::ui::SimTimeController::k_speed_day);
            dirty = true;
          }
          if (keys.speed_7) {
            sim_time.set_speed_days_per_second(
                gsg::ui::SimTimeController::k_speed_week);
            dirty = true;
          }
          if (keys.speed_30) {
            sim_time.set_speed_days_per_second(
                gsg::ui::SimTimeController::k_speed_month);
            dirty = true;
          }
          if (keys.speed_faster) {
            sim_time.cycle_speed_faster();
            dirty = true;
          }
          if (keys.speed_slower) {
            sim_time.cycle_speed_slower();
            dirty = true;
          }
          if (keys.save_game) {
            try_save_game();
          }
          if (keys.menu_back) {
            return_to_menu();
          }
        }

        gsg::ui::PointerInput pin{pointer.x, pointer.y, primary_down};
        status_ui.update(pin);
        if (decisions.open) {
          decisions.ui.update(pin);
          refresh_decisions_values(decisions, sim.world());
          refresh_decisions_foreign(decisions, sim.world(), selection);
        }
        bool clicked_ui = false;
        if (pointer.click) {
          if (decisions.open) {
            const auto dhit =
                decisions.ui.hit_test(pointer.click_x, pointer.click_y);
            if (dhit) {
              clicked_ui = true;
              if (dhit == decisions.close_btn) {
                set_decisions_open(decisions, false);
                dirty = true;
              } else {
                const auto& player_id = sim.world().player_country();
                for (const auto& row : decisions.rows) {
                  if (dhit != row.minus_btn && dhit != row.plus_btn) {
                    continue;
                  }
                  if (player_id.empty()) {
                    break;
                  }
                  const auto* player = sim.world().find_country(player_id);
                  if (!player) {
                    break;
                  }
                  double v = read_decision_value(*player, row.field);
                  if (dhit == row.minus_btn) {
                    v -= k_decision_step;
                  } else {
                    v += k_decision_step;
                  }
                  (void)apply_decision_value(sim.world(), player_id, row.field,
                                             v);
                  refresh_decisions_values(decisions, sim.world());
                  dirty = true;
                  break;
                }

                const auto* target =
                    (selection && selection->place.found)
                        ? find_sim_country(sim.world(), selection->place.iso)
                        : nullptr;
                const bool foreign_ok =
                    target && !player_id.empty() && target->id != player_id;
                if (foreign_ok) {
                  if (dhit == decisions.sanction_btn) {
                    (void)sim.world().set_sanction(player_id, target->id, true);
                    (void)decisions.ui.set_label_text(decisions.foreign_status,
                                                      "Imposed sanction");
                    dirty = true;
                  } else if (dhit == decisions.lift_btn) {
                    (void)sim.world().set_sanction(player_id, target->id,
                                                   false);
                    (void)decisions.ui.set_label_text(decisions.foreign_status,
                                                      "Lifted sanction");
                    dirty = true;
                  } else if (dhit == decisions.aid_btn) {
                    if (sim.world().send_aid(player_id, target->id,
                                             k_aid_amount)) {
                      char msg[64];
                      std::snprintf(msg, sizeof(msg), "Sent aid %.0f",
                                    k_aid_amount);
                      (void)decisions.ui.set_label_text(
                          decisions.foreign_status, msg);
                    } else {
                      (void)decisions.ui.set_label_text(
                          decisions.foreign_status, "Aid failed");
                    }
                    dirty = true;
                  } else if (dhit == decisions.war_btn) {
                    (void)sim.world().set_war(player_id, target->id, true);
                    (void)decisions.ui.set_label_text(decisions.foreign_status,
                                                      "War declared");
                    dirty = true;
                  } else if (dhit == decisions.peace_btn) {
                    (void)sim.world().set_war(player_id, target->id, false);
                    (void)decisions.ui.set_label_text(decisions.foreign_status,
                                                      "Peace made");
                    dirty = true;
                  }
                  refresh_decisions_foreign(decisions, sim.world(), selection);
                } else if (dhit == decisions.sanction_btn ||
                           dhit == decisions.lift_btn ||
                           dhit == decisions.aid_btn ||
                           dhit == decisions.war_btn ||
                           dhit == decisions.peace_btn) {
                  (void)decisions.ui.set_label_text(
                      decisions.foreign_status,
                      "Select a foreign country first");
                  dirty = true;
                }
              }
            }
          }
          if (!clicked_ui) {
            const auto hit =
                status_ui.hit_test(pointer.click_x, pointer.click_y);
            if (hit == save_btn) {
              try_save_game();
              clicked_ui = true;
            } else if (hit == menu_btn) {
              return_to_menu();
              clicked_ui = true;
            } else if (hit == decisions_btn) {
              toggle_decisions_panel();
              clicked_ui = true;
            } else if (hit) {
              // Click on status panel / legend - don't pick the globe.
              clicked_ui = true;
            }
          }
        }

        if (!clicked_ui && screen == AppScreen::Playing && pointer.had_input) {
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
            const auto hit = gsg::globe::pick_globe(
                camera, pointer.click_x, pointer.click_y, window.width(),
                window.height(), 1.f);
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
                  const auto rings =
                      adm0_rings_for_iso(dataset, highlight_iso);
                  country_hl_geom =
                      gsg::globe::build_border_geometry(rings, 1.f);
                  country_hl_mesh = gsg::globe::build_selection_highlight(
                      rings, gsg::globe::country_highlight_style());
                  country_hl_cache = {};
                }
                if (selection->place.has_region &&
                    !selection->place.region_id.empty()) {
                  if (country_changed ||
                      selection->place.region_id != highlight_region_id) {
                    highlight_region_id = selection->place.region_id;
                    const auto rings = adm1_rings_for_region(
                        dataset, highlight_iso, highlight_region_id);
                    region_hl_geom =
                        gsg::globe::build_border_geometry(rings, 1.f);
                    region_hl_mesh = gsg::globe::build_selection_highlight(
                        rings, gsg::globe::region_highlight_style());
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
        }

        if (was_primary_down && !primary_down) {
          borders_need_refresh = true;
          dirty = true;
          grab_point.reset();
        }
        was_primary_down = primary_down;
      }

      if (window.is_minimized()) {
        continue;
      }

      if (screen == AppScreen::MainMenu || screen == AppScreen::CountrySelect) {
        framebuffer.clear(gsg::draw::Rgba{18, 22, 28, 255});
        if (screen == AppScreen::MainMenu) {
          gsg::draw::paint_ui(framebuffer, main_menu.ui, theme);
        } else {
          gsg::draw::paint_ui(framebuffer, country_select.ui, theme);
        }
        renderer.present_rgba(framebuffer.bytes().data(), framebuffer.width(),
                              framebuffer.height());
        dirty = false;
        continue;
      }

      if (dirty && screen == AppScreen::Playing) {
        const bool interactive = primary_down && pointer.dragging;
        const auto frame_t0 = clock::now();
        refresh_space_backdrop(camera, /*camera_moved=*/true);
        update_player_hud();

        if (use_gpu) {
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
            (void)status_ui.set_label_text(place_label, "-");
            (void)status_ui.set_label_text(region_label, "-");
          }
          (void)status_ui.set_label_text(
              adm1_label, show_adm1 ? "Regions ON (R)" : "Regions OFF (R)");
          (void)status_ui.set_label_text(time_label, sim_time.status_line());

          char frame_buf[64];
          std::snprintf(frame_buf, sizeof(frame_buf),
                        interactive ? "GPU drag %.1f ms" : "GPU frame %.1f ms",
                        last_gpu_frame_ms);
          (void)status_ui.set_label_text(frame_label, frame_buf);

          gsg::draw::paint_ui(framebuffer, status_ui, theme);
          if (decisions.open) {
            refresh_decisions_values(decisions, sim.world());
            refresh_decisions_foreign(decisions, sim.world(), selection);
            gsg::draw::paint_ui(framebuffer, decisions.ui, theme);
          }

          const float aspect = static_cast<float>(window.width()) /
                               static_cast<float>(window.height());
          const auto constants = make_globe_constants(camera, aspect);
          renderer.present_globe(constants, show_adm1 && gpu_adm1_uploaded,
                                 framebuffer.bytes().data(),
                                 framebuffer.width(), framebuffer.height());
          last_gpu_frame_ms =
              std::chrono::duration<double, std::milli>(clock::now() - frame_t0)
                  .count();
          borders_need_refresh = false;
        } else {
          const bool update_borders = borders_need_refresh;
          const gsg::globe::BorderGeometry* chl =
              country_hl_geom.rings.empty() ? nullptr : &country_hl_geom;
          const gsg::globe::BorderGeometry* rhl =
              region_hl_geom.rings.empty() ? nullptr : &region_hl_geom;
          double border_ms = 0.0;
          redraw_scene(framebuffer, camera, space_backdrop, adm0_geom,
                       adm0_lod, adm0_cache, adm1_geom, adm1_lod, adm1_cache,
                       chl, country_hl_cache, &country_hl_mesh, rhl,
                       region_hl_cache, &region_hl_mesh, show_adm1,
                       update_borders, interactive, &border_ms, selection,
                       sim_time, status_ui, status_label, place_label,
                       region_label, adm1_label, time_label);
          // Player HUD + save/menu/decisions buttons are part of status_ui;
          // paint again after redraw_scene so buttons stay on top of the panel.
          gsg::draw::paint_ui(framebuffer, status_ui, theme);
          if (decisions.open) {
            refresh_decisions_values(decisions, sim.world());
            refresh_decisions_foreign(decisions, sim.world(), selection);
            gsg::draw::paint_ui(framebuffer, decisions.ui, theme);
          }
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
          gsg::draw::paint_ui(framebuffer, status_ui, theme);
          if (decisions.open) {
            gsg::draw::paint_ui(framebuffer, decisions.ui, theme);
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
