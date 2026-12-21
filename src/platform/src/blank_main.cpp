#include "gsg/borders/borders.hpp"
#include "gsg/borders/lookup.hpp"
#include "gsg/data/loader.hpp"
#include "gsg/text/raster.hpp"
#include "gsg/draw/image.hpp"
#include "gsg/draw/paint.hpp"
#include "gsg/globe/border_overlay.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/controls.hpp"
#include "gsg/globe/highlight.hpp"
#include "gsg/globe/map_view.hpp"
#include "gsg/globe/mesh.hpp"
#include "gsg/globe/pick.hpp"
#include "gsg/globe/polyline.hpp"
#include "gsg/globe/shade.hpp"
#include "gsg/globe/solar.hpp"
#include "gsg/platform/window.hpp"
#include "gsg/render/globe_gpu.hpp"
#include "gsg/render/renderer.hpp"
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
#include "gsg/sim/report.hpp"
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

#include <algorithm>
#include <cctype>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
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

#ifndef GSG_BORDERS_MANIFEST
#error "GSG_BORDERS_MANIFEST must be set to the border manifest path"
#endif

#ifndef GSG_BATTLE_FONT_PATH
#define GSG_BATTLE_FONT_PATH "data/fonts/JetBrainsMono-Medium.ttf"
#endif
#ifndef GSG_BATTLE_FONT_BOLD_PATH
#define GSG_BATTLE_FONT_BOLD_PATH "data/fonts/JetBrainsMono-Bold.ttf"
#endif
#ifndef GSG_UI_FONT_PATH
#define GSG_UI_FONT_PATH "data/fonts/Inter-Variable.ttf"
#define GSG_ICON_FONT_PATH "data/fonts/tabler-icons-subset.ttf"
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
/// Selection highlight is not a line shell: the line shader drops anything
/// past radius^2 * 1.0002, which discarded the old 1.003/1.004 outlines.
/// Highlights are triangle meshes from build_selection_highlight.
constexpr float k_gpu_border_radius = 1.0f;

// Strategic engagement -> tactical battle setup (the manual fight).
gsg::tactical::ForceDesc to_force_desc(const gsg::ForceSide& side) {
  gsg::tactical::ForceDesc f;
  f.company_id = side.company != 0 ? std::to_string(side.company) : std::string{};
  f.country_id = side.country;
  f.display_name = side.name;
  f.troops = std::max(1, side.troops);
  f.vehicles = std::max(0, side.vehicles);
  f.quality01 = static_cast<float>(std::clamp(side.quality01, 0.0, 1.0));
  f.morale01 = static_cast<float>(std::clamp(side.morale01, 0.0, 1.0));
  // The company's named lead squad, wounds and experience carried over from
  // its last battle (fix log item 7).
  for (const auto& m : side.lead_squad) {
    gsg::tactical::SquadMember t;
    t.name = m.name;
    t.role = static_cast<gsg::tactical::UnitRole>(
        std::min<int>(m.role, static_cast<int>(gsg::tactical::UnitRole::Vehicle)));
    t.health01 = static_cast<float>(std::clamp(m.health01, 0.0, 1.0));
    t.experience01 = static_cast<float>(std::clamp(m.experience01, 0.0, 1.0));
    f.lead_squad.push_back(std::move(t));
  }
  // The company's own units and veterans (fix log item 6). A garrison has
  // no unit list, so its mix stays unknown.
  auto n = [&](gsg::UnitKind k) { return static_cast<int>(side.units[static_cast<std::size_t>(k)]); };
  f.mix.rifle = n(gsg::UnitKind::Rifle);
  f.mix.mechanized = n(gsg::UnitKind::Mechanized);
  f.mix.tank = n(gsg::UnitKind::Tank);
  f.mix.recon = n(gsg::UnitKind::Recon);
  f.mix.artillery = n(gsg::UnitKind::Artillery);
  f.mix.antitank = n(gsg::UnitKind::AntiTank);
  f.experience01 = static_cast<float>(std::clamp(side.experience01, 0.0, 1.0));
  return f;
}

gsg::tactical::EngagementSetup to_battle_setup(const gsg::EngagementInput& in,
                                               const gsg::RegionGeo* geo = nullptr) {
  gsg::tactical::EngagementSetup s;
  s.engagement_id = std::to_string(in.id);
  s.region_id = in.region;
  std::string sector = in.region_name.empty() ? in.region : in.region_name;
  std::transform(sector.begin(), sector.end(), sector.begin(), [](unsigned char ch) {
    return static_cast<char>(std::toupper(ch));
  });
  s.sector_name = sector + " // SECTOR " + std::to_string(in.id % 9 + 1);
  switch (in.terrain) {
  case gsg::Terrain::Urban: s.terrain = gsg::tactical::Terrain::Urban; break;
  case gsg::Terrain::Desert: s.terrain = gsg::tactical::Terrain::Desert; break;
  case gsg::Terrain::Forest: s.terrain = gsg::tactical::Terrain::Forest; break;
  case gsg::Terrain::Mountain: s.terrain = gsg::tactical::Terrain::Mountain; break;
  default: s.terrain = gsg::tactical::Terrain::Plains; break;
  }
  // Pick the battlefield biome (arctic, jungle, industrial...) from geography.
  if (geo != nullptr) {
    s.terrain = gsg::tactical::refine_biome(
        s.terrain, geo->lat,
        geo->deposits[static_cast<std::size_t>(gsg::ResourceKind::Minerals)],
        geo->deposits[static_cast<std::size_t>(gsg::ResourceKind::Timber)]);
  }
  s.seed = in.seed != 0 ? in.seed : 1;
  s.attacker = to_force_desc(in.attacker);
  s.defender = to_force_desc(in.defender);
  s.player_is_attacker = in.player_is_attacker;
  return s;
}

// A free tactical view of `region` with no engagement: the player's company
// there (or a patrol of the player's army) on the region's ground, no enemy.
gsg::tactical::EngagementSetup patrol_setup(const gsg::WorldState& world,
                                            const std::string& region,
                                            const gsg::RegionGeo* geo,
                                            std::uint64_t seed) {
  gsg::tactical::EngagementSetup s = gsg::tactical::make_sample_setup(seed);
  s.patrol = true;
  s.engagement_id.clear();
  s.region_id = region;
  s.player_is_attacker = true;
  std::string name = region;
  for (const auto& r : world.regions()) {
    if (r.id == region) {
      name = r.name.empty() ? r.id : r.name;
      break;
    }
  }
  std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) {
    return static_cast<char>(std::toupper(ch));
  });
  s.sector_name = name + " // SECTOR " + std::to_string(seed % 9 + 1);
  gsg::tactical::Terrain base = gsg::tactical::Terrain::Plains;
  if (geo != nullptr) {
    switch (geo->terrain) {
    case gsg::Terrain::Urban: base = gsg::tactical::Terrain::Urban; break;
    case gsg::Terrain::Desert: base = gsg::tactical::Terrain::Desert; break;
    case gsg::Terrain::Forest: base = gsg::tactical::Terrain::Forest; break;
    case gsg::Terrain::Mountain: base = gsg::tactical::Terrain::Mountain; break;
    default: break;
    }
    base = gsg::tactical::refine_biome(
        base, geo->lat, geo->deposits[static_cast<std::size_t>(gsg::ResourceKind::Minerals)],
        geo->deposits[static_cast<std::size_t>(gsg::ResourceKind::Timber)]);
  }
  s.terrain = base;
  const std::string& player = world.player_country();
  s.attacker.country_id = player;
  s.attacker.company_id.clear();
  if (const auto* c = world.find_country(player)) {
    s.attacker.display_name = c->name + " Patrol";
  }
  // Prefer the strongest of the player's companies standing in the region.
  const gsg::Company* best = nullptr;
  for (const auto& c : world.forces().companies()) {
    if (c.owner == player && c.region == region && (best == nullptr || c.troops > best->troops)) {
      best = &c;
    }
  }
  if (best != nullptr) {
    s.attacker.company_id = std::to_string(best->id);
    s.attacker.display_name = best->name;
    s.attacker.troops = std::max(1, best->troops);
    s.attacker.vehicles = std::max(0, best->vehicles);
    s.attacker.quality01 = static_cast<float>(std::clamp(best->experience, 0.0, 1.0));
    s.attacker.morale01 = static_cast<float>(std::clamp(best->morale, 0.0, 1.0));
  }
  s.defender.troops = 0;
  s.defender.vehicles = 0;
  return s;
}

gsg::EngagementOutcome to_outcome(const gsg::tactical::EngagementResult& r) {
  gsg::EngagementOutcome o;
  switch (r.outcome) {
  case gsg::tactical::Outcome::AttackerWon: o.winner = gsg::EngagementWinner::Attacker; break;
  case gsg::tactical::Outcome::DefenderWon: o.winner = gsg::EngagementWinner::Defender; break;
  default: o.winner = gsg::EngagementWinner::Inconclusive; break;
  }
  o.attacker_killed = r.attacker_killed;
  o.attacker_wounded = r.attacker_wounded;
  o.defender_killed = r.defender_killed;
  o.defender_wounded = r.defender_wounded;
  o.attacker_vehicles_lost = r.attacker_vehicles_lost;
  o.defender_vehicles_lost = r.defender_vehicles_lost;
  o.territory_secured01 = static_cast<double>(r.territory_secured01);
  o.played_manually = true;
  // Fix log item 7: experience, damage and the lead squad go back too.
  o.attacker_experience_gain = static_cast<double>(r.attacker_experience_gain);
  o.defender_experience_gain = static_cast<double>(r.defender_experience_gain);
  o.damage01 = static_cast<double>(r.damage01);
  std::vector<gsg::SquadMember> squad;
  for (const auto& m : r.lead_squad) {
    squad.push_back({m.name, static_cast<std::uint8_t>(m.role),
                     static_cast<double>(m.health01), static_cast<double>(m.experience01)});
  }
  if (r.lead_squad_is_attacker) {
    o.attacker_squad_known = true;
    o.attacker_squad = std::move(squad);
  } else {
    o.defender_squad_known = true;
    o.defender_squad = std::move(squad);
  }
  return o;
}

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
    const gsg::borders::LookupResult& place, const gsg::WorldState& world) {
  if (!place.found) {
    return k_empty_place;
  }
  if (!place.has_region) {
    return "No region";
  }
  const gsg::RegionState* live = nullptr;
  for (const auto& region : world.regions()) {
    if (region.id == place.region_id) {
      live = &region;
      break;
    }
  }
  const std::string name =
      live ? display_or_id(live->name, live->id)
           : display_or_id(place.region_name, place.region_id);
  if (!live) {
    return name;
  }
  char buf[160];
  const double pop = live->population;
  if (pop >= 1000000.0) {
    std::snprintf(buf, sizeof(buf), "%s  %.1fM  unrest %.0f%%", name.c_str(),
                  pop / 1000000.0, live->unrest * 100.0);
  } else if (pop >= 1000.0) {
    std::snprintf(buf, sizeof(buf), "%s  %.0fk  unrest %.0f%%", name.c_str(),
                  pop / 1000.0, live->unrest * 100.0);
  } else {
    std::snprintf(buf, sizeof(buf), "%s  %.0f  unrest %.0f%%", name.c_str(), pop,
                  live->unrest * 100.0);
  }
  const gsg::UnrestStage stage = gsg::unrest_stage(*live);
  if (stage == gsg::UnrestStage::Calm) {
    return buf;
  }
  return std::string(buf) + "  " + std::string(gsg::unrest_stage_name(stage));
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

struct GroupedRegions {
  // geoBoundaries ADM1 id -> simulation region id.
  std::unordered_map<std::string, std::string> adm1_to_sim;
  // One dissolved outline per sim region (or per unmapped ADM1).
  std::unordered_map<std::string, std::vector<gsg::globe::LatLonRing>> outlines;
  std::vector<gsg::globe::LatLonRing> all;
};

[[nodiscard]] GroupedRegions build_grouped_regions(
    const gsg::borders::Dataset& dataset, const std::filesystem::path& csv_path) {
  GroupedRegions out;
  std::ifstream in(csv_path);
  if (in) {
    std::string line;
    std::getline(in, line);
    while (std::getline(in, line)) {
      const auto c1 = line.find(',');
      if (c1 == std::string::npos) {
        continue;
      }
      const auto c2 = line.find(',', c1 + 1);
      if (c2 == std::string::npos) {
        continue;
      }
      const auto c3 = line.find(',', c2 + 1);
      std::string sim_id = line.substr(c1 + 1, c2 - c1 - 1);
      std::string adm1 = c3 == std::string::npos
                             ? line.substr(c2 + 1)
                             : line.substr(c2 + 1, c3 - c2 - 1);
      if (!sim_id.empty() && !adm1.empty()) {
        out.adm1_to_sim.emplace(std::move(adm1), std::move(sim_id));
      }
    }
  }
  std::unordered_map<std::string, std::vector<gsg::globe::LatLonRing>> buckets;
  for (const auto& country : dataset.countries) {
    for (const auto& region : country.regions) {
      std::string key = region.id;
      if (const auto it = out.adm1_to_sim.find(region.id); it != out.adm1_to_sim.end()) {
        key = it->second;
      }
      auto& dest = buckets[key];
      dest.reserve(dest.size() + region.rings.size());
      for (const auto& ring : region.rings) {
        dest.push_back(ring_to_latlon(ring));
      }
    }
  }
  // ~63M ADM1 points across ~1,170 buckets. Buckets are independent, so
  // dissolve them in parallel, then assemble in bucket order.
  std::vector<std::pair<const std::string*, std::vector<gsg::globe::LatLonRing>*>>
      work;
  work.reserve(buckets.size());
  for (auto& [id, rings] : buckets) {
    work.emplace_back(&id, &rings);
  }
  std::vector<std::vector<gsg::globe::LatLonRing>> dissolved(work.size());
  std::vector<std::size_t> order(work.size());
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::for_each(std::execution::par, order.begin(), order.end(),
                [&](std::size_t i) {
                  dissolved[i] = gsg::globe::dissolve_shared_edges(*work[i].second);
                });
  out.all.reserve(buckets.size() * 2);
  for (std::size_t i = 0; i < work.size(); ++i) {
    if (dissolved[i].empty()) {
      dissolved[i] = std::move(*work[i].second);
    }
    auto& stored = out.outlines[*work[i].first];
    stored = std::move(dissolved[i]);
    out.all.insert(out.all.end(), stored.begin(), stored.end());
    // This bucket's raw copy is no longer used; free it now, not at return.
    *work[i].second = {};
  }
  return out;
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
  Infrastructure,
  PublicSpending,
  DebtRepayment,
  Policing,
  Welfare,
  AntiCorruption,
};

constexpr double k_decision_step = 0.05;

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
    case DecisionField::Infrastructure:
      return c.infrastructure_investment;
    case DecisionField::PublicSpending:
      return c.spending_level;
    case DecisionField::DebtRepayment:
      return c.debt_repayment;
    case DecisionField::Policing:
      return c.policing_spending;
    case DecisionField::Welfare:
      return c.welfare_spending;
    case DecisionField::AntiCorruption:
      return c.anti_corruption_spending;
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
    case DecisionField::Infrastructure:
      return world.set_infrastructure_investment(country_id, value);
    case DecisionField::PublicSpending:
      return world.set_spending_level(country_id, value);
    case DecisionField::DebtRepayment:
      return world.set_debt_repayment(country_id, value);
    case DecisionField::Policing:
      return world.set_policing_spending(country_id, value);
    case DecisionField::Welfare:
      return world.set_welfare_spending(country_id, value);
    case DecisionField::AntiCorruption:
      return world.set_anti_corruption_spending(country_id, value);
  }
  return false;
}

// Slider levels run from 0 to 1 and show as a whole percentage.
[[nodiscard]] std::string format_decision_value(double v) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%.0f%%", v * 100.0);
  return buf;
}

// Same order as the policy page rows (play_hud.hpp): five per column.
constexpr DecisionField k_policy_fields[] = {
    DecisionField::Agriculture, DecisionField::Energy,
    DecisionField::Materials,   DecisionField::Research,
    DecisionField::Infrastructure,
    DecisionField::Tax,         DecisionField::PublicSpending,
    DecisionField::DebtRepayment, DecisionField::Military,
    DecisionField::Policing,
    DecisionField::Stability,   DecisionField::Education,
    DecisionField::Healthcare,  DecisionField::Welfare,
    DecisionField::AntiCorruption,
};
static_assert(std::size(k_policy_fields) ==
                  std::tuple_size_v<decltype(gsg::ui::PlayHud::rows)>,
              "one policy field per policy page row");

constexpr const char* k_unavailable = "unavailable";

void set_hud_line(gsg::ui::Ui& ui, gsg::ui::WidgetId id, const char* label,
                  const std::string& value) {
  std::string line = std::string(label) + "    " + value;
  // Bitmap glyphs are 6px wide; keep a line inside the 340px column.
  constexpr std::size_t k_max_chars = 50;
  if (line.size() > k_max_chars) {
    line.resize(k_max_chars);
  }
  (void)ui.set_label_text(id, std::move(line));
}

// Player-country graphs under the top bar on the right, stacked downward. The
// histories are not saved: enter_playing reseeds them on new game and on load.
constexpr std::size_t k_graph_history_days = 365;
constexpr int k_graph_margin = 12;
constexpr int k_graph_h = 120;
constexpr int k_chart_gap = 8;

constexpr std::size_t k_graph_treasury = 0;
constexpr std::size_t k_graph_doctrine = 1;
constexpr std::size_t k_graph_budget = 2;
constexpr std::size_t k_graph_approval = 3;
constexpr std::size_t k_graph_count = 4;

struct MetricGraphUi {
  gsg::ui::SampleHistory history{k_graph_history_days};
  gsg::ui::WidgetId panel = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId label = gsg::ui::k_invalid_id;
  const char* name = "";
  int decimals = 1;
  /// The page whose submenu shows this chart.
  gsg::ui::PlayTab page = gsg::ui::PlayTab::Globe;
};

using PlayerGraphs = std::array<MetricGraphUi, k_graph_count>;

[[nodiscard]] PlayerGraphs make_player_graphs() {
  PlayerGraphs graphs;
  graphs[k_graph_treasury] = {.name = "Treasury", .decimals = 1,
                              .page = gsg::ui::PlayTab::Policy};
  // P3c: the Military page plots doctrine, its engine, not population.
  graphs[k_graph_doctrine] = {.name = "Doctrine", .decimals = 3,
                                .page = gsg::ui::PlayTab::Military};
  graphs[k_graph_budget] = {.name = "Budget balance / yr", .decimals = 1,
                            .page = gsg::ui::PlayTab::Policy};
  graphs[k_graph_approval] = {.name = "Approval", .decimals = 3,
                              .page = gsg::ui::PlayTab::Policy};
  return graphs;
}

[[nodiscard]] gsg::ui::Rect graph_plot_rect(gsg::ui::Rect box) {
  return {box.x + 8, box.y + 24, box.width - 16, box.height - 32};
}

// The player's three stocks, once per simulated day, for the velocity in the
// Policy page's section headings (P3a). Not drawn and not saved; reset with
// the graphs.
struct StockTrends {
  std::array<gsg::ui::SampleHistory, 3> stocks{gsg::ui::SampleHistory{k_graph_history_days},
                                               gsg::ui::SampleHistory{k_graph_history_days},
                                               gsg::ui::SampleHistory{k_graph_history_days}};
};
StockTrends& stock_trends() {
  static StockTrends trends;
  return trends;
}
// Days of history before a velocity shows (D-016: no fake day-one figure).
constexpr std::size_t k_trend_days = 30;

void sample_stock_trends(const gsg::WorldState& world) {
  const auto* player = world.find_country(world.player_country());
  if (!player || !player->inertia.seeded) {
    return;
  }
  auto& t = stock_trends().stocks;
  t[0].push(player->inertia.industrial_depth);
  t[1].push(player->inertia.doctrine);
  t[2].push(player->inertia.institutional_trust);
}

// "+0.06/yr" from the last k_trend_days days, or "-" before then.
[[nodiscard]] std::string stock_velocity(const gsg::ui::SampleHistory& h) {
  if (h.size() <= k_trend_days) {
    return "-";
  }
  const double now = h.at(h.size() - 1).value_or(0.0);
  const double then = h.at(h.size() - 1 - k_trend_days).value_or(now);
  char buf[24];
  std::snprintf(buf, sizeof(buf), "%+.1f pts/yr",
                (now - then) * 100.0 * 365.0 / static_cast<double>(k_trend_days));
  return buf;
}

// One sample of each metric for the player country, once per simulated day.
// `economy_ran` is false at the start, before any day has settled: the period
// flows are then unset, and a sample would plot a fake zero.
void sample_player_graphs(PlayerGraphs& graphs, const gsg::WorldState& world,
                          bool economy_ran) {
  const auto* player = world.find_country(world.player_country());
  if (!player) {
    return;
  }
  graphs[k_graph_treasury].history.push(player->treasury);
  graphs[k_graph_doctrine].history.push(player->inertia.doctrine);
  if (economy_ran) {
    graphs[k_graph_budget].history.push(player->period.budget_balance *
                                        gsg::MacroParams::k_days_per_year);
  }
  graphs[k_graph_approval].history.push(player->approval);
  if (economy_ran) {
    sample_stock_trends(world);
  }
}

// Starts every graph with the current values, twice, so day one already shows
// a line (flat until the first day passes) instead of an empty panel.
void reset_player_graphs(PlayerGraphs& graphs, const gsg::WorldState& world) {
  for (auto& graph : graphs) {
    graph.history.clear();
  }
  // The economy has not run yet, so the budget graph stays empty until day one.
  sample_player_graphs(graphs, world, false);
  sample_player_graphs(graphs, world, false);
  for (auto& h : stock_trends().stocks) {
    h.clear();
  }
  sample_stock_trends(world);
}

// Lay one chart in `box` and set its caption.
void place_graph(const MetricGraphUi& graph, gsg::ui::Ui& ui,
                 gsg::ui::Rect box) {
  (void)ui.set_bounds(graph.panel, box);
  (void)ui.set_bounds(graph.label, {box.x + 8, box.y + 6, 0, 0});
  const auto series = gsg::ui::make_labeled_series(
      graph.name, graph.history.oldest_to_newest(), graph_plot_rect(box),
      graph.decimals);
  if (graph.history.empty()) {
    // No sample yet: say why the panel is empty instead of leaving it blank.
    (void)ui.set_label_text(graph.label,
                            std::string(graph.name) + "  (from day one)");
  } else {
    (void)ui.set_label_text(graph.label, series.caption);
  }
}

// Call after paint_ui so the lines sit on the panel fills.
void draw_player_graphs(gsg::draw::Image& image, const gsg::ui::Ui& ui,
                        const PlayerGraphs& graphs) {
  constexpr gsg::draw::Rgba k_line{110, 190, 240, 255};
  for (const auto& graph : graphs) {
    const auto* panel = ui.find(graph.panel);
    if (!panel || !panel->visible || graph.history.empty()) {
      continue;
    }
    const auto curve = gsg::ui::layout_line_graph(
        graph.history.oldest_to_newest(), graph_plot_rect(panel->bounds));
    if (curve.points.size() == 1) {
      // One sample has no line yet, so mark it with a dot.
      const auto p = curve.points.front();
      image.fill_rect(p.x - 2, p.y - 2, 5, 5, k_line);
    }
    for (std::size_t i = 1; i < curve.points.size(); ++i) {
      const auto a = curve.points[i - 1];
      const auto b = curve.points[i];
      const int dx = b.x - a.x;
      const int dy = b.y - a.y;
      const int steps = std::max({std::abs(dx), std::abs(dy), 1});
      for (int s = 0; s <= steps; ++s) {
        image.fill_rect(a.x + dx * s / steps, a.y + dy * s / steps, 2, 2,
                        k_line);
      }
    }
  }
}

// "Why did this move" panels (fix log item 13): treasury, GDP, inflation and
// the interest rate on the Policy page, trade and the exchange rate on the
// Trade page, unrest on the Military page. The terms come from
// gsg::cause_report, which reads the sim's own ephemeral cause figures, so
// nothing here is saved.
constexpr int k_cause_rows = 6;
constexpr int k_cause_row_h = 18;
constexpr int k_cause_h = 34 + k_cause_rows * k_cause_row_h;
/// Most "why" panels side by side in one row.
constexpr int k_cause_columns = 4;

struct CauseUi {
  gsg::ui::WidgetId panel = gsg::ui::k_invalid_id;
  gsg::ui::WidgetId heading = gsg::ui::k_invalid_id;
  std::array<gsg::ui::WidgetId, k_cause_rows> rows{};
  gsg::CauseTopic topic = gsg::CauseTopic::Treasury;
  /// The page whose submenu shows this panel.
  gsg::ui::PlayTab page = gsg::ui::PlayTab::Globe;
};
using CausePanels = std::array<CauseUi, gsg::k_cause_topic_count>;

[[nodiscard]] gsg::ui::PlayTab cause_page(gsg::CauseTopic topic) {
  switch (topic) {
  case gsg::CauseTopic::Unrest: return gsg::ui::PlayTab::Military;
  case gsg::CauseTopic::Trade:
  case gsg::CauseTopic::ExchangeRate: return gsg::ui::PlayTab::Trade;
  default: return gsg::ui::PlayTab::Policy;
  }
}

[[nodiscard]] CausePanels make_cause_panels(gsg::ui::Ui& ui) {
  CausePanels panels;
  for (std::size_t t = 0; t < panels.size(); ++t) {
    auto& c = panels[t];
    c.topic = static_cast<gsg::CauseTopic>(t);
    c.page = cause_page(c.topic);
    c.panel = ui.add_panel({0, 0, 0, 0}, 20);
    c.heading = ui.add_label(0, 0, "", 21, gsg::ui::TextStyle::Muted);
    for (auto& row : c.rows) {
      row = ui.add_label(0, 0, "", 21);
    }
  }
  return panels;
}

void place_cause_panel(CauseUi& cause, gsg::ui::Ui& ui, gsg::ui::Rect box) {
  (void)ui.set_bounds(cause.panel, box);
  (void)ui.set_bounds(cause.heading, {box.x + 8, box.y + 6, 0, 0});
  for (std::size_t i = 0; i < cause.rows.size(); ++i) {
    (void)ui.set_bounds(
        cause.rows[i],
        {box.x + 8, box.y + 30 + static_cast<int>(i) * k_cause_row_h, 0, 0});
  }
}

// Charts live in the submenu of the page they belong to, in a row under that
// page's cards, and the page's "why" panels sit side by side under them.
// Other pages hide them, and the globe page shows none.
void show_page_charts(gsg::ui::PlayHud& hud, const PlayerGraphs& graphs,
                      CausePanels& causes, int width) {
  const gsg::ui::PlayTab tab = hud.tab;
  const int inner_w = width - 2 * k_graph_margin;
  int count = 0;
  for (const auto& graph : graphs) {
    count += graph.page == tab ? 1 : 0;
  }
  int col = 0;
  for (const auto& graph : graphs) {
    const bool on = graph.page == tab;
    (void)hud.ui.set_visible(graph.panel, on);
    (void)hud.ui.set_visible(graph.label, on);
    if (!on) {
      continue;
    }
    const int gw = (inner_w - (count - 1) * k_chart_gap) / count;
    place_graph(graph, hud.ui,
                {k_graph_margin + col * (gw + k_chart_gap), hud.page_bottom, gw,
                 k_graph_h});
    ++col;
  }
  const int cause_top = hud.page_bottom + (count > 0 ? k_graph_h + k_chart_gap : 0);
  int on_page = 0;
  for (const auto& cause : causes) {
    on_page += cause.page == tab ? 1 : 0;
  }
  const int columns = std::max(1, std::min(on_page, k_cause_columns));
  const int cw = (inner_w - (columns - 1) * k_chart_gap) / columns;
  int slot = 0;
  for (auto& cause : causes) {
    const bool on = cause.page == tab;
    (void)hud.ui.set_visible(cause.panel, on);
    (void)hud.ui.set_visible(cause.heading, on);
    for (const auto row : cause.rows) {
      (void)hud.ui.set_visible(row, on);
    }
    if (!on) {
      continue;
    }
    const int c = slot % columns;
    const int r = slot / columns;
    place_cause_panel(cause, hud.ui,
                      {k_graph_margin + c * (cw + k_chart_gap),
                       cause_top + r * (k_cause_h + k_chart_gap), cw, k_cause_h});
    ++slot;
  }
}

void refresh_cause_panels(CausePanels& causes, gsg::ui::Ui& ui,
                          const gsg::WorldState& world) {
  for (auto& cause : causes) {
    const gsg::CauseReport report = gsg::cause_report(world, cause.topic);
    std::vector<gsg::ui::CauseLine> lines;
    lines.reserve(report.terms.size());
    for (const auto& t : report.terms) {
      lines.push_back({t.label, t.amount});
    }
    lines = gsg::ui::largest_causes(std::move(lines), cause.rows.size());
    (void)ui.set_label_text(cause.heading, report.heading);
    for (std::size_t i = 0; i < cause.rows.size(); ++i) {
      const std::string text =
          i < lines.size() ? gsg::ui::format_cause(lines[i], report.decimals) + report.unit
                           : std::string{};
      (void)ui.set_label_text(cause.rows[i], text);
    }
  }
}

void set_button_text(gsg::ui::Ui& ui, gsg::ui::WidgetId id, const char* text) {
  if (auto* widget = ui.find(id)) {
    widget->text = text;
  }
}

[[nodiscard]] std::string format_fixed(double v, int decimals) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.*f", decimals, v);
  // A tiny negative rounds to "-0.0"; show it as zero.
  if (buf[0] == '-' && std::strspn(buf + 1, "0.") == std::strlen(buf + 1)) {
    return buf + 1;
  }
  return buf;
}

// A 0-to-1 share (unrest, approval, a slider level) as a whole percentage.
[[nodiscard]] std::string format_percent(double share) {
  return format_fixed(share * 100.0, 0) + "%";
}

// Population in a short form, so a large count does not run into the next
// column: 1.46 bn, 42.6 m, 384 k, or the whole number below a thousand.
[[nodiscard]] std::string format_people(double n) {
  char buf[32];
  if (n >= 1e9) {
    std::snprintf(buf, sizeof(buf), "%.2f bn", n / 1e9);
  } else if (n >= 1e6) {
    std::snprintf(buf, sizeof(buf), "%.1f m", n / 1e6);
  } else if (n >= 1e3) {
    std::snprintf(buf, sizeof(buf), "%.0f k", n / 1e3);
  } else {
    std::snprintf(buf, sizeof(buf), "%.0f", n);
  }
  return buf;
}

void mark_speed_buttons(gsg::ui::PlayHud& hud, std::uint32_t speed) {
  auto mark = [&](gsg::ui::WidgetId id, bool on, const char* label) {
    set_button_text(hud.ui, id, label);
    if (auto* button = hud.ui.find(id)) {
      button->selected = on;
    }
  };
  mark(hud.speed_day_btn, speed == 1, "1d/s");
  mark(hud.speed_week_btn, speed == 7, "7d/s");
  mark(hud.speed_month_btn, speed == 30, "30d/s");
}

/// H shows the legend. It stays hidden otherwise: diplomacy already reaches
/// the bottom of the left column, so there is no chrome that is neither a
/// panel nor the globe.
void layout_playing_legend(gsg::ui::PlayHud& hud, gsg::ui::ControlsLegend& legend,
                           int width, int height) {
  gsg::ui::layout_controls_legend(hud.ui, legend, width, height);
}

void refresh_top_bar(gsg::ui::PlayHud& hud,
                     const gsg::ui::SimTimeController& sim_time, bool show_adm1,
                     const char* frame_text) {
  const auto& clock = sim_time.clock();
  (void)hud.ui.set_label_text(hud.date_label, clock.current_date().to_string());
  (void)hud.ui.set_label_text(hud.state_label, clock.paused() ? "PAUSED" : "PLAY");
  set_button_text(hud.ui, hud.pause_btn, clock.paused() ? "Play" : "Pause");
  mark_speed_buttons(hud, clock.speed());
  (void)hud.ui.set_label_text(hud.adm1_label,
                              show_adm1 ? "Regions ON (R)" : "Regions OFF (R)");
  if (frame_text) {
    (void)hud.ui.set_label_text(hud.frame_label, frame_text);
  }
}

void set_overview_value(gsg::ui::PlayHud& hud, gsg::ui::WidgetId id,
                       const std::string& value) {
  std::string text = value;
  // Value column is shared; keep a figure from running across the panel.
  // Count code points, not bytes, so a name is never cut inside a UTF-8
  // sequence ("Lourenço" must not end in half of "ç").
  constexpr std::size_t k_max_chars = 40;
  text.resize(gsg::text::prefix_bytes(text, k_max_chars));
  (void)hud.ui.set_label_text(id, std::move(text));
}

// World state has no flag color. A stable palette entry keeps the swatch
// distinct per country without inventing a stored field.
[[nodiscard]] std::array<std::uint8_t, 3> country_swatch_rgb(
    std::string_view iso) {
  static constexpr std::array<std::uint8_t, 3> k_palette[] = {
      {176, 48, 48},  {32, 92, 168},  {36, 120, 72},  {196, 148, 42},
      {112, 56, 148}, {168, 84, 36},  {36, 128, 140}, {148, 52, 88},
      {72, 96, 48},   {48, 72, 140},  {160, 64, 64},  {40, 100, 120},
  };
  unsigned hash = 2166136261u;
  for (unsigned char c : iso) {
    hash ^= c;
    hash *= 16777619u;
  }
  return k_palette[hash % (sizeof(k_palette) / sizeof(k_palette[0]))];
}

void set_swatch(gsg::ui::PlayHud& hud, std::string_view iso) {
  if (iso.empty()) {
    (void)hud.ui.set_fill(hud.overview_swatch, 72, 80, 90, 255);
    return;
  }
  const auto rgb = country_swatch_rgb(iso);
  (void)hud.ui.set_fill(hud.overview_swatch, rgb[0], rgb[1], rgb[2], 255);
}

[[nodiscard]] const gsg::data::Country* find_data_country(
    const gsg::data::WorldData& data, std::string_view iso_or_id) noexcept {
  if (iso_or_id.empty()) {
    return nullptr;
  }
  for (const auto& country : data.countries) {
    if (country.id == iso_or_id || country.iso2 == iso_or_id) {
      return &country;
    }
  }
  return nullptr;
}

[[nodiscard]] const char* government_text(gsg::data::GovernmentType type) noexcept {
  switch (type) {
    case gsg::data::GovernmentType::presidential_republic:
      return "Presidential republic";
    case gsg::data::GovernmentType::parliamentary_republic:
      return "Parliamentary republic";
    case gsg::data::GovernmentType::constitutional_monarchy:
      return "Constitutional monarchy";
    case gsg::data::GovernmentType::absolute_monarchy:
      return "Absolute monarchy";
    case gsg::data::GovernmentType::one_party_state:
      return "One-party state";
  }
  return k_unavailable;
}

void set_overview_politics(gsg::ui::PlayHud& hud, const gsg::data::Country* facts) {
  const bool has_government = facts && facts->government.has_value();
  const bool has_leader = facts && facts->leader && !facts->leader->empty();
  gsg::ui::set_content_visible(hud, hud.overview_gov_label, has_government);
  gsg::ui::set_content_visible(hud, hud.overview_gov_value, has_government);
  gsg::ui::set_content_visible(hud, hud.overview_leader_label, has_leader);
  gsg::ui::set_content_visible(hud, hud.overview_leader_value, has_leader);
  if (has_government) {
    set_overview_value(hud, hud.overview_gov_value,
                       government_text(*facts->government));
  }
  if (has_leader) {
    set_overview_value(hud, hud.overview_leader_value, *facts->leader);
  }
}

// Sourced figures per country for one indicator, from
// data/world/statistics/indicators.csv (PR #16 pack), keyed by ISO3. Optional
// at runtime: a missing or malformed file leaves the tags off rather than
// stopping the game.
using StatIndex = std::unordered_map<std::string, gsg::data::StatRow>;

[[nodiscard]] StatIndex load_stat_index(const std::string& indicator) {
  namespace fs = std::filesystem;
  StatIndex index;
  const fs::path csv =
      fs::path{GSG_DEFAULT_WORLD_DIR}.parent_path() / "statistics" / "indicators.csv";
  std::ifstream in(csv, std::ios::binary);
  if (!in) {
    return index;
  }
  std::stringstream buffer;
  buffer << in.rdbuf();
  std::string error;
  for (auto& row : gsg::data::parse_statistics_csv(buffer.str(), error)) {
    if (row.indicator == indicator) {
      index.emplace(row.iso3, std::move(row));
    }
  }
  return index;
}

// Debt row value: the game's own debt, then the sourced reference value. The
// year and source are not shown here, so the value fits its column.
[[nodiscard]] std::string debt_value_text(double sim_debt,
                                          const StatIndex& index,
                                          const std::string& iso3) {
  // Four digits and up drop the decimal, so the figure stays in its column.
  std::string text = format_fixed(sim_debt, sim_debt >= 1000.0 ? 0 : 1);
  const auto it = index.find(iso3);
  if (it == index.end() || !it->second.value) {
    return text;
  }
  text += " ref ";
  text += format_fixed(*it->second.value, 0) + "%";
  return text;
}

// GDP per person in current US dollars, from the PR 16 pack, with its year. The
// game's own GDP is an index in game units, not money, so dividing it
// by population gives a number that means nothing. Without a sourced row the
// line says unavailable.
[[nodiscard]] std::string gdp_per_person_text(const StatIndex& index,
                                              const std::string& iso3) {
  const auto it = index.find(iso3);
  if (it == index.end() || !it->second.value) {
    return k_unavailable;
  }
  // Value and year only, like the Debt row, so the text fits its column. The
  // tag is added only for an estimate, since a sourced value needs no mark.
  const auto& row = it->second;
  std::string text = format_fixed(*row.value, 0);
  if (row.year) {
    text += "  (" + std::to_string(*row.year);
    if (row.status == gsg::data::StatStatus::Estimated) {
      text += ", est.";
    }
    text += ")";
  }
  return text;
}

void clear_overview(gsg::ui::PlayHud& hud) {
  (void)hud.ui.set_label_text(hud.overview_name, k_unavailable);
  set_swatch(hud, {});
  gsg::ui::set_content_visible(hud, hud.overview_gov_label, false);
  gsg::ui::set_content_visible(hud, hud.overview_gov_value, false);
  gsg::ui::set_content_visible(hud, hud.overview_leader_label, false);
  gsg::ui::set_content_visible(hud, hud.overview_leader_value, false);
  const gsg::ui::WidgetId values[] = {
      hud.overview_pop_value,        hud.overview_gdp_value,
      hud.overview_per_value,        hud.overview_treasury_value,
      hud.overview_approval_value,   hud.overview_stability_value,
      hud.overview_debt_value,       hud.overview_army_value,
      hud.overview_upkeep_value,     hud.overview_unrest_value,
      hud.overview_resources_value};
  for (const gsg::ui::WidgetId id : values) {
    set_overview_value(hud, id, k_unavailable);
  }
  for (const gsg::ui::WidgetId id : hud.overview_engine_values) {
    set_overview_value(hud, id, k_unavailable);
  }
}

// The held milestone of each engine, shortest name first in importance.
[[nodiscard]] std::string engine_milestone(const gsg::CountryState& c, int engine) {
  using gsg::Ratchet;
  switch (engine) {
    case 0:
      if (gsg::ratchet_tier(c, Ratchet::IndispensableSupplier) > 0) return "Indispensable supplier";
      if (gsg::ratchet_tier(c, Ratchet::SanctionResistant) > 0) return "Sanction-resistant";
      return "";
    case 1:
      if (gsg::ratchet_tier(c, Ratchet::DurableInstitutions) > 0) return "Durable institutions";
      if (gsg::ratchet_tier(c, Ratchet::TrustedBorrower) > 0) return "Trusted borrower";
      return "";
    default:
      if (gsg::ratchet_tier(c, Ratchet::CredibleDeterrent) > 0) return "Credible deterrent";
      if (gsg::ratchet_tier(c, Ratchet::VeteranDoctrine) >= 2) return "Elite veteran doctrine";
      if (gsg::ratchet_tier(c, Ratchet::VeteranDoctrine) == 1) return "Veteran doctrine";
      return "";
  }
}

// Economy, legitimacy and military lines on the country card (P3b): level,
// velocity (the player's only: other countries keep no history) and the
// milestone held. Trust takes the old Stability row.
void refresh_overview_engines(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                              const gsg::CountryState& c) {
  const auto& n = c.inertia;
  if (!n.seeded) {
    set_overview_value(hud, hud.overview_stability_value, k_unavailable);
    for (const auto id : hud.overview_engine_values) {
      set_overview_value(hud, id, k_unavailable);
    }
    return;
  }
  set_overview_value(hud, hud.overview_stability_value, format_percent(n.institutional_trust));
  const double level[] = {n.industrial_depth, n.institutional_trust, n.doctrine};
  // stock_trends() keeps depth, doctrine, trust in that order.
  const std::size_t trend[] = {0, 2, 1};
  const bool player = c.id == world.player_country();
  for (std::size_t k = 0; k < hud.overview_engine_values.size(); ++k) {
    std::string text = format_percent(level[k]);
    if (player) {
      text += " " + stock_velocity(stock_trends().stocks[trend[k]]);
    }
    const std::string milestone = engine_milestone(c, static_cast<int>(k));
    if (!milestone.empty()) {
      text += "  " + milestone;
    }
    set_overview_value(hud, hud.overview_engine_values[k], text);
  }
}

// The newest milestone of the last 30 days at the tab bar's right, the
// player's own first (P3b).
void refresh_milestone_notice(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  constexpr std::uint64_t k_notice_days = 30;
  const auto today = world.forces().day();
  const gsg::MilestoneEvent* pick = nullptr;
  for (const auto& e : world.milestones()) {
    if (today > e.day + k_notice_days) {
      continue;
    }
    const bool mine = e.country == world.player_country();
    if (!pick || mine || pick->country != world.player_country()) {
      pick = &e;  // newest last, so a later one wins unless the earlier was ours
    }
  }
  if (!pick) {
    gsg::ui::set_content_visible(hud, hud.notice_label, false);
    return;
  }
  (void)hud.ui.set_label_text(hud.notice_label, gsg::milestone_text(world, *pick));
  gsg::ui::set_content_visible(hud, hud.notice_label, true);
}

// Inspector values sit in their own label beside the key label.
void set_insp_value(gsg::ui::Ui& ui, gsg::ui::WidgetId id,
                    const std::string& value) {
  constexpr std::size_t k_max_chars = 40;
  std::string text = value;
  if (text.size() > k_max_chars) {
    text.resize(k_max_chars);
  }
  (void)ui.set_label_text(id, std::move(text));
}

void refresh_inspector(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                       const gsg::ui::SimTimeController& sim_time,
                       const std::optional<PlaceSelection>& selection,
                       const gsg::data::WorldData& roster,
                       const StatIndex& debt_index,
                       const StatIndex& gdp_pc_index) {
  if (!selection) {
    set_insp_value(hud.ui, hud.insp_name_val, k_unavailable);
    set_insp_value(hud.ui, hud.insp_iso_val, k_unavailable);
    set_insp_value(hud.ui, hud.insp_region_val, k_unavailable);
    set_insp_value(hud.ui, hud.insp_coords_val, k_unavailable);
    clear_overview(hud);
    return;
  }

  char coords[64];
  std::snprintf(coords, sizeof(coords), "%+.2f, %+.2f",
                selection->hit.latitude_deg, selection->hit.longitude_deg);
  set_insp_value(hud.ui, hud.insp_coords_val, coords);

  if (!selection->place.found || selection->place.iso.empty()) {
    set_insp_value(hud.ui, hud.insp_name_val, k_unavailable);
    set_insp_value(hud.ui, hud.insp_iso_val, k_unavailable);
    set_insp_value(hud.ui, hud.insp_region_val, k_unavailable);
    clear_overview(hud);
    return;
  }

  set_insp_value(hud.ui, hud.insp_name_val, country_status_text(selection->place));
  set_insp_value(hud.ui, hud.insp_iso_val, selection->place.iso);
  if (selection->place.has_region && !selection->place.region_id.empty()) {
    set_insp_value(hud.ui, hud.insp_region_val, region_status_text(selection->place, world));
  } else {
    set_insp_value(hud.ui, hud.insp_region_val, k_unavailable);
  }

  const auto* facts = find_data_country(roster, selection->place.iso);
  const auto* country = find_sim_country(world, selection->place.iso);
  if (!country) {
    std::string name = country_status_text(selection->place);
    if (name.size() > 48) {
      name.resize(48);
    }
    (void)hud.ui.set_label_text(hud.overview_name, std::move(name));
    set_swatch(hud, selection->place.iso);
    const gsg::ui::WidgetId values[] = {
        hud.overview_pop_value,      hud.overview_gdp_value,
        hud.overview_per_value,      hud.overview_treasury_value,
        hud.overview_approval_value, hud.overview_stability_value,
        hud.overview_debt_value,     hud.overview_army_value,
        hud.overview_upkeep_value,   hud.overview_unrest_value,
        hud.overview_resources_value};
    for (const gsg::ui::WidgetId id : values) {
      set_overview_value(hud, id, k_unavailable);
    }
    set_overview_politics(hud, facts);
    return;
  }
  std::string name = country->name.empty() ? country->id : country->name;
  if (name.empty()) {
    name = k_unavailable;
  }
  if (name.size() > 48) {
    name.resize(48);
  }
  (void)hud.ui.set_label_text(hud.overview_name, std::move(name));
  set_swatch(hud, country->iso2.empty() ? selection->place.iso : country->iso2);
  if (!facts) {
    facts = find_data_country(roster, country->id);
  }
  set_overview_politics(hud, facts);

  const auto report = gsg::make_country_report(
      world, sim_time.clock().current_date(), country->id);
  if (!report) {
    clear_overview(hud);
    return;
  }
  set_overview_value(hud, hud.overview_pop_value,
                     format_people(report->population));
  set_overview_value(hud, hud.overview_gdp_value, format_fixed(report->gdp, 1));
  set_overview_value(hud, hud.overview_per_value,
                     gdp_per_person_text(gdp_pc_index, country->id));
  set_overview_value(hud, hud.overview_treasury_value,
                     format_fixed(report->treasury, 1));
  set_overview_value(hud, hud.overview_approval_value,
                     format_percent(report->approval));
  // Trust replaces the old "Stability" line, which showed programme
  // spending (D-016); the three engine lines follow the resources row (P3b).
  refresh_overview_engines(hud, world, *country);
  set_overview_value(hud, hud.overview_debt_value,
                     debt_value_text(report->debt, debt_index, country->id));
  set_overview_value(hud, hud.overview_army_value,
                     format_fixed(report->army_strength, 1) + " rdy " +
                         format_percent(report->readiness));
  // Period costs are per simulated day; the overview shows per year.
  set_overview_value(hud, hud.overview_upkeep_value,
                     format_fixed(report->army_upkeep * gsg::MacroParams::k_days_per_year, 1));
  // Mean unrest, plus the worst stage any region has reached (five stages:
  // grumbling, protests, strikes and riots, insurgency, civil war).
  std::string unrest_text = format_percent(report->unrest);
  if (report->worst_stage != gsg::UnrestStage::Calm) {
    unrest_text += " ";
    unrest_text += gsg::unrest_stage_name(report->worst_stage);
  }
  set_overview_value(hud, hud.overview_unrest_value, unrest_text);
  // Short form, so large stocks stay inside the card.
  const std::string resources = "F " + format_people(report->food) + "  E " +
                                format_people(report->energy) + "  M " +
                                format_people(report->materials);
  set_overview_value(hud, hud.overview_resources_value, resources);
}

// Which engine each policy row feeds (P3a), in row order; -1 for none.
constexpr int k_row_engine[] = {0, 0, 0, 0, 0, -1, -1, -1, 2, -1, 1, 1, 1, 1, 1};
static_assert(std::size(k_row_engine) == std::tuple_size_v<decltype(gsg::ui::PlayHud::rows)>,
              "one engine per policy page row");

// Pipeline bars, stock headings and the Laws card (P3a), from the player's
// inertia state.
void refresh_inertia_policy(gsg::ui::PlayHud& hud, const gsg::CountryState& player) {
  static constexpr const char* k_section_names[] = {"Economy", "Revenue & security", "Society"};
  static constexpr const char* k_stock_names[] = {"Industrial depth", "Doctrine", "Trust"};
  const auto& n = player.inertia;
  const auto& e = player.inertia_explain;
  if (!n.seeded) {
    for (std::size_t k = 0; k < hud.policy_sections.size() && k < 3; ++k) {
      (void)hud.ui.set_label_text(hud.policy_sections[k].title, k_section_names[k]);
    }
    (void)hud.ui.set_label_text(hud.laws.summary, "Laws unavailable");
    for (const auto& law : hud.laws.rows) {
      (void)hud.ui.set_label_text(law.name, "");
      (void)hud.ui.set_label_text(law.status, "");
      gsg::ui::set_content_visible(hud, law.action, false);
    }
    return;
  }
  // A row's pipeline is full when its engine's effort has caught up with the
  // engine's input, either way.
  for (std::size_t i = 0; i < hud.rows.size(); ++i) {
    const int engine = k_row_engine[i];
    if (engine < 0) {
      continue;
    }
    const double effort = n.effort[static_cast<std::size_t>(engine)];
    const double input = e.input[static_cast<std::size_t>(engine)];
    const double hi = std::max(effort, input);
    hud.rows[i].pipeline = hi > 1e-9 ? std::min(effort, input) / hi : 1.0;
  }
  const double stocks[] = {n.industrial_depth, n.doctrine, n.institutional_trust};
  for (std::size_t k = 0; k < hud.policy_sections.size() && k < 3; ++k) {
    const std::string title = std::string(k_section_names[k]) + "  " + k_stock_names[k] + " " +
                              format_percent(stocks[k]) + "  " + stock_velocity(stock_trends().stocks[k]);
    (void)hud.ui.set_label_text(hud.policy_sections[k].title, title);
  }
  const auto& gov = player.government;
  char summary[96];
  const double used = e.capacity > 0.0 ? 100.0 * e.load / e.capacity : 0.0;
  if (gov.cooldown_days > 0) {
    std::snprintf(summary, sizeof(summary), "Capital %.1f / %.0f   Next law in %u d   Bandwidth %.0f%%",
                  gov.political_capital, gsg::LawParams::k_capital_cap, gov.cooldown_days, used);
  } else {
    std::snprintf(summary, sizeof(summary), "Capital %.1f / %.0f   Laws can pass now   Bandwidth %.0f%%",
                  gov.political_capital, gsg::LawParams::k_capital_cap, used);
  }
  (void)hud.ui.set_label_text(hud.laws.summary, summary);
  const auto catalogue = gsg::law_catalogue();
  for (std::size_t i = 0; i < hud.laws.rows.size(); ++i) {
    const auto& row = hud.laws.rows[i];
    if (i >= catalogue.size()) {
      (void)hud.ui.set_label_text(row.name, "");
      (void)hud.ui.set_label_text(row.status, "");
      gsg::ui::set_content_visible(hud, row.action, false);
      continue;
    }
    const auto& law = catalogue[i];
    (void)hud.ui.set_label_text(row.name, std::string(law.name));
    char status[32];
    const bool adopted = gsg::is_adopted(gov, law.id);
    const auto error = adopted ? gsg::can_repeal(gov, law) : gsg::can_enact(gov, law);
    if (adopted) {
      std::uint32_t days = 0;
      for (std::size_t k = 0; k < gov.adopted.size() && k < gov.days_in_force.size(); ++k) {
        if (gov.adopted[k] == law.id) days = gov.days_in_force[k];
      }
      std::snprintf(status, sizeof(status), "In force %u d", days);
    } else if (error == gsg::LawError::Cooldown) {
      std::snprintf(status, sizeof(status), "Cooldown %u d", gov.cooldown_days);
    } else if (error == gsg::LawError::NotEnoughCapital) {
      std::snprintf(status, sizeof(status), "Needs %.0f capital", law.political_capital_cost);
    } else {
      std::snprintf(status, sizeof(status), "Costs %.0f", law.political_capital_cost);
    }
    (void)hud.ui.set_label_text(row.status, status);
    set_button_text(hud.ui, row.action, adopted ? "Repeal" : "Enact");
    gsg::ui::set_content_visible(hud, row.action, error == gsg::LawError::None);
  }
}

void refresh_policy_rows(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  const auto& player_id = world.player_country();
  const auto* player = world.find_country(player_id);
  if (!player) {
    (void)hud.ui.set_label_text(hud.policy_title, "National policy");
    set_hud_line(hud.ui, hud.policy_treasury, "Treasury", k_unavailable);
    for (auto& row : hud.rows) {
      (void)hud.ui.set_label_text(row.value, k_unavailable);
      row.level = 0.0;
      row.pipeline = -1.0;
    }
    (void)hud.ui.set_label_text(hud.laws.summary, "Laws unavailable");
    for (const auto& law : hud.laws.rows) {
      (void)hud.ui.set_label_text(law.name, "");
      (void)hud.ui.set_label_text(law.status, "");
      gsg::ui::set_content_visible(hud, law.action, false);
    }
    return;
  }
  (void)hud.ui.set_label_text(hud.policy_title, "National policy");
  set_hud_line(hud.ui, hud.policy_treasury, "Treasury",
               format_fixed(player->treasury, 1));
  for (std::size_t i = 0; i < hud.rows.size(); ++i) {
    const double level = read_decision_value(*player, k_policy_fields[i]);
    (void)hud.ui.set_label_text(hud.rows[i].value,
                                format_decision_value(level));
    // Levels run from 0 to 1, so the bar is the level as a share of its track.
    hud.rows[i].level = std::clamp(level, 0.0, 1.0);
    hud.rows[i].pipeline = -1.0;
  }
  refresh_inertia_policy(hud, *player);
}

/// The law whose row on the Policy page is under the pointer, or -1.
[[nodiscard]] int hovered_law(const gsg::ui::PlayHud& hud, int x, int y) {
  if (hud.tab != gsg::ui::PlayTab::Policy) {
    return -1;
  }
  const auto catalogue = gsg::law_catalogue();
  for (std::size_t i = 0; i < hud.laws.rows.size() && i < catalogue.size(); ++i) {
    const auto* name = hud.ui.find(hud.laws.rows[i].name);
    const auto* action = hud.ui.find(hud.laws.rows[i].action);
    if (name && action && x >= name->bounds.x &&
        x < action->bounds.x + action->bounds.width && y >= action->bounds.y &&
        y < action->bounds.y + action->bounds.height) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

void show_diplo_action(gsg::ui::PlayHud& hud, gsg::ui::WidgetId id, bool on) {
  gsg::ui::set_content_visible(hud, id, on);
}

// Header badge: the player's name in capitals, then its three-letter code.
void refresh_player_badge(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  const auto* player = world.find_country(world.player_country());
  if (!player) {
    gsg::ui::set_player_badge(hud, "PLAYER  unavailable", 72, 80, 90);
    return;
  }
  std::string name = player->name.empty() ? player->id : player->name;
  for (char& c : name) {
    if (c >= 'a' && c <= 'z') {
      c = static_cast<char>(c - 'a' + 'A');
    }
  }
  std::string text = name + "  [" + player->id + "]";
  text.resize(gsg::text::prefix_bytes(text, 40));
  // Green marks the player's own country everywhere, as on the globe.
  gsg::ui::set_player_badge(hud, text, 120, 230, 150);
}

// Banner over the country card when it shows a country other than the
// player's, with a way back. The card's swatch is green for the player.
void refresh_viewing_banner(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                            const std::optional<PlaceSelection>& selection) {
  const auto* player = world.find_country(world.player_country());
  if (!player || !selection || !selection->place.found ||
      selection->place.iso.empty()) {
    gsg::ui::set_overview_banner(hud, false, "", "");
    return;
  }
  if (selection->place.iso == player->id) {
    gsg::ui::set_overview_banner(hud, false, "", "");
    (void)hud.ui.set_fill(hud.overview_swatch, 120, 230, 150, 255);
    return;
  }
  const auto* target = find_sim_country(world, selection->place.iso);
  const std::string target_name =
      (target && !target->name.empty()) ? target->name : selection->place.iso;
  const std::string player_name =
      player->name.empty() ? player->id : player->name;
  gsg::ui::set_overview_banner(hud, true,
                               "Viewing: " + target_name + " (not your country)",
                               "Back to " + player_name);
}

// Military and trade pages: the player's latest figures, per day for flows.
void refresh_info_cards(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  const auto* c = world.find_country(world.player_country());
  auto set_value = [&](gsg::ui::WidgetId id, const std::string& text) {
    (void)hud.ui.set_label_text(id, text);
  };
  auto pair_text = [](double exported, double imported) {
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%.1f / %.1f", exported, imported);
    return std::string(buf);
  };
  if (!c) {
    for (const auto& [label, value] : hud.military.rows) {
      (void)label;
      set_value(value, k_unavailable);
    }
    for (const auto& [label, value] : hud.trade.rows) {
      (void)label;
      set_value(value, k_unavailable);
    }
    return;
  }
  const auto& mil = hud.military.rows;
  set_value(mil[0].second, format_fixed(c->army_strength, 1) + " units");
  set_value(mil[1].second,
            format_percent(c->readiness));
  (void)hud.ui.set_label_style(
      mil[1].second, c->readiness < 0.5 ? gsg::ui::TextStyle::Warning
                                        : gsg::ui::TextStyle::Body);
  const auto& n = c->inertia;
  {
    std::string doctrine = n.seeded ? format_percent(n.doctrine) : std::string(k_unavailable);
    const std::string held = engine_milestone(*c, 2);
    if (n.seeded && !held.empty()) {
      doctrine += "  " + held;
    }
    set_value(mil[2].second, doctrine);
  }
  set_value(mil[3].second, format_percent(c->military_spending));
  set_value(mil[4].second,
            format_percent(gsg::veteran_experience_floor(*c)) + " experience");
  // Credible defence: what an AI weighs before it attacks (assessment.hpp):
  // the army, raised by doctrine gained since the start, plus half of each
  // ally's army.
  {
    double defence = std::max(0.0, c->army_strength) *
                     (1.0 + (n.seeded ? std::max(0.0, n.doctrine - n.anchor[2]) : 0.0));
    for (const auto& ally : world.countries()) {
      if (ally.id != c->id && world.allied(c->id, ally.id)) {
        defence += gsg::AssessmentParams::k_allied_projection * std::max(0.0, ally.army_strength);
      }
    }
    std::string text = format_fixed(defence, 1);
    if (gsg::ratchet_tier(*c, gsg::Ratchet::CredibleDeterrent) > 0) {
      text += "  deters 3:1";
    }
    set_value(mil[5].second, text);
  }
  set_value(mil[6].second, format_fixed(c->last_army_tied_down, 1) + " units");
  set_value(mil[7].second, n.seeded ? format_percent(n.war_exhaustion) : std::string(k_unavailable));
  (void)hud.ui.set_label_style(
      mil[7].second, n.seeded && n.war_exhaustion >= gsg::ForcesParams::k_peace_exhaustion
                         ? gsg::ui::TextStyle::Warning
                         : gsg::ui::TextStyle::Body);
  // Wounded heal only away from the front (P2d): a company with a quarter or
  // more of its men wounded should rotate out.
  {
    int rotate = 0;
    int companies = 0;
    for (const auto& co : world.forces().companies()) {
      if (co.owner != c->id) {
        continue;
      }
      ++companies;
      if (gsg::needs_rotation(co)) {
        ++rotate;
      }
    }
    set_value(mil[8].second, std::to_string(rotate) + " of " + std::to_string(companies) +
                                 " companies");
  }

  const auto& trade = hud.trade.rows;
  char balance[32];
  std::snprintf(balance, sizeof(balance), "%+.1f", c->last_trade_balance);
  set_value(trade[0].second, balance);
  // Colour the balance by its sign: a surplus reads good, a deficit bad.
  const double net = c->last_trade_balance;
  (void)hud.ui.set_label_style(
      trade[0].second, net > 0.0   ? gsg::ui::TextStyle::Good
                       : net < 0.0 ? gsg::ui::TextStyle::Bad
                                   : gsg::ui::TextStyle::Body);
  set_value(trade[1].second, pair_text(c->goods_exports, c->goods_imports));
  // Supply chains (stage 6a) and what makes them resilient (P2e).
  const double f = c->industry.supply_factor;
  set_value(trade[2].second, c->industry.active() ? format_percent(f) : std::string(k_unavailable));
  (void)hud.ui.set_label_style(trade[2].second, c->industry.active() && f < 0.995
                                                    ? gsg::ui::TextStyle::Bad
                                                    : gsg::ui::TextStyle::Body);
  set_value(trade[3].second, c->industry.trades()
                                 ? format_percent(c->industry_explain.missing)
                                 : std::string(k_unavailable));
  {
    std::string depth = n.seeded ? format_percent(n.industrial_depth) : std::string(k_unavailable);
    const std::string held = engine_milestone(*c, 0);
    if (n.seeded && !held.empty()) {
      depth += "  " + held;
    }
    set_value(trade[4].second, depth);
  }
  set_value(trade[5].second, format_percent(gsg::immediate_diversion(*c)));
}

// The reason behind the target's stance toward the player (P3d). The
// assessment walks the region map, so it is cached per pair and sim day.
[[nodiscard]] gsg::StanceReason stance_reason_cached(const gsg::WorldState& world,
                                                     const std::string& from,
                                                     const std::string& toward) {
  struct Cache {
    std::string from;
    std::string toward;
    std::uint64_t day = ~std::uint64_t{0};
    gsg::StanceReason reason = gsg::StanceReason::None;
  };
  static Cache cache;
  const std::uint64_t day = world.forces().day();
  if (cache.from != from || cache.toward != toward || cache.day != day) {
    cache = {from, toward, day, gsg::assess_pair(world, from, toward).reason};
  }
  return cache.reason;
}

// Stance, crisis and war lines on the Diplomacy card (P3d).
void refresh_diplomacy_inertia(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                               const gsg::CountryState& target) {
  const auto& me = world.player_country();
  const double stance = world.stance_toward(target.id, me);
  const char* mood = stance >= 0.3    ? "aligning with you"
                     : stance >= 0.05 ? "warming to you"
                     : stance <= -0.3 ? "hostile to you"
                     : stance <= -0.05 ? "wary of you"
                                       : "neutral toward you";
  const bool wartime = world.at_war(me, target.id);
  std::string line = std::string("Their stance: ") + (wartime ? "at war with you" : mood);
  const auto reason = stance_reason_cached(world, target.id, me);
  if (!wartime && reason != gsg::StanceReason::None && (stance >= 0.05 || stance <= -0.05)) {
    line += " (" + std::string(gsg::stance_reason_name(reason)) + ")";
  }
  (void)hud.ui.set_label_text(hud.diplo_stance, line);

  // A crisis between the target and the player first, else any of the target's.
  const gsg::Crisis* crisis = nullptr;
  for (const auto& c : world.forces().crises()) {
    const bool with_me = (c.aggressor == target.id && c.target == me) ||
                         (c.aggressor == me && c.target == target.id);
    const bool theirs = c.aggressor == target.id || c.target == target.id;
    if (with_me || (theirs && !crisis)) {
      crisis = &c;
      if (with_me) break;
    }
  }
  if (crisis) {
    const auto today = world.forces().day();
    const auto left = crisis->day_ends > today ? crisis->day_ends - today : 0;
    (void)hud.ui.set_label_text(hud.diplo_crisis, "Crisis: " + gsg::crisis_text(world, *crisis) +
                                                      ", " + std::to_string(left) + " d left");
    (void)hud.ui.set_label_style(hud.diplo_crisis, gsg::ui::TextStyle::Warning);
  } else {
    (void)hud.ui.set_label_text(hud.diplo_crisis, "No crisis");
    (void)hud.ui.set_label_style(hud.diplo_crisis, gsg::ui::TextStyle::Muted);
  }

  if (!world.at_war(me, target.id)) {
    (void)hud.ui.set_label_text(hud.diplo_war, "At peace");
    return;
  }
  std::size_t regions = 0;
  bool theirs = false;
  for (const auto& g : world.forces().war_goals()) {
    if ((g.aggressor == target.id && g.target == me) ||
        (g.aggressor == me && g.target == target.id)) {
      regions = g.regions.size();
      theirs = g.aggressor == target.id;
    }
  }
  const auto* mine = world.find_country(me);
  std::string goal;
  if (regions > 0) {
    goal = (theirs ? "Their war goal: " : "Your war goal: ") + std::to_string(regions) +
           (regions == 1 ? " region   " : " regions   ");
  }
  const auto answer = gsg::peace_answer(world, me, target.id);
  char buf[160];
  std::snprintf(buf, sizeof(buf), "Exhaustion you %.0f%% / them %.0f%%   Would %s peace: %s",
                mine ? 100.0 * mine->inertia.war_exhaustion : 0.0,
                100.0 * target.inertia.war_exhaustion,
                gsg::accepts(answer) ? "accept" : "refuse",
                std::string(gsg::peace_answer_text(answer)).c_str());
  (void)hud.ui.set_label_text(hud.diplo_war, goal + buf);
}

void refresh_diplomacy(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                       const std::optional<PlaceSelection>& selection) {
  const auto& player_id = world.player_country();
  const auto* target =
      (selection && selection->place.found && !selection->place.iso.empty())
          ? find_sim_country(world, selection->place.iso)
          : nullptr;
  const bool foreign =
      target && !player_id.empty() && target->id != player_id;
  const bool sanctioned =
      foreign && world.sanctioning(player_id, target->id);
  const bool wartime = foreign && world.at_war(player_id, target->id);
  const bool allied = foreign && world.allied(player_id, target->id);
  // Each label is fixed. Offer peace only while at war; declare war only
  // while at peace. Sanctions and alliance follow the same rule.
  show_diplo_action(hud, hud.war_btn, foreign && !wartime);
  show_diplo_action(hud, hud.peace_btn, foreign && wartime);
  show_diplo_action(hud, hud.alliance_btn,
                    foreign && !wartime && !sanctioned && !allied);
  show_diplo_action(hud, hud.sanction_btn, foreign && !sanctioned);
  show_diplo_action(hud, hud.lift_btn, foreign && sanctioned);
  show_diplo_action(hud, hud.aid_btn, foreign);

  (void)hud.ui.set_label_text(hud.diplo_stance, "");
  (void)hud.ui.set_label_text(hud.diplo_crisis, "");
  (void)hud.ui.set_label_text(hud.diplo_war, "");
  if (!selection || !selection->place.found || selection->place.iso.empty()) {
    set_hud_line(hud.ui, hud.diplo_target, "Target", k_unavailable);
    (void)hud.ui.set_label_text(hud.diplo_status,
                                "Select a country, or right-click one for every option");
    return;
  }
  if (!target) {
    set_hud_line(hud.ui, hud.diplo_target, "Target",
                 country_status_text(selection->place));
    (void)hud.ui.set_label_text(hud.diplo_status, "Sanctions  unavailable");
    return;
  }
  if (!foreign) {
    set_hud_line(hud.ui, hud.diplo_target, "Target", "(your country)");
    (void)hud.ui.set_label_text(hud.diplo_status, "Select another country");
    return;
  }
  set_hud_line(hud.ui, hud.diplo_target, "Target",
               display_or_id(target->name, target->id));
  std::string status = std::string("Sanctions ") + (sanctioned ? "ON" : "off") +
                       "   War " + (wartime ? "ON" : "off");
  // AI governments legislate too; show what the target has in force.
  std::string laws;
  for (const auto& id : target->government.adopted) {
    if (const auto* law = gsg::find_law(id)) {
      laws += (laws.empty() ? "" : ", ") + std::string(law->name);
    }
  }
  status += "   Laws: " + (laws.empty() ? std::string("none") : laws);
  (void)hud.ui.set_label_text(hud.diplo_status, status);
  refresh_diplomacy_inertia(hud, world, *target);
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

/// CPU-only startup data. Built on a worker thread so the window keeps
/// pumping messages (and stays out of "Not responding") during the
/// multi-second borders and world load. Held by unique_ptr so `dataset`
/// never moves after `border_index` is built from it.
struct StartupData {
  gsg::borders::Dataset dataset;
  std::optional<gsg::borders::BorderIndex> border_index;
  GroupedRegions grouped;
  gsg::globe::BorderGeometry adm0_geom;
  gsg::globe::BorderGeometry adm1_geom;
  gsg::globe::BorderGeometry adm0_lod;
  gsg::globe::BorderGeometry adm1_lod;
  gsg::data::WorldData roster;
  std::vector<CountryChoice> country_choices;
  // Terrain textures and theater packs (empty if data/terrain is missing:
  // the globe then keeps the plain shaded sphere).
  gsg::terrain::TerrainSet terrain;
  // Natural Earth features for sector maps of any region.
  gsg::terrain::FeatureSet features;
  // States and provinces the sectors are fitted to.
  gsg::terrain::AdminSet admin;
};

[[nodiscard]] std::unique_ptr<StartupData> build_startup_data(
    std::atomic<const char*>& step) {
  auto d = std::make_unique<StartupData>();
  // Per-step wall time to stderr, so slow startups can be diagnosed.
  auto t = std::chrono::steady_clock::now();
  auto mark = [&](const char* next) {
    const auto now = std::chrono::steady_clock::now();
    std::cerr << "startup: " << step.load() << " "
              << std::chrono::duration<double>(now - t).count() << " s\n";
    t = now;
    step = next;
  };
  step = "Loading borders";
  d->dataset = gsg::borders::load_manifest(GSG_BORDERS_MANIFEST);
  mark("Indexing borders");
  d->border_index.emplace(d->dataset);
  mark("Grouping regions");
  d->grouped = build_grouped_regions(
      d->dataset, std::filesystem::path(GSG_DEFAULT_WORLD_DIR) / "observed" /
                      "region_members.csv");
  mark("Building border geometry");
  d->adm0_geom = gsg::globe::build_border_geometry(
      adm0_rings_from_dataset(d->dataset), 1.f);
  d->adm1_geom = gsg::globe::build_border_geometry(d->grouped.all, 1.f);
  d->adm0_lod = gsg::globe::build_lod_border_geometry(
      d->adm0_geom, gsg::globe::k_interactive_border_stride);
  d->adm1_lod = gsg::globe::build_lod_border_geometry(
      d->adm1_geom, gsg::globe::k_interactive_border_stride);
  mark("Loading terrain");
  {
    std::string terrain_error;
    if (!d->terrain.load(GSG_TERRAIN_DIR, terrain_error)) {
      std::cerr << "terrain: " << terrain_error << " (plain globe)\n";
    } else if (!terrain_error.empty()) {
      std::cerr << "terrain: " << terrain_error;
    }
    std::string features_error;
    if (!d->features.load(std::string(GSG_TERRAIN_DIR) + "/world/features.bin",
                          features_error)) {
      std::cerr << "terrain features: " << features_error << "\n";
    }
    gsg::app::build_admin_set(d->dataset, d->admin);
    for (auto& t : d->terrain.mutable_theaters()) {
      gsg::terrain::fit_sectors_to_admin(t, d->admin);
      gsg::terrain::describe_sectors(t, d->terrain, &d->features);
    }
  }
  mark("Loading world");
  d->roster = load_roster_world();
  d->country_choices = build_country_choices(d->roster);
  mark("Starting");
  return d;
}

void present_loading_screen(gsg::render::Renderer& renderer,
                            gsg::draw::Image& image, std::string_view step,
                            double elapsed_s) {
  const int panel_w = 320;
  const int panel_h = 76;
  const int pad = 16;
  const int x = std::max(pad, (image.width() - panel_w) / 2);
  const int y = std::max(pad, (image.height() - panel_h) / 2);
  gsg::ui::Ui ui;
  (void)ui.add_panel({x, y, panel_w, panel_h}, 10);
  (void)ui.add_label(x + pad, y + pad, "Geopolitical Strategy", 11,
                     gsg::ui::TextStyle::Heading);
  char line[96];
  std::snprintf(line, sizeof(line), "%.*s... %.0fs",
                static_cast<int>(step.size()), step.data(), elapsed_s);
  (void)ui.add_label(x + pad, y + 44, line, 11, gsg::ui::TextStyle::Muted);
  image.clear(gsg::draw::Rgba{18, 22, 28, 255});
  gsg::draw::paint_ui(image, ui, gsg::draw::UiTheme{});
  renderer.present_rgba(image.bytes().data(), image.width(), image.height());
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
    // TrueType UI face; without it the 5x7 bitmap face stays in use.
    (void)gsg::text::load_font_file(GSG_UI_FONT_PATH);
    // Tactical battle HUD face; the battle screen falls back to gsg::text.
    (void)gsg::tactical::load_battle_fonts(GSG_BATTLE_FONT_PATH,
                                           GSG_BATTLE_FONT_BOLD_PATH);
    (void)gsg::text::load_icon_font_file(GSG_ICON_FONT_PATH);
    // Monospace faces for the war-room map labels and cards.
    (void)gsg::text::load_face_file(gsg::text::Face::Mono, GSG_MONO_FONT_PATH);
    (void)gsg::text::load_face_file(gsg::text::Face::MonoBold,
                                    GSG_MONO_BOLD_FONT_PATH);

    gsg::globe::OrbitCamera camera;
    reset_default_camera(camera);
    // Higher-res sphere for the GPU path (transform-only while dragging).
    // Dense enough for the relief displacement of the terrain globe.
    const auto gpu_mesh = gsg::globe::make_uv_sphere(
        gsg::app::k_terrain_sphere_lat, gsg::app::k_terrain_sphere_lon, 1.f);

    // Heavy CPU loading runs on a worker; this thread keeps the window
    // responsive and shows progress. Renderer calls stay on this thread.
    std::atomic<const char*> load_step{"Starting"};
    auto load_future = std::async(std::launch::async, build_startup_data,
                                  std::ref(load_step));
    {
      gsg::draw::Image loading_image(window.width(), window.height());
      const auto load_t0 = std::chrono::steady_clock::now();
      for (;;) {
        if (!window.pump_events()) {
          // Closed mid-load: nothing to save, and the worker cannot be
          // cancelled, so end the process instead of blocking on it.
          ExitProcess(0);
        }
        if (window.consume_resize() && !window.is_minimized()) {
          renderer.resize(window.width(), window.height());
          loading_image = gsg::draw::Image(window.width(), window.height());
        }
        if (!window.is_minimized()) {
          present_loading_screen(
              renderer, loading_image, load_step.load(),
              std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                            load_t0)
                  .count());
        }
        if (load_future.wait_for(std::chrono::milliseconds(30)) ==
            std::future_status::ready) {
          break;
        }
      }
    }
    const auto startup = load_future.get();  // rethrows worker exceptions
    const auto& dataset = startup->dataset;
    const auto& border_index = *startup->border_index;
    const auto& grouped = startup->grouped;
    const auto& adm0_geom = startup->adm0_geom;
    const auto& adm1_geom = startup->adm1_geom;
    const auto& adm0_lod = startup->adm0_lod;
    const auto& adm1_lod = startup->adm1_lod;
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

    const bool use_gpu = renderer.try_init_globe_gpu();
    bool gpu_adm1_uploaded = false;
    std::string uploaded_theater;  // id of the theater on the GPU
    gsg::app::TheaterStream theater_stream(startup->terrain, &startup->features);
    theater_stream.set_admin(&startup->admin);
    gsg::app::LandPatchStream land_stream(startup->terrain);
    land_stream.set_admin(&startup->admin);
    // Globe (strategic overview) or region (bird's-eye sector map) state.
    gsg::app::RegionView region_view;
    // State/province borders (the sim regions) show in the region view.
    auto ensure_adm1_uploaded = [&] {
      if (use_gpu && !gpu_adm1_uploaded) {
        std::vector<gsg::render::GlobeGpuVertex> verts;
        std::vector<std::uint32_t> indices;
        border_geometry_to_gpu_lines(startup->adm1_geom, verts, indices,
                                     k_gpu_border_radius);
        renderer.upload_globe_adm1(verts, indices);
        gpu_adm1_uploaded = true;
      }
    };
    auto last_camera_keys = std::chrono::steady_clock::now();
    if (use_gpu) {
      std::vector<gsg::render::GlobeGpuVertex> verts;
      std::vector<std::uint32_t> indices;
      mesh_to_gpu_sphere(gpu_mesh, verts, indices);
      renderer.upload_globe_sphere(verts, indices);
      // Full-detail ADM0 on the GPU (no LOD while dragging).
      border_geometry_to_gpu_lines(adm0_geom, verts, indices, k_gpu_border_radius);
      renderer.upload_globe_borders(verts, indices);
      std::cerr << "GPU globe path enabled (full-detail ADM0 borders)\n";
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
        std::cerr << (ok ? "GPU terrain globe enabled\n"
                         : "GPU terrain upload failed; plain globe\n");
      }
    } else {
      std::cerr << "GPU globe init failed; using CPU present_rgba fallback\n";
    }

    const auto& roster = startup->roster;
    const auto& country_choices = startup->country_choices;
    const auto debt_index = load_stat_index("gov_gross_debt_pct_gdp");
    const auto gdp_pc_index = load_stat_index("gdp_per_capita_usd");

    gsg::SimulationConfig sim_config{};
    sim_config.start_paused = true;
    gsg::Simulation sim{sim_config};
    // States and provinces named in the region view (built on first use and
    // again when the world's region list changes, e.g. after a load).
    std::vector<gsg::app::StateLabel> state_labels;
    std::size_t state_labels_from = 0;
    auto refresh_state_labels = [&] {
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
    };
    gsg::ui::SimTimeController sim_time(sim_config.start_date);
    // War damage and tired companies marked on the states of the region view.
    // Only the player's own companies are counted.
    auto state_overlays = [&] {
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
    };

    // Region graph for companies (neighbours, terrain, deposits). Shared by
    // every game started in this window; a missing file leaves companies
    // without movement or income, which the war room reports.
    std::shared_ptr<const gsg::RegionMap> region_map;
    try {
      region_map = gsg::load_region_map(
          (std::filesystem::path{GSG_DEFAULT_WORLD_DIR} / "region_geo.csv")
              .string());
    } catch (const std::exception& ex) {
      std::cerr << "Companies: " << ex.what() << '\n';
    }
    gsg::warroom::WarRoom warroom;
    std::string hover_region;
    const auto app_start = std::chrono::steady_clock::now();
    auto attach_forces = [&] {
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
    };

    AppScreen screen = AppScreen::MainMenu;
    MainMenuUi main_menu = build_main_menu(window.width(), window.height());
    CountrySelectUi country_select =
        build_country_select(window.width(), window.height());
    int country_page = 0;
    std::string country_query;
    std::vector<std::size_t> country_matches =
        match_countries(country_choices, country_query);
    refresh_country_page(country_select, country_choices, country_matches,
                         country_query, country_page);
    std::string menu_status = "Build 1.0";

    gsg::ui::PlayHud hud =
        gsg::ui::build_play_hud(window.width(), window.height());
    gsg::ui::ControlsLegend legend;
    gsg::ui::build_controls_legend(hud.ui, legend, window.width(),
                                   window.height());
    layout_playing_legend(hud, legend, window.width(), window.height());
    PlayerGraphs player_graphs = make_player_graphs();
    for (auto& graph : player_graphs) {
      graph.panel = hud.ui.add_panel({0, 0, 0, 0}, 20);
      graph.label =
          hud.ui.add_label(0, 0, graph.name, 21, gsg::ui::TextStyle::Muted);
    }
    CausePanels cause_panels = make_cause_panels(hud.ui);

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

    // The other side's answer to the last diplomatic action, shown on the
    // status line while the same country stays selected, for 30 days.
    struct DiploReply {
      std::string text;
      std::string target;
      std::uint64_t day = 0;
    } diplo_reply;
    int law_hint = -1;  // law row under the pointer; its effects show instead
    auto refresh_playing_labels = [&](const char* frame_text) {
      refresh_top_bar(hud, sim_time, show_adm1, frame_text);
      refresh_inspector(hud, sim.world(), sim_time, selection, roster,
                        debt_index, gdp_pc_index);
      refresh_player_badge(hud, sim.world());
      refresh_milestone_notice(hud, sim.world());
      refresh_viewing_banner(hud, sim.world(), selection);
      refresh_policy_rows(hud, sim.world());
      if (law_hint >= 0) {
        (void)hud.ui.set_label_text(
            hud.laws.summary,
            gsg::law_effect_text(gsg::law_catalogue()[static_cast<std::size_t>(law_hint)]));
      }
      refresh_diplomacy(hud, sim.world(), selection);
      if (!diplo_reply.text.empty()) {
        const auto* shown = selection && selection->place.found
                                ? find_sim_country(sim.world(), selection->place.iso)
                                : nullptr;
        if (shown && shown->id == diplo_reply.target &&
            sim.world().forces().day() <= diplo_reply.day + 30) {
          (void)hud.ui.set_label_text(hud.diplo_status, diplo_reply.text);
        } else {
          diplo_reply.text.clear();
        }
      }
      refresh_info_cards(hud, sim.world());
      // Place the top bar from the strings just written so a longer frame
      // time cannot sit on top of Regions or the Save button.
      gsg::ui::layout_play_hud(hud, window.width(), window.height());
      refresh_cause_panels(cause_panels, hud.ui, sim.world());
    };

    auto enter_playing = [&] {
      screen = AppScreen::Playing;
      selection = std::nullopt;
      grab_point.reset();
      was_primary_down = false;
      gsg::ui::set_play_tab(hud, gsg::ui::PlayTab::Globe);
      reset_player_graphs(player_graphs, sim.world());
      warroom.reset();
      // Fight manually opens the tactical battle layer.
      warroom.set_manual_available(true);
      hover_region.clear();
      // Start on the player's country, with sun + planets visible.
      reset_default_camera(camera);
      clear_highlights();
      const auto& player_id = sim.world().player_country();
      if (!player_id.empty()) {
        apply_player_country_highlight(dataset, player_id, player_hl_mesh,
                                       use_gpu, renderer);
        if (const auto center = country_center_direction(dataset, player_id)) {
          point_camera_at(camera, *center);
          selection = player_selection(*center, player_id, sim.world());
        }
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
      gsg::ui::set_play_tab(hud, gsg::ui::PlayTab::Globe);
      clear_highlights();
      dirty = true;
    };

    auto toggle_decisions_panel = [&] {
      gsg::ui::set_play_tab(hud, hud.tab == gsg::ui::PlayTab::Policy
                                     ? gsg::ui::PlayTab::Globe
                                     : gsg::ui::PlayTab::Policy);
      gsg::ui::layout_play_hud(hud, window.width(), window.height());
      dirty = true;
    };

    auto start_new_game_with_country = [&](const CountryChoice& choice) {
      gsg::SimulationConfig cfg{};
      cfg.start_paused = true;
      sim = gsg::Simulation{cfg};
      sim.load_world_data(roster);
      {
        // Sourced statistics seed the external sector (trade, exchange rate,
        // reserves; economy stage 5). Optional: without the file, no country
        // trades through that model.
        std::string stats_error;
        const auto stat_rows = gsg::data::load_statistics_file(
            (std::filesystem::path{GSG_DEFAULT_WORLD_DIR}.parent_path() / "statistics" /
             "indicators.csv")
                .string(),
            stats_error);
        if (stats_error.empty()) {
          (void)sim.world().seed_external_sector(stat_rows);
        }
        // Program levels start neutral even without the pack; sourced research
        // overrides where the pack has it (D-017).
        (void)sim.world().seed_starting_programs(
            stats_error.empty() ? stat_rows : std::vector<gsg::data::StatRow>{});
      }
      if (!sim.world().set_player_country(choice.id)) {
        menu_status = "Could not set player country.";
        screen = AppScreen::MainMenu;
        layout_main_menu(main_menu, window.width(), window.height());
        (void)main_menu.ui.set_label_text(main_menu.status, menu_status);
        dirty = true;
        return;
      }
      attach_forces();
      gsg::seed_starting_forces(sim.world());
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
        attach_forces();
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
        (void)hud.ui.set_label_text(hud.frame_label, "Saved gsg_save.txt");
      } catch (const std::exception& ex) {
        (void)hud.ui.set_label_text(hud.frame_label,
                                   std::string("Save failed: ") + ex.what());
      }
      dirty = true;
    };

    // Opaque charcoal panels, quiet edges, amber selection. Defined once
    // on UiTheme so the menu and the in-game column match.
    gsg::draw::UiTheme theme{};

    // Sim region under a screen pixel ("" off the globe or over sea).
    auto region_at = [&](int x, int y) -> std::string {
      const auto hit = gsg::globe::pick_globe(camera, x, y, window.width(),
                                              window.height(), 1.f);
      if (!hit) {
        return {};
      }
      const auto place =
          border_index.query(static_cast<double>(hit->latitude_deg),
                             static_cast<double>(hit->longitude_deg));
      if (!place.has_region) {
        return {};
      }
      if (const auto it = grouped.adm1_to_sim.find(place.region_id);
          it != grouped.adm1_to_sim.end()) {
        return it->second;
      }
      return place.region_id;
    };

    // Select the country (and region) under a screen pixel: highlight it
    // and show it in the country card. Off the globe clears the selection.
    auto select_place_at = [&](int px, int py) {
      const auto hit = gsg::globe::pick_globe(
          camera, px, py, window.width(),
          window.height(), 1.f);
      if (hit) {
        PlaceSelection sel;
        sel.hit = *hit;
        sel.place = border_index.query(
            static_cast<double>(hit->latitude_deg),
            static_cast<double>(hit->longitude_deg));
        if (sel.place.has_region) {
          if (const auto mapped = grouped.adm1_to_sim.find(sel.place.region_id);
              mapped != grouped.adm1_to_sim.end()) {
            sel.place.region_id = mapped->second;
          }
        }
        selection = std::move(sel);

        if (selection->place.found && !selection->place.iso.empty()) {
          const bool country_changed =
              selection->place.iso != highlight_iso;
          bool region_changed = false;
          if (country_changed) {
            highlight_iso = selection->place.iso;
            const auto rings = adm0_rings_for_iso(dataset, highlight_iso);
            country_hl_geom =
                gsg::globe::build_border_geometry(rings, 1.f);
            country_hl_mesh = gsg::globe::build_selection_highlight(
                rings, gsg::globe::country_highlight_style());
            country_hl_cache = {};
            // The player's own country keeps its green layer; the target
            // layer stays empty so no orange covers it.
            if (selection->place.iso == sim.world().player_country()) {
              country_hl_geom = {};
              country_hl_mesh = {};
            }
          }
          if (selection->place.has_region &&
              !selection->place.region_id.empty()) {
            if (country_changed ||
                selection->place.region_id != highlight_region_id) {
              highlight_region_id = selection->place.region_id;
              const auto outline = grouped.outlines.find(highlight_region_id);
              if (outline != grouped.outlines.end()) {
                region_hl_geom = gsg::globe::build_border_geometry(
                    outline->second, 1.f);
                region_hl_mesh = gsg::globe::build_selection_highlight(
                    outline->second, gsg::globe::region_highlight_style());
              } else {
                region_hl_geom = {};
                region_hl_mesh = {};
              }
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
    };

    // Right-click country menu: every diplomatic and trade action the player
    // has toward a country they do not control, with what each does or why
    // it is closed (gsg/sim/diplomacy.hpp holds the rules).
    auto show_country_menu = [&](const std::string& target_id, int mx, int my) {
      const auto& player_id = sim.world().player_country();
      const auto* target = sim.world().find_country(target_id);
      if (player_id.empty() || !target || target_id == player_id) {
        gsg::ui::close_country_menu(hud);
        return;
      }
      const auto options = gsg::diplomacy_options(sim.world(), player_id, target_id);
      std::vector<gsg::ui::CountryMenuEntry> entries;
      entries.reserve(options.size() + 4);
      std::optional<gsg::DiploGroup> group;
      for (const auto& o : options) {
        if (!group || *group != o.group) {
          group = o.group;
          gsg::ui::CountryMenuEntry header;
          header.label = std::string(gsg::diplo_group_name(o.group));
          header.header = true;
          entries.push_back(std::move(header));
        }
        gsg::ui::CountryMenuEntry e;
        e.label = o.label;
        e.detail = o.detail;
        e.enabled = o.available;
        e.action = static_cast<int>(o.action);
        entries.push_back(std::move(e));
      }
      gsg::ui::open_country_menu(hud, mx, my, window.width(), window.height(), target_id,
                                 display_or_id(target->name, target->id),
                                 gsg::relation_summary(sim.world(), player_id, target_id),
                                 entries);
      dirty = true;
    };
    // Same place, fresh numbers (after an action or a new day).
    auto refresh_country_menu = [&] {
      if (hud.country_menu.open) {
        const std::string target = hud.country_menu.target;
        show_country_menu(target, hud.country_menu.anchor_x, hud.country_menu.anchor_y);
      }
    };

    // Sim region at a latitude / longitude ("" over sea).
    auto region_of_latlon = [&](double lat, double lon) -> std::string {
      const auto place = border_index.query(lat, lon);
      if (!place.has_region) {
        return {};
      }
      if (const auto it = grouped.adm1_to_sim.find(place.region_id);
          it != grouped.adm1_to_sim.end()) {
        return it->second;
      }
      return place.region_id;
    };
    // Theater id -> sim region -> indices of its sectors in that region
    // (filled on first use; theater ids are stable, pointers are not).
    std::unordered_map<std::string,
                       std::unordered_map<std::string, std::vector<std::size_t>>>
        theater_sectors;

    // Latitude / longitude to screen for the war-room overlay: the camera's
    // view-projection plus a front-face test on the unit globe.
    auto make_projector = [&] {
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
      proj.region_outline = [cam, w, h, height_fn, &grouped](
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
      // Region view: companies stand on the sectors of the open region that
      // lie inside their sim region (keyed by theater id, which is stable).
      const gsg::terrain::Theater* th = region_view.theater();
      if (th && !th->sectors.empty()) {
        auto& by_region = theater_sectors[th->id];
        if (by_region.empty()) {
          for (std::size_t i = 0; i < th->sectors.size(); ++i) {
            const auto& lb = th->sectors[i].label;
            by_region[region_of_latlon(lb.lat, lb.lon)].push_back(i);
          }
        }
        const auto* sectors = &by_region;
        proj.site = [th, sectors](const std::string& id, std::uint32_t key,
                                  gsg::warroom::MapSite& out) {
          const auto it = sectors->find(id);
          return it != sectors->end() &&
                 gsg::warroom::sector_site(th->sectors, it->second, key, out);
        };
        // Sector moves: the sector under a point, and pixels back to the
        // ground (as the region hover picks it).
        proj.site_at = [th](double lat, double lon,
                            gsg::warroom::MapSite& out) {
          const int i = gsg::terrain::sector_at(th->sectors, lat, lon);
          if (i < 0) {
            return false;
          }
          gsg::warroom::fill_sector_site(
              th->sectors[static_cast<std::size_t>(i)], out);
          return true;
        };
        proj.unproject = [cam, w, h](int x, int y, double& lat, double& lon) {
          const auto hit = gsg::globe::pick_globe(cam, x, y, w, h, 1.f);
          if (!hit) {
            return false;
          }
          lat = hit->latitude_deg;
          lon = hit->longitude_deg;
          return true;
        };
      }
      // 0 at the whole-globe view, 1 at the closest regional zoom.
      proj.detail = gsg::globe::map_detail(camera);
      // Region view at state scale (no sectors yet): full badges per state.
      proj.region_view = region_view.active();
      return proj;
    };
    auto war_time = [&] {
      return std::chrono::duration<float>(std::chrono::steady_clock::now() -
                                          app_start)
          .count();
    };

    using clock = std::chrono::steady_clock;
    auto last_tick = clock::now();

    // Tactical battle layer (second rendering layer). `last_battle_result`
    // holds the outcome of the latest fight until the strategic side applies it.
    std::unique_ptr<gsg::tactical::BattleScreen> battle;
    std::optional<gsg::tactical::EngagementResult> last_battle_result;
    std::uint64_t battle_counter = 0;
    // Engagement the open battle was started for (0 = sample battle).
    std::uint32_t battle_engagement = 0;
    auto battle_options = [&] {
      gsg::tactical::BattleScreenOptions bopt;
      const auto* pc = sim.world().find_country(sim.world().player_country());
      std::string label = pc ? (pc->name.empty() ? pc->id : pc->name) : "PLAYER";
      std::transform(label.begin(), label.end(), label.begin(), [](unsigned char ch) {
        return static_cast<char>(std::toupper(ch));
      });
      if (pc) {
        label += " [" + pc->id + "]";
      }
      bopt.player_label = label;
      bopt.build_label = "GEOPOLITICAL STRATEGY GAME // BUILD 1.1";
      if (pc) {
        bopt.army_strength = pc->army_strength;
        bopt.strength_per_soldier = gsg::ForcesParams::k_strength_per_soldier;
      }
      return bopt;
    };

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
          refresh_country_page(country_select, country_choices, country_matches,
                               country_query, country_page);
        }
        gsg::ui::layout_play_hud(hud, window.width(), window.height());
        layout_playing_legend(hud, legend, window.width(), window.height());
        dirty = true;
        borders_need_refresh = true;
      }

      window.set_text_input(screen == AppScreen::CountrySelect);
      const auto keys = window.consume_keys();
      const auto pointer = window.consume_pointer();
      const bool primary_down = pointer.primary_down;

      if (keys.had_input && keys.quit && !battle) {
        window.request_close();
      }

      // Tactical battle layer: while a battle is open it owns input and the
      // whole frame, and strategic time stands still.
      if (battle) {
        gsg::tactical::BattleInput bin;
        bin.mouse_x = pointer.x;
        bin.mouse_y = pointer.y;
        bin.click = pointer.click;
        bin.dragging = pointer.dragging;
        bin.drag_dx = pointer.dragging ? pointer.dx : 0.f;
        bin.drag_dy = pointer.dragging ? pointer.dy : 0.f;
        bin.wheel = pointer.wheel_delta;
        bin.keys = keys.pressed;
        battle->update(bin, dt);
        if (battle->done()) {
          last_battle_result = battle->result();
          const auto& r = *last_battle_result;
          std::cerr << "Battle " << r.engagement_id << " over after " << r.turns
                    << " turns: attacker " << r.attacker_killed << " KIA / "
                    << r.attacker_wounded << " WIA, defender " << r.defender_killed
                    << " KIA / " << r.defender_wounded << " WIA, territory "
                    << r.territory_secured01 << '\n';
          battle.reset();
          // A company engagement: the result goes back to the strategic map.
          if (battle_engagement != 0 &&
              r.engagement_id == std::to_string(battle_engagement)) {
            (void)gsg::resolve_engagement(sim.world(), battle_engagement,
                                          to_outcome(r));
          }
          battle_engagement = 0;
          dirty = true;
          borders_need_refresh = true;
          last_tick = clock::now();
          continue;
        }
        if (!window.is_minimized()) {
          battle->render(framebuffer);
          renderer.present_rgba(framebuffer.bytes().data(), framebuffer.width(),
                                framebuffer.height());
        }
        continue;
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
      } else if (screen == AppScreen::CountrySelect) {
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
      } else if (screen == AppScreen::Playing) {
        // Wall-clock → day ticks via SimTimeController, then catch the live
        // simulation up so economy/politics advance with the displayed date.
        if (sim_time.update(dt) > 0) {
          dirty = true;
        }
        const auto day_before = sim.clock().day_index();
        while (sim.clock().day_index() < sim_time.clock().day_index()) {
          const auto month = sim.clock().current_date().month;
          sim.world().advance_day(sim.rng());
          sample_player_graphs(player_graphs, sim.world(), true);
          sim.clock().tick_one_day();
          if (sim.clock().current_date().month != month) {
            sim.world().apply_ai_governments();
          }
        }
        if (sim.clock().day_index() != day_before) {
          refresh_country_menu();
        }
        // A player engagement waits for Fight / Auto-resolve: hold time.
        if (warroom.wants_pause(sim.world()) && !sim_time.clock().paused()) {
          sim_time.pause();
          gsg::ui::set_play_tab(hud, gsg::ui::PlayTab::Globe);
          gsg::ui::layout_play_hud(hud, window.width(), window.height());
          dirty = true;
        }
        sim.clock().set_paused(sim_time.clock().paused());
        sim.clock().set_speed(sim_time.clock().speed());

        // B starts a sample engagement (debug entry until the companies
        // layer raises real ones).
        if (keys.had_input && keys.pressed.find('B') != std::string::npos) {
          const auto bopt = battle_options();
          ++battle_counter;
          auto setup = gsg::tactical::make_sample_setup(
              static_cast<std::uint64_t>(sim.clock().day_index()) * 131ULL + battle_counter);
          battle = std::make_unique<gsg::tactical::BattleScreen>(setup, bopt);
          battle_engagement = 0;
          continue;
        }

        // V drops into the tactical view of the open region (or the region
        // under the cursor on the globe) at any time, battle or not.
        if (keys.had_input && keys.pressed.find('V') != std::string::npos) {
          std::string region;
          if (region_view.active()) {
            region = region_of_latlon(region_view.center_lat(), region_view.center_lon());
          }
          if (region.empty()) {
            region = region_at(pointer.x, pointer.y);
          }
          if (region.empty()) {
            if (const auto* c = sim.world().find_country(sim.world().player_country())) {
              region = c->capital_region;
            }
          }
          if (!region.empty()) {
            const auto& rmap = sim.world().forces().map();
            ++battle_counter;
            const auto setup = patrol_setup(
                sim.world(), region, rmap ? rmap->find(region) : nullptr,
                static_cast<std::uint64_t>(sim.clock().day_index()) * 131ULL + battle_counter);
            sim_time.pause();
            battle = std::make_unique<gsg::tactical::BattleScreen>(setup, battle_options());
            battle_engagement = 0;
            continue;
          }
        }

        if (keys.had_input) {
          if (keys.toggle_legend) {
            (void)gsg::ui::toggle_controls_legend(hud.ui, legend);
            dirty = true;
          }
          if (keys.toggle_decisions) {
            toggle_decisions_panel();
          }
          if (keys.toggle_adm1) {
            show_adm1 = !show_adm1;
            borders_need_refresh = true;
            if (show_adm1) {
              ensure_adm1_uploaded();
            }
            dirty = true;
          }
          if (keys.reset_view && screen == AppScreen::Playing) {
            gsg::app::RegionView::reset_view(camera);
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
          if (keys.command != 0 && hud.tab == gsg::ui::PlayTab::Globe &&
              warroom.on_key(sim.world(), keys.command)) {
            dirty = true;
          }
          // Escape first closes war-room cards and orders, then the menu.
          if (keys.menu_back) {
            if (hud.country_menu.open) {
              gsg::ui::close_country_menu(hud);
              dirty = true;
            } else if (warroom.on_key(sim.world(), 27)) {
              dirty = true;
            } else if (region_view.active()) {
              region_view.leave(camera);
              grab_point.reset();
              dirty = true;
              borders_need_refresh = true;
            } else {
              return_to_menu();
            }
          }
        }
        if (screen != AppScreen::Playing) {
          continue;
        }
        const bool war_map = hud.tab == gsg::ui::PlayTab::Globe;
        if (war_map && pointer.had_input && !pointer.dragging) {
          hover_region = region_at(pointer.x, pointer.y);
          warroom.on_pointer_move(pointer.x, pointer.y, hover_region);
          dirty = true;
        }
        // The globe shows on the Globe and Diplomacy pages; the others cover it.
        const bool globe_shown =
            war_map || hud.tab == gsg::ui::PlayTab::Diplomacy;
        if (!globe_shown && hud.country_menu.open) {
          gsg::ui::close_country_menu(hud);
          dirty = true;
        }
        // Right-clicks on a panel stay with the panel, not the globe behind it.
        const bool right_on_panel =
            pointer.right_click &&
            hud.ui.hit_test(pointer.right_click_x, pointer.right_click_y).has_value();
        if (globe_shown && pointer.right_click && !right_on_panel) {
          // A selected company takes the right-click as a move order;
          // otherwise a country the player does not control opens its menu.
          const auto r = war_map ? warroom.on_right_click(
                                       sim.world(),
                                       region_at(pointer.right_click_x,
                                                 pointer.right_click_y),
                                       pointer.right_click_x, pointer.right_click_y)
                                 : gsg::warroom::ClickResult{};
          if (!r.consumed) {
            select_place_at(pointer.right_click_x, pointer.right_click_y);
            const auto* picked =
                (selection && selection->place.found && !selection->place.iso.empty())
                    ? find_sim_country(sim.world(), selection->place.iso)
                    : nullptr;
            if (picked && picked->id != sim.world().player_country()) {
              show_country_menu(picked->id, pointer.right_click_x,
                                pointer.right_click_y);
            } else {
              gsg::ui::close_country_menu(hud);
            }
          }
          dirty = true;
        }
        // Fight manually: open the tactical layer on this engagement. The
        // result is applied when the battle screen closes.
        if (const auto manual = warroom.take_manual_battle()) {
          if (const auto* e = sim.world().forces().find_engagement(*manual)) {
            const auto& rmap = sim.world().forces().map();
            const auto input = gsg::engagement_input(sim.world(), *e);
            const auto setup =
                to_battle_setup(input, rmap ? rmap->find(input.region) : nullptr);
            battle = std::make_unique<gsg::tactical::BattleScreen>(
                setup, battle_options());
            battle_engagement = *manual;
            last_tick = clock::now();
            continue;
          }
        }

        gsg::ui::PointerInput pin{pointer.x, pointer.y, primary_down};
        hud.ui.update(pin);
        if (const int over = hovered_law(hud, pointer.x, pointer.y); over != law_hint) {
          law_hint = over;
          dirty = true;
        }
        refresh_policy_rows(hud, sim.world());
        refresh_diplomacy(hud, sim.world(), selection);
        bool clicked_ui = false;
        // The country menu sits over everything: its buttons act, a click
        // inside it does nothing else, and a click outside closes it.
        if (hud.country_menu.open && pointer.click) {
          clicked_ui = true;
          dirty = true;
          const auto hit = hud.ui.hit_test(pointer.click_x, pointer.click_y);
          if (hit && *hit == hud.country_menu.close_btn) {
            gsg::ui::close_country_menu(hud);
          } else if (const auto action =
                         hit ? gsg::ui::country_menu_action(hud, *hit) : std::nullopt) {
            const std::string target = hud.country_menu.target;
            const auto res = gsg::perform_diplomacy(
                sim.world(), sim.world().player_country(), target,
                static_cast<gsg::DiploAction>(*action));
            gsg::ui::set_country_menu_result(hud, res.message, res.done);
            refresh_country_menu();
            refresh_diplomacy(hud, sim.world(), selection);
            gsg::ui::layout_play_hud(hud, window.width(), window.height());
          } else if (!gsg::ui::country_menu_contains(hud, pointer.click_x,
                                                     pointer.click_y)) {
            gsg::ui::close_country_menu(hud);
          }
        }
        // War-room cards and badges sit over the map and the HUD column.
        if (war_map && pointer.click && !clicked_ui) {
          const auto r = warroom.on_click(
              sim.world(), pointer.click_x, pointer.click_y,
              region_at(pointer.click_x, pointer.click_y));
          if (r.consumed) {
            clicked_ui = true;
            dirty = true;
          }
          // A company marker on the globe opens its region view.
          if (!r.open_region.empty() && !region_view.active()) {
            const auto& rmap = sim.world().forces().map();
            if (const auto* g = rmap ? rmap->find(r.open_region) : nullptr) {
              region_view.enter(camera, g->lat, g->lon, startup->terrain);
              grab_point.reset();
              borders_need_refresh = true;
            }
          }
        }
        if (pointer.click && !clicked_ui) {
          const auto hit =
              hud.ui.hit_test(pointer.click_x, pointer.click_y);
          if (hit) {
            clicked_ui = true;
            if (hit == hud.save_btn) {
              try_save_game();
            } else if (hit == hud.menu_btn) {
              return_to_menu();
            } else if (auto tab = gsg::ui::tab_for_button(hud, *hit); tab) {
              gsg::ui::set_play_tab(hud, *tab);
              gsg::ui::layout_play_hud(hud, window.width(), window.height());
              dirty = true;
            } else if (hit == hud.back_to_player_btn) {
              // Back to the player's country, which keeps its green layer.
              const auto& player_id = sim.world().player_country();
              if (const auto center = country_center_direction(dataset, player_id)) {
                point_camera_at(camera, *center);
                selection = player_selection(*center, player_id, sim.world());
              }
              clear_highlights();
              dirty = true;
              borders_need_refresh = true;
            } else if (hit == hud.pause_btn) {
              sim_time.toggle_pause();
              dirty = true;
            } else if (hit == hud.speed_day_btn) {
              sim_time.set_speed_days_per_second(
                  gsg::ui::SimTimeController::k_speed_day);
              dirty = true;
            } else if (hit == hud.speed_week_btn) {
              sim_time.set_speed_days_per_second(
                  gsg::ui::SimTimeController::k_speed_week);
              dirty = true;
            } else if (hit == hud.speed_month_btn) {
              sim_time.set_speed_days_per_second(
                  gsg::ui::SimTimeController::k_speed_month);
              dirty = true;
            } else {
              const auto& player_id = sim.world().player_country();
              for (std::size_t i = 0; i < hud.rows.size(); ++i) {
                const auto& row = hud.rows[i];
                if (hit != row.minus && hit != row.plus) {
                  continue;
                }
                if (player_id.empty()) {
                  break;
                }
                const auto* player = sim.world().find_country(player_id);
                if (!player) {
                  break;
                }
                double v = read_decision_value(*player, k_policy_fields[i]);
                if (hit == row.minus) {
                  v -= k_decision_step;
                } else {
                  v += k_decision_step;
                }
                (void)apply_decision_value(sim.world(), player_id,
                                           k_policy_fields[i], v);
                refresh_policy_rows(hud, sim.world());
                dirty = true;
                break;
              }
              // Laws card (P3a): enact or repeal, on the same rules as the AI.
              const auto catalogue = gsg::law_catalogue();
              for (std::size_t i = 0; i < hud.laws.rows.size() && i < catalogue.size(); ++i) {
                if (hit != hud.laws.rows[i].action || player_id.empty()) {
                  continue;
                }
                const auto* player = sim.world().find_country(player_id);
                if (!player) {
                  break;
                }
                const auto& law = catalogue[i];
                (void)(gsg::is_adopted(player->government, law.id)
                           ? sim.world().repeal_law(player_id, law.id)
                           : sim.world().enact_law(player_id, law.id));
                refresh_policy_rows(hud, sim.world());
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
                bool aid_failed = false;
                std::string peace_reply;
                std::optional<gsg::DiploResult> alliance;
                if (hit == hud.sanction_btn) {
                  (void)sim.world().set_sanction(player_id, target->id, true);
                  dirty = true;
                } else if (hit == hud.lift_btn) {
                  (void)sim.world().set_sanction(player_id, target->id, false);
                  dirty = true;
                } else if (hit == hud.aid_btn) {
                  aid_failed = !gsg::perform_diplomacy(sim.world(), player_id, target->id,
                                                       gsg::DiploAction::SendAid)
                                    .done;
                  dirty = true;
                } else if (hit == hud.war_btn) {
                  (void)gsg::declare_war(sim.world(), player_id, target->id);
                  dirty = true;
                } else if (hit == hud.peace_btn) {
                  const auto answer = gsg::offer_peace(sim.world(), player_id, target->id);
                  peace_reply = std::string(gsg::accepts(answer) ? "Peace agreed: "
                                                                 : "Peace refused: ") +
                                std::string(gsg::peace_answer_text(answer));
                  dirty = true;
                } else if (hit == hud.alliance_btn) {
                  // Same rule as the country menu: they accept only when
                  // relations are friendly, and the alliance then holds.
                  alliance = gsg::perform_diplomacy(sim.world(), player_id, target->id,
                                                    gsg::DiploAction::ProposeAlliance);
                  dirty = true;
                }
                refresh_diplomacy(hud, sim.world(), selection);
                gsg::ui::layout_play_hud(hud, window.width(), window.height());
                // Kept, because the labels are rebuilt before every frame.
                diplo_reply = {aid_failed ? std::string("Aid failed")
                               : alliance ? alliance->message
                                          : peace_reply,
                               target->id, sim.world().forces().day()};
                refresh_country_menu();
              } else if (hit == hud.sanction_btn || hit == hud.lift_btn ||
                         hit == hud.aid_btn || hit == hud.war_btn ||
                         hit == hud.peace_btn || hit == hud.alliance_btn) {
                (void)hud.ui.set_label_text(hud.diplo_status,
                                            "Select a foreign country first");
                dirty = true;
              }
            }
          }
        }

        if (!clicked_ui && screen == AppScreen::Playing && pointer.had_input) {
          if (pointer.wheel_delta != 0.f) {
            // Zooming in at the globe's limit opens the region view; zooming
            // out of a region returns to the globe.
            // Zoom toward the cursor; below ~1,600 km the region view
            // (states as regions) takes over, no snapping or loading.
            if (region_view.on_wheel(camera, pointer.wheel_delta, pointer.x, pointer.y,
                                     window.width(), window.height(),
                                     startup->terrain)) {
              grab_point.reset();
            }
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
            } else if (region_view.active() &&
                       (std::fabs(pointer.dx) > 0.f || std::fabs(pointer.dy) > 0.f)) {
              // Near the horizon there is no ground to grab: pan by the drag.
              region_view.pan_pixels(camera, pointer.dx, pointer.dy, window.height());
              dirty = true;
              borders_need_refresh = true;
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
          // Right or middle drag turns and tilts the region view.
          if (region_view.on_turn(camera, pointer.turn_dx, pointer.turn_dy)) {
            grab_point.reset();
            dirty = true;
            borders_need_refresh = true;
          }

          if (pointer.click) {
            select_place_at(pointer.click_x, pointer.click_y);
          }
        }

        if (was_primary_down && !primary_down) {
          borders_need_refresh = true;
          dirty = true;
          grab_point.reset();
        }
        was_primary_down = primary_down;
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

        // Diplomacy keeps the globe, because a target is picked on it. The
        // Policy, Military and Trade pages cover the window without it.
        if (hud.tab != gsg::ui::PlayTab::Globe &&
            hud.tab != gsg::ui::PlayTab::Diplomacy) {
          // The borders are redrawn when the globe comes back.
          framebuffer.clear(gsg::draw::Rgba{18, 22, 28, 255});
          refresh_playing_labels("");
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
          // Sector maps belong to the region view; the globe shows none.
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
            std::vector<gsg::render::GlobeGpuColorVertex> sector_verts;
            std::vector<std::uint32_t> sector_indices;
            gsg::app::build_sector_lines(*theater, sector_verts, sector_indices);
            renderer.upload_globe_sector_lines(sector_verts, sector_indices);
            gsg::app::build_admin_lines(*theater, sector_verts, sector_indices);
            renderer.upload_globe_admin_lines(sector_verts, sector_indices);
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
          // State lines in the region view, handing over to the sector
          // map's own lines up close.
          constants.state_lines_alpha =
              region_view.active() && constants.land_on
                  ? std::clamp(1.f - constants.sector_alpha, 0.f, 1.f)
                  : 0.f;
          constants.region_mode = region_view.active();
          if (theater) {
            gsg::app::draw_sector_labels(framebuffer, camera, startup->terrain,
                                         *theater, constants.sector_alpha,
                                         region_view.active());
          }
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

          char frame_buf[64];
          std::snprintf(frame_buf, sizeof(frame_buf),
                        interactive ? "GPU drag %.1f ms" : "GPU frame %.1f ms",
                        last_gpu_frame_ms);
          refresh_playing_labels(frame_buf);
          show_page_charts(hud, player_graphs, cause_panels,
                           framebuffer.width());
          const bool war_layer = hud.tab == gsg::ui::PlayTab::Globe;
          if (war_layer) {
            warroom.paint_map(framebuffer, sim.world(), make_projector(),
                              war_time());
          }
          gsg::draw::paint_ui(framebuffer, hud.ui, theme);
          draw_player_graphs(framebuffer, hud.ui, player_graphs);
          if (war_layer) {
            warroom.paint_panels(framebuffer, sim.world());
          }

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
          redraw_scene(framebuffer, camera, space_backdrop, adm0_geom, adm0_lod,
                       adm0_cache, adm1_geom, adm1_lod, adm1_cache, chl,
                       country_hl_cache, &country_hl_mesh, &player_hl_mesh, rhl,
                       region_hl_cache,
                       &region_hl_mesh, show_adm1, update_borders, interactive,
                       &border_ms, selection);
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
          refresh_playing_labels(frame_buf);
          show_page_charts(hud, player_graphs, cause_panels,
                           framebuffer.width());
          const bool war_layer = hud.tab == gsg::ui::PlayTab::Globe;
          if (war_layer) {
            warroom.paint_map(framebuffer, sim.world(), make_projector(),
                              war_time());
          }
          gsg::draw::paint_ui(framebuffer, hud.ui, theme);
          draw_player_graphs(framebuffer, hud.ui, player_graphs);
          if (war_layer) {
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
    }
    return 0;
  } catch (const std::exception& ex) {
    std::cerr << "Fatal: " << ex.what() << '\n';
    MessageBoxA(nullptr, ex.what(), "Geopolitical Strategy Game",
                MB_OK | MB_ICONERROR);
    return 1;
  }
}
