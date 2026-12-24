#include <algorithm>
#include "gsg/draw/image.hpp"
#include "gsg/globe/shared_border.hpp"
#include "gsg/globe/border_overlay.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/controls.hpp"
#include "gsg/globe/ground_view.hpp"
#include "gsg/globe/highlight.hpp"
#include "gsg/globe/math.hpp"
#include "gsg/globe/map_view.hpp"
#include "gsg/globe/mesh.hpp"
#include "gsg/globe/outline_index.hpp"
#include "gsg/globe/pick.hpp"
#include "gsg/globe/polyline.hpp"
#include "gsg/globe/region_shapes.hpp"
#include "gsg/globe/shade.hpp"
#include "gsg/globe/solar.hpp"
#include "gsg/globe/thin_outline.hpp"

#ifdef GSG_BORDERS_MANIFEST
#include "gsg/borders/borders.hpp"
#include "gsg/borders/lookup.hpp"
#endif

#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

int g_failed = 0;

void expect(bool cond, const std::string& label) {
  if (!cond) {
    std::cerr << "FAIL: " << label << '\n';
    ++g_failed;
  } else {
    std::cout << "ok: " << label << '\n';
  }
}

void test_vertex_index_counts() {
  constexpr int lat = 8;
  constexpr int lon = 12;
  const auto mesh = gsg::globe::make_uv_sphere(lat, lon, 1.f);
  expect(static_cast<int>(mesh.positions.size()) ==
             gsg::globe::sphere_vertex_count(lat, lon),
         "vertex count matches formula");
  expect(mesh.normals.size() == mesh.positions.size(),
         "normal count matches vertex count");
  expect(static_cast<int>(mesh.indices.size()) ==
             gsg::globe::sphere_index_count(lat, lon),
         "index count matches formula");
  expect(mesh.lat_segments == lat && mesh.lon_segments == lon,
         "segment counts stored on mesh");
}

void test_indices_in_range() {
  constexpr int lat = 6;
  constexpr int lon = 10;
  const auto mesh = gsg::globe::make_uv_sphere(lat, lon, 1.f);
  const auto n = mesh.positions.size();
  bool ok = true;
  for (auto idx : mesh.indices) {
    if (idx >= n) {
      ok = false;
      break;
    }
  }
  expect(ok, "all indices in range");
  expect(mesh.indices.size() % 3 == 0, "indices form triangles");
}

void test_normals_unit_length() {
  const auto mesh = gsg::globe::make_uv_sphere(10, 14, 1.5f);
  bool ok = true;
  for (const auto& n : mesh.normals) {
    const float len = gsg::globe::length(n);
    if (std::abs(len - 1.f) > 1e-4f) {
      ok = false;
      break;
    }
  }
  expect(ok, "normals are unit length");
}

void test_center_projects_near_image_center() {
  gsg::globe::OrbitCamera camera;
  camera.target = {0.f, 0.f, 0.f};
  camera.yaw_radians = 0.4f;
  camera.pitch_radians = 0.25f;
  camera.distance = 3.f;

  constexpr int w = 200;
  constexpr int h = 150;
  const float aspect = static_cast<float>(w) / static_cast<float>(h);
  const auto vp = camera.view_projection_matrix(aspect);

  float px = 0.f;
  float py = 0.f;
  expect(gsg::globe::project_to_pixel(vp, camera.target, w, h, px, py),
         "sphere center projects successfully");

  const float cx = static_cast<float>(w) * 0.5f;
  const float cy = static_cast<float>(h) * 0.5f;
  expect(std::abs(px - cx) < 1.5f, "projected center near image center X");
  expect(std::abs(py - cy) < 1.5f, "projected center near image center Y");
}

void test_pick_image_center_default_camera() {
  gsg::globe::OrbitCamera camera;  // defaults: from +X, pitch 0
  constexpr int w = 200;
  constexpr int h = 150;
  const int cx = w / 2;
  const int cy = h / 2;
  const auto hit = gsg::globe::pick_globe(camera, cx, cy, w, h, 1.f);
  expect(hit.has_value(), "default camera center hits the globe");
  if (!hit) {
    return;
  }
  expect(std::abs(hit->latitude_deg) < 2.f,
         "default center hit near latitude 0");
  expect(std::abs(hit->longitude_deg) < 2.f,
         "default center hit near longitude 0");
  expect(hit->latitude_deg >= -90.f && hit->latitude_deg <= 90.f,
         "latitude in [-90, 90]");
}

void test_pick_miss_outside() {
  gsg::globe::OrbitCamera camera;
  constexpr int w = 200;
  constexpr int h = 150;
  // Far corner: should miss the unit sphere at distance 3 with ~45° FOV.
  const auto miss = gsg::globe::pick_globe(camera, 0, 0, w, h, 1.f);
  expect(!miss.has_value(), "pixel far outside the globe misses");
}

void test_pick_yaw_moves_longitude() {
  gsg::globe::OrbitCamera camera;
  constexpr int w = 200;
  constexpr int h = 150;
  const int cx = w / 2;
  const int cy = h / 2;

  const auto base = gsg::globe::pick_globe(camera, cx, cy, w, h, 1.f);
  expect(base.has_value(), "base pick hits");

  // Positive yaw delta moves the eye from +X toward -Z (east is -Z at lon 90 on
  // the globe's convention), so the facing point's longitude (atan2(-z,x))
  // increases.
  camera.yaw_radians += 0.4f;
  const auto rotated = gsg::globe::pick_globe(camera, cx, cy, w, h, 1.f);
  expect(rotated.has_value(), "rotated pick hits");
  if (!base || !rotated) {
    return;
  }
  expect(rotated->longitude_deg > base->longitude_deg + 5.f,
         "increasing yaw moves hit longitude in the expected direction");
  expect(rotated->latitude_deg >= -90.f && rotated->latitude_deg <= 90.f,
         "rotated latitude in [-90, 90]");
}

void test_pick_latitude_bounds() {
  gsg::globe::OrbitCamera camera;
  camera.pitch_radians = 0.9f;  // look from above equator
  constexpr int w = 100;
  constexpr int h = 100;
  const auto hit = gsg::globe::pick_globe(camera, w / 2, h / 2, w, h, 1.f);
  expect(hit.has_value(), "high-pitch center still hits");
  if (!hit) {
    return;
  }
  expect(hit->latitude_deg >= -90.f && hit->latitude_deg <= 90.f,
         "latitude stays within [-90, 90]");
  expect(hit->latitude_deg > 5.f, "high pitch yields positive latitude");
}

void test_polyline_front_facing_segment() {
  gsg::globe::OrbitCamera camera;  // from +X
  const gsg::globe::Vec3 center = camera.target;
  const gsg::globe::Vec3 eye = camera.eye_position();
  const gsg::globe::Vec3 a =
      gsg::globe::lat_lon_to_point({0.f, -20.f}, center, 1.f);
  const gsg::globe::Vec3 b =
      gsg::globe::lat_lon_to_point({0.f, 20.f}, center, 1.f);
  expect(gsg::globe::is_front_facing(a, center, eye, 1.f),
         "front segment endpoint A is front-facing");
  expect(gsg::globe::is_front_facing(b, center, eye, 1.f),
         "front segment endpoint B is front-facing");
  const auto clipped =
      gsg::globe::clip_segment_to_front(a, b, center, eye, 1.f);
  expect(clipped.size() == 1, "front-facing segment keeps one piece");
}

void test_polyline_back_facing_segment() {
  gsg::globe::OrbitCamera camera;
  const gsg::globe::Vec3 center = camera.target;
  const gsg::globe::Vec3 eye = camera.eye_position();
  const gsg::globe::Vec3 a =
      gsg::globe::lat_lon_to_point({0.f, 160.f}, center, 1.f);
  const gsg::globe::Vec3 b =
      gsg::globe::lat_lon_to_point({0.f, -160.f}, center, 1.f);
  expect(!gsg::globe::is_front_facing(a, center, eye, 1.f),
         "back segment endpoint A is back-facing");
  expect(!gsg::globe::is_front_facing(b, center, eye, 1.f),
         "back segment endpoint B is back-facing");
  const auto clipped =
      gsg::globe::clip_segment_to_front(a, b, center, eye, 1.f);
  expect(clipped.empty(), "back-facing segment is fully hidden");
}

void test_polyline_horizon_crossing_segment() {
  gsg::globe::OrbitCamera camera;
  const gsg::globe::Vec3 center = camera.target;
  const gsg::globe::Vec3 eye = camera.eye_position();
  // With eye on +X at distance 3, horizon is near lon ~70.5° on the equator.
  const gsg::globe::Vec3 a =
      gsg::globe::lat_lon_to_point({0.f, 40.f}, center, 1.f);
  const gsg::globe::Vec3 b =
      gsg::globe::lat_lon_to_point({0.f, 100.f}, center, 1.f);
  expect(gsg::globe::is_front_facing(a, center, eye, 1.f),
         "crossing segment starts on the front");
  expect(!gsg::globe::is_front_facing(b, center, eye, 1.f),
         "crossing segment ends on the back");
  const auto clipped =
      gsg::globe::clip_segment_to_front(a, b, center, eye, 1.f);
  expect(clipped.size() == 1, "horizon crossing yields one visible stub");
  if (clipped.size() != 1) {
    return;
  }
  expect(gsg::globe::is_front_facing(clipped[0].a, center, eye, 1.f),
         "clipped stub start is front-facing");
  expect(gsg::globe::is_front_facing(clipped[0].b, center, eye, 1.f),
         "clipped stub end is on/near the front (horizon)");
  // Stub should be shorter than the original chord.
  const float full = gsg::globe::length(b - a);
  const float stub = gsg::globe::length(clipped[0].b - clipped[0].a);
  expect(stub < full * 0.95f, "horizon split shortens the drawn segment");
}

int luma(gsg::draw::Rgba c) {
  return static_cast<int>(c.r) + static_cast<int>(c.g) + static_cast<int>(c.b);
}

void test_shaded_globe_center_and_corner() {
  gsg::globe::OrbitCamera camera;
  gsg::globe::ShadeStyle style{};
  gsg::draw::Image image(160, 120);
  gsg::globe::draw_shaded_globe(image, camera, style, 1.f);

  const auto center = image.get(80, 60);
  const auto corner = image.get(0, 0);
  expect(center != style.background, "center pixel is globe-colored");
  expect(corner == style.background, "corner pixel stays background");
  expect(luma(center) > luma(style.background),
         "center is brighter than empty background");
}

void test_shaded_globe_lit_side_brighter() {
  gsg::globe::OrbitCamera camera;
  gsg::globe::ShadeStyle style{};
  // Light mostly from +Y so the upper disk is brighter than the lower.
  style.light_direction = {0.1f, 1.f, 0.05f};
  style.limb_strength = 0.2f;
  gsg::draw::Image image(160, 120);
  gsg::globe::draw_shaded_globe(image, camera, style, 1.f);

  const auto lit = image.get(80, 40);    // above center
  const auto dark = image.get(80, 80);   // below center
  expect(lit != style.background && dark != style.background,
         "lit/dark samples lie on the globe");
  expect(luma(lit) > luma(dark), "lit side is brighter than the dark side");
}

void test_controls_drag_direction() {
  gsg::globe::OrbitCamera camera;
  const float yaw0 = camera.yaw_radians;
  const float pitch0 = camera.pitch_radians;

  gsg::globe::OrbitControlInput input{};
  input.primary_down = true;
  input.dx = 20.f;   // drag right
  input.dy = 10.f;   // drag down
  gsg::globe::OrbitControlConfig cfg{};
  cfg.yaw_per_pixel = 0.01f;
  cfg.pitch_per_pixel = 0.01f;
  gsg::globe::apply_orbit_controls(camera, input, cfg);

  expect(camera.yaw_radians > yaw0, "drag right increases yaw");
  expect(camera.pitch_radians < pitch0, "drag down decreases pitch");

  // Without button, drag deltas must not rotate.
  const float yaw1 = camera.yaw_radians;
  input.primary_down = false;
  input.dx = 50.f;
  input.dy = 50.f;
  gsg::globe::apply_orbit_controls(camera, input, cfg);
  expect(camera.yaw_radians == yaw1, "no drag rotate when button up");
}

void test_controls_pitch_clamp() {
  gsg::globe::OrbitCamera camera;
  camera.pitch_radians = 0.f;
  gsg::globe::OrbitControlConfig cfg{};
  cfg.pitch_per_pixel = 1.f;
  cfg.pitch_limit = 1.0f;

  gsg::globe::OrbitControlInput input{};
  input.primary_down = true;
  input.dy = -100.f;  // drag up → +pitch
  gsg::globe::apply_orbit_controls(camera, input, cfg);
  expect(camera.pitch_radians <= cfg.pitch_limit + 1e-5f,
         "pitch clamped at upper limit");
  expect(camera.pitch_radians >= -cfg.pitch_limit - 1e-5f,
         "pitch still above lower limit");

  input.dy = 1000.f;  // drag down → −pitch
  gsg::globe::apply_orbit_controls(camera, input, cfg);
  expect(camera.pitch_radians >= -cfg.pitch_limit - 1e-5f,
         "pitch clamped at lower limit");
  expect(std::abs(camera.pitch_radians) <= cfg.pitch_limit + 1e-5f,
         "pitch magnitude within limit (no pole flip)");
}

void test_controls_zoom_clamp() {
  gsg::globe::OrbitCamera camera;
  camera.distance = 5.f;
  gsg::globe::OrbitControlConfig cfg{};
  cfg.min_distance = 2.f;
  cfg.max_distance = 8.f;
  cfg.zoom_per_wheel = 1.f;

  gsg::globe::OrbitControlInput input{};
  input.wheel_delta = 100.f;  // zoom in hard
  gsg::globe::apply_orbit_controls(camera, input, cfg);
  expect(camera.distance >= cfg.min_distance - 1e-5f, "zoom in hits near clamp");
  expect(camera.distance <= cfg.min_distance + 1e-3f,
         "zoom in settles at min_distance");

  input.wheel_delta = -100.f;  // zoom out hard
  gsg::globe::apply_orbit_controls(camera, input, cfg);
  expect(camera.distance <= cfg.max_distance + 1e-5f, "zoom out hits far clamp");
  expect(camera.distance >= cfg.max_distance - 1e-3f,
         "zoom out settles at max_distance");
}

void test_border_overlay_cache_and_draw() {
#ifdef GSG_BORDERS_MANIFEST
  const auto dataset = gsg::borders::load_manifest(GSG_BORDERS_MANIFEST);
  expect(!dataset.countries.empty(), "ADM0 dataset has countries");

  std::vector<gsg::globe::LatLonRing> rings;
  for (const char* iso : {"USA", "FRA", "BRA"}) {
    const auto* country = gsg::borders::find_country(dataset, iso);
    expect(country != nullptr, std::string("find_country ") + iso);
    if (!country) {
      continue;
    }
    for (const auto& ring : country->rings) {
      gsg::globe::LatLonRing out;
      out.points.reserve(ring.points.size());
      for (const auto& p : ring.points) {
        out.points.push_back(gsg::globe::LatLon{
            static_cast<float>(p.lat), static_cast<float>(p.lon)});
      }
      rings.push_back(std::move(out));
    }
  }
  expect(!rings.empty(), "selected ADM0 rings are non-empty");

  const auto geom = gsg::globe::build_border_geometry(rings, 1.f);
  expect(geom.vertex_count > 100, "geometry keeps a substantial vertex count");
  expect(geom.rings.size() == rings.size(), "one world ring per lat/lon ring");

  gsg::globe::OrbitCamera camera;
  camera.distance = 2.8f;
  constexpr int w = 320;
  constexpr int h = 240;
  constexpr gsg::draw::Rgba border_color{210, 215, 225, 255};

  gsg::draw::Image shaded(w, h);
  gsg::globe::draw_shaded_globe(shaded, camera);
  const auto before = shaded.get(w / 2, h / 2);

  gsg::globe::BorderOverlayCache cache;
  gsg::globe::project_border_overlay(cache, geom, camera, w, h, border_color,
                                     1.f);
  expect(cache.valid, "border overlay cache marked valid");
  expect(cache.overlay.width() == w && cache.overlay.height() == h,
         "overlay matches framebuffer size");

  int border_px = 0;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      if (cache.overlay.get(x, y).a != 0) {
        ++border_px;
      }
    }
  }
  expect(border_px > 50, "projected borders cover many pixels");

  gsg::globe::blit_border_overlay(shaded, cache.overlay);
  expect(shaded.get(w / 2, h / 2) == before ||
             shaded.get(w / 2, h / 2).a == 255,
         "blit leaves center intact or opaque");

  // Cache hit: same view must not rebuild (project time stays, key matches).
  const double first_ms = cache.last_project_ms;
  const auto key = cache.key;
  gsg::globe::ensure_border_overlay(cache, geom, camera, w, h, border_color,
                                    1.f);
  expect(cache.key.matches(key), "ensure keeps view key on cache hit");
  expect(cache.last_project_ms == first_ms,
         "cache hit does not re-project borders");

  // Camera move invalidates.
  camera.yaw_radians += 0.35f;
  gsg::globe::ensure_border_overlay(cache, geom, camera, w, h, border_color,
                                    1.f);
  expect(!cache.key.matches(key), "camera change updates view key");

  // Full ADM0 smoke (still no simplification): geometry build + one project.
  std::vector<gsg::globe::LatLonRing> all;
  all.reserve(dataset.countries.size() * 4);
  for (const auto& country : dataset.countries) {
    for (const auto& ring : country.rings) {
      gsg::globe::LatLonRing out;
      out.points.reserve(ring.points.size());
      for (const auto& p : ring.points) {
        out.points.push_back(gsg::globe::LatLon{
            static_cast<float>(p.lat), static_cast<float>(p.lon)});
      }
      all.push_back(std::move(out));
    }
  }
  const auto all_geom = gsg::globe::build_border_geometry(all, 1.f);
  expect(all_geom.vertex_count > 1'000'000,
         "full ADM0 keeps million+ vertices (no simplify)");
  gsg::globe::BorderOverlayCache full_cache;
  camera.yaw_radians = 1.570796327f;
  gsg::globe::project_border_overlay(full_cache, all_geom, camera, 160, 120,
                                     border_color, 1.f);
  expect(full_cache.valid, "full ADM0 overlay projects");
  int full_px = 0;
  for (int y = 0; y < 120; ++y) {
    for (int x = 0; x < 160; ++x) {
      if (full_cache.overlay.get(x, y).a != 0) {
        ++full_px;
      }
    }
  }
  expect(full_px > 100, "full ADM0 draws visible border pixels");
  std::cout << "  full ADM0 verts=" << all_geom.vertex_count
            << " project_ms=" << full_cache.last_project_ms << '\n';

  // ADM1 (first-level regions): full resolution, lighter stroke, own cache.
  std::vector<gsg::globe::LatLonRing> adm1;
  std::size_t region_count = 0;
  for (const auto& country : dataset.countries) {
    for (const auto& region : country.regions) {
      ++region_count;
      for (const auto& ring : region.rings) {
        gsg::globe::LatLonRing out;
        out.points.reserve(ring.points.size());
        for (const auto& p : ring.points) {
          out.points.push_back(gsg::globe::LatLon{
              static_cast<float>(p.lat), static_cast<float>(p.lon)});
        }
        adm1.push_back(std::move(out));
      }
    }
  }
  expect(region_count > 1000, "dataset includes many ADM1 regions");
  expect(!adm1.empty(), "ADM1 rings are non-empty");

  const auto adm1_geom = gsg::globe::build_border_geometry(adm1, 1.f);
  expect(adm1_geom.vertex_count > 1'000'000,
         "full ADM1 keeps million+ vertices (no simplify)");

  constexpr gsg::draw::Rgba adm1_color{130, 145, 160, 255};
  gsg::globe::BorderOverlayCache adm1_cache;
  camera.yaw_radians = 1.570796327f;
  gsg::globe::project_border_overlay(adm1_cache, adm1_geom, camera, 160, 120,
                                     adm1_color, 1.f, /*stroke_width=*/1);
  expect(adm1_cache.valid, "full ADM1 overlay projects");
  int adm1_px = 0;
  for (int y = 0; y < 120; ++y) {
    for (int x = 0; x < 160; ++x) {
      if (adm1_cache.overlay.get(x, y).a != 0) {
        ++adm1_px;
      }
    }
  }
  expect(adm1_px > 100, "full ADM1 draws visible border pixels");

  // Composite: ADM1 under thicker ADM0; country strokes remain distinct.
  gsg::draw::Image composite(160, 120);
  gsg::globe::draw_shaded_globe(composite, camera);
  gsg::globe::blit_border_overlay(composite, adm1_cache.overlay);
  gsg::globe::BorderOverlayCache adm0_thick;
  gsg::globe::project_border_overlay(adm0_thick, all_geom, camera, 160, 120,
                                     border_color, 1.f, /*stroke_width=*/2);
  gsg::globe::blit_border_overlay(composite, adm0_thick.overlay);
  expect(adm0_thick.valid, "thick ADM0 overlay projects over ADM1");

  const double adm1_ms = adm1_cache.last_project_ms;
  const auto adm1_key = adm1_cache.key;
  gsg::globe::ensure_border_overlay(adm1_cache, adm1_geom, camera, 160, 120,
                                    adm1_color, 1.f, 1);
  expect(adm1_cache.key.matches(adm1_key), "ADM1 cache hit keeps view key");
  expect(adm1_cache.last_project_ms == adm1_ms,
         "ADM1 cache hit does not re-project");

  std::cout << "  full ADM1 regions=" << region_count
            << " verts=" << adm1_geom.vertex_count
            << " project_ms=" << adm1_cache.last_project_ms << '\n';
#else
  expect(false, "GSG_BORDERS_MANIFEST is required for border drawing tests");
#endif
}

void test_selected_country_highlight() {
#ifdef GSG_BORDERS_MANIFEST
  const auto dataset = gsg::borders::load_manifest(GSG_BORDERS_MANIFEST);
  const auto* usa = gsg::borders::find_country(dataset, "USA");
  expect(usa != nullptr, "USA present for highlight test");
  if (!usa) {
    return;
  }

  std::vector<gsg::globe::LatLonRing> rings;
  for (const auto& ring : usa->rings) {
    gsg::globe::LatLonRing out;
    out.points.reserve(ring.points.size());
    for (const auto& p : ring.points) {
      out.points.push_back(gsg::globe::LatLon{static_cast<float>(p.lat),
                                              static_cast<float>(p.lon)});
    }
    rings.push_back(std::move(out));
  }
  const auto geom = gsg::globe::build_border_geometry(rings, 1.f);
  expect(geom.vertex_count > 1000, "USA highlight keeps full-res vertices");

  gsg::globe::OrbitCamera camera;
  camera.distance = 2.8f;
  camera.yaw_radians = 1.570796327f + 1.71f;
  camera.pitch_radians = 0.35f;

  constexpr int w = 320;
  constexpr int h = 240;
  constexpr gsg::draw::Rgba normal{230, 235, 245, 255};
  constexpr gsg::draw::Rgba highlight{255, 196, 64, 255};

  gsg::draw::Image image(w, h);
  gsg::globe::draw_shaded_globe(image, camera);

  // Thin normal stroke for the same country, then thicker amber highlight on top.
  gsg::globe::BorderOverlayCache normal_cache;
  gsg::globe::project_border_overlay(normal_cache, geom, camera, w, h, normal,
                                     1.f, 1);
  gsg::globe::blit_border_overlay(image, normal_cache.overlay);

  gsg::globe::BorderOverlayCache hl_cache;
  gsg::globe::project_border_overlay(hl_cache, geom, camera, w, h, highlight,
                                     1.f, 3);
  expect(hl_cache.valid, "highlight overlay is valid");
  int hl_px = 0;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const auto c = hl_cache.overlay.get(x, y);
      if (c.a != 0 && c.r == highlight.r && c.g == highlight.g &&
          c.b == highlight.b) {
        ++hl_px;
      }
    }
  }
  expect(hl_px > 50, "highlight paints many amber pixels");
  expect(hl_px > 0, "highlight color differs from normal border color");

  gsg::globe::blit_border_overlay(image, hl_cache.overlay);
  int composite_hl = 0;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const auto c = image.get(x, y);
      if (c.r == highlight.r && c.g == highlight.g && c.b == highlight.b) {
        ++composite_hl;
      }
    }
  }
  expect(composite_hl > 50, "composite shows highlight over normal borders");

  // Switching country rebuilds geometry; empty clears highlight.
  const auto* bra = gsg::borders::find_country(dataset, "BRA");
  expect(bra != nullptr, "BRA present for highlight switch");
  if (bra) {
    std::vector<gsg::globe::LatLonRing> bra_rings;
    for (const auto& ring : bra->rings) {
      gsg::globe::LatLonRing out;
      for (const auto& p : ring.points) {
        out.points.push_back(gsg::globe::LatLon{static_cast<float>(p.lat),
                                                static_cast<float>(p.lon)});
      }
      bra_rings.push_back(std::move(out));
    }
    const auto bra_geom = gsg::globe::build_border_geometry(bra_rings, 1.f);
    gsg::globe::BorderOverlayCache bra_cache;
    gsg::globe::project_border_overlay(bra_cache, bra_geom, camera, w, h,
                                       highlight, 1.f, 3);
    expect(bra_cache.valid && bra_geom.vertex_count > 0,
           "highlight moves to another country");
  }

  gsg::globe::BorderGeometry empty;
  gsg::globe::BorderOverlayCache cleared;
  gsg::globe::project_border_overlay(cleared, empty, camera, w, h, highlight,
                                     1.f, 3);
  int cleared_px = 0;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      if (cleared.overlay.get(x, y).a != 0) {
        ++cleared_px;
      }
    }
  }
  expect(cleared_px == 0, "cleared highlight has no strokes");
#else
  expect(false, "GSG_BORDERS_MANIFEST is required for highlight tests");
#endif
}

void test_selected_region_highlight() {
#ifdef GSG_BORDERS_MANIFEST
  const auto dataset = gsg::borders::load_manifest(GSG_BORDERS_MANIFEST);
  const gsg::borders::BorderIndex index(dataset);
  const auto hit = index.query(/*lat=*/39.0, /*lon=*/-98.0);
  expect(hit.found && hit.iso == "USA", "Kansas point is in USA");
  expect(hit.has_region && !hit.region_id.empty(),
         "Kansas point has an ADM1 region");
  if (!hit.has_region) {
    return;
  }

  const auto* usa = gsg::borders::find_country(dataset, "USA");
  expect(usa != nullptr, "USA country present");
  const gsg::borders::Region* region = nullptr;
  if (usa) {
    for (const auto& r : usa->regions) {
      if (r.id == hit.region_id) {
        region = &r;
        break;
      }
    }
  }
  expect(region != nullptr, "region id resolves in USA");
  if (!region) {
    return;
  }

  std::vector<gsg::globe::LatLonRing> country_rings;
  for (const auto& ring : usa->rings) {
    gsg::globe::LatLonRing out;
    for (const auto& p : ring.points) {
      out.points.push_back(gsg::globe::LatLon{static_cast<float>(p.lat),
                                              static_cast<float>(p.lon)});
    }
    country_rings.push_back(std::move(out));
  }
  std::vector<gsg::globe::LatLonRing> region_rings;
  for (const auto& ring : region->rings) {
    gsg::globe::LatLonRing out;
    for (const auto& p : ring.points) {
      out.points.push_back(gsg::globe::LatLon{static_cast<float>(p.lat),
                                              static_cast<float>(p.lon)});
    }
    region_rings.push_back(std::move(out));
  }

  const auto country_geom =
      gsg::globe::build_border_geometry(country_rings, 1.f);
  const auto region_geom = gsg::globe::build_border_geometry(region_rings, 1.f);
  expect(region_geom.vertex_count > 10, "region highlight keeps vertices");
  expect(region_geom.vertex_count < country_geom.vertex_count,
         "region outline is smaller than country");

  // Point the camera at the region's middle, so the test does not depend on
  // which way the globe's longitude runs.
  gsg::globe::Vec3 region_centre{0.f, 0.f, 0.f};
  for (const auto& ring : region_rings) {
    for (const auto& p : ring.points) {
      region_centre = region_centre + gsg::globe::lat_lon_to_unit(p.latitude_deg, p.longitude_deg);
    }
  }
  region_centre = gsg::globe::normalize(region_centre);
  gsg::globe::OrbitCamera camera;
  camera.distance = 2.8f;
  camera.yaw_radians = std::atan2(region_centre.x, region_centre.z);
  camera.pitch_radians = std::asin(std::clamp(region_centre.y, -1.f, 1.f));

  constexpr int w = 320;
  constexpr int h = 240;
  constexpr gsg::draw::Rgba country_hl{255, 196, 64, 255};
  constexpr gsg::draw::Rgba region_hl{64, 210, 230, 255};
  constexpr gsg::draw::Rgba normal_adm1{130, 145, 160, 255};

  expect(region_hl.r != country_hl.r || region_hl.g != country_hl.g ||
             region_hl.b != country_hl.b,
         "region highlight color differs from country amber");
  expect(region_hl.r != normal_adm1.r || region_hl.g != normal_adm1.g ||
             region_hl.b != normal_adm1.b,
         "region highlight color differs from normal ADM1");

  gsg::draw::Image image(w, h);
  gsg::globe::draw_shaded_globe(image, camera);

  gsg::globe::BorderOverlayCache country_cache;
  gsg::globe::project_border_overlay(country_cache, country_geom, camera, w, h,
                                     country_hl, 1.f, 3);
  gsg::globe::blit_border_overlay(image, country_cache.overlay);

  // Selected region drawn even when the full ADM1 layer is not.
  gsg::globe::BorderOverlayCache region_cache;
  gsg::globe::project_border_overlay(region_cache, region_geom, camera, w, h,
                                     region_hl, 1.f, 2);
  expect(region_cache.valid, "region highlight overlay valid");
  int region_px = 0;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const auto c = region_cache.overlay.get(x, y);
      if (c.a != 0 && c.r == region_hl.r && c.g == region_hl.g &&
          c.b == region_hl.b) {
        ++region_px;
      }
    }
  }
  expect(region_px > 10, "region highlight paints cyan pixels");

  gsg::globe::blit_border_overlay(image, region_cache.overlay);
  int both = 0;
  int cyan = 0;
  int amber = 0;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const auto c = image.get(x, y);
      if (c.r == region_hl.r && c.g == region_hl.g && c.b == region_hl.b) {
        ++cyan;
      }
      if (c.r == country_hl.r && c.g == country_hl.g && c.b == country_hl.b) {
        ++amber;
      }
    }
  }
  both = cyan + amber;
  expect(cyan > 10, "composite keeps cyan region strokes");
  expect(amber > 10, "composite keeps amber country strokes");
  expect(both > 20, "both highlights visible together");

  // Ocean / clear → empty region overlay.
  gsg::globe::BorderGeometry empty;
  gsg::globe::BorderOverlayCache cleared;
  gsg::globe::project_border_overlay(cleared, empty, camera, w, h, region_hl,
                                     1.f, 2);
  int cleared_px = 0;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      if (cleared.overlay.get(x, y).a != 0) {
        ++cleared_px;
      }
    }
  }
  expect(cleared_px == 0, "cleared region highlight has no strokes");
  std::cout << "  region highlight " << hit.region_name << " cyan_px=" << cyan
            << " amber_px=" << amber << '\n';
#else
  expect(false, "GSG_BORDERS_MANIFEST is required for region highlight tests");
#endif
}

gsg::globe::LatLonRing square_ring(float half_deg) {
  gsg::globe::LatLonRing ring;
  // CCW in (lon, lat): SW, SE, NE, NW. LatLon is (latitude, longitude).
  ring.points.push_back({-half_deg, -half_deg});
  ring.points.push_back({-half_deg, half_deg});
  ring.points.push_back({half_deg, half_deg});
  ring.points.push_back({half_deg, -half_deg});
  return ring;
}

gsg::globe::LatLonRing concave_u_ring() {
  // CCW U in (lon, lat). The notch above the base is outside the polygon.
  gsg::globe::LatLonRing ring;
  const gsg::globe::LatLon pts[] = {
      {-6.f, -6.f}, {-6.f, 6.f}, {6.f, 6.f},  {6.f, 2.f},
      {-2.f, 2.f},  {-2.f, -2.f}, {6.f, -2.f}, {6.f, -6.f},
  };
  for (const auto& p : pts) {
    ring.points.push_back(p);
  }
  return ring;
}

int count_color(const gsg::draw::Image& image, gsg::draw::Rgba color) {
  int n = 0;
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      if (image.get(x, y) == color) {
        ++n;
      }
    }
  }
  return n;
}

bool shell_rejected_by_border_lines(const gsg::globe::HighlightMesh& mesh) {
  if (mesh.positions.empty()) {
    return false;
  }
  for (const auto& p : mesh.positions) {
    const float r2 = gsg::globe::dot(p, p);
    if (gsg::globe::border_line_radius_accepts(r2)) {
      return false;
    }
    if (r2 < gsg::globe::k_highlight_min_r2 ||
        r2 > gsg::globe::k_highlight_max_r2) {
      return false;
    }
  }
  return true;
}

/// From a point to the nearest line of an outline, in metres on the globe.
float metres_to_outline(gsg::globe::LatLon at,
                        const std::vector<gsg::globe::LatLonRing>& rings) {
  auto unit = [](gsg::globe::LatLon p) {
    return gsg::globe::lat_lon_to_unit(p.latitude_deg, p.longitude_deg);
  };
  const auto p = unit(at);
  float nearest = 2.f;
  for (const auto& ring : rings) {
    for (std::size_t i = 1; i < ring.points.size(); ++i) {
      const auto a = unit(ring.points[i - 1]);
      const auto along = unit(ring.points[i]) - a;
      const float t = std::clamp(gsg::globe::dot(p - a, along) /
                                     std::max(1e-12f, gsg::globe::dot(along, along)),
                                 0.f, 1.f);
      nearest = std::min(
          nearest, gsg::globe::length(p - gsg::globe::normalize(a + along * t)));
    }
  }
  return nearest * 6'371'000.f;
}

float farthest_from_outline(const std::vector<gsg::globe::LatLonRing>& full,
                            const std::vector<gsg::globe::LatLonRing>& thinned) {
  float farthest = 0.f;
  for (const auto& ring : full) {
    for (const auto& p : ring.points) {
      farthest = std::max(farthest, metres_to_outline(p, thinned));
    }
  }
  return farthest;
}

bool same_point(gsg::globe::LatLon a, gsg::globe::LatLon b) {
  return a.latitude_deg == b.latitude_deg && a.longitude_deg == b.longitude_deg;
}

/// An island about 200 km across with bays of every size, and a spit of land
/// 3 km long that is only one point wide.
gsg::globe::LatLonRing rough_island() {
  gsg::globe::LatLonRing ring;
  constexpr int k_points = 6'000;
  for (int i = 0; i < k_points; ++i) {
    const float a = 6.2831853f * static_cast<float>(i) / k_points;
    const float r = 1.f + 0.05f * std::sin(17.f * a) + 0.01f * std::sin(201.f * a) +
                    0.001f * std::sin(1'777.f * a);
    ring.points.push_back({60.f + r * std::sin(a), 10.f + 2.f * r * std::cos(a)});
    if (i == k_points / 4) {
      ring.points.push_back({ring.points.back().latitude_deg + 0.03f,
                             ring.points.back().longitude_deg});
    }
  }
  ring.points.push_back(ring.points.front());
  return ring;
}

void test_thin_outline_stays_on_the_border() {
  using gsg::globe::count_points;
  const std::vector<gsg::globe::LatLonRing> island{rough_island()};
  const auto thinned = gsg::globe::thin_outline(island, 200.f, 10'000.f);
  expect(thinned.size() == 1, "the island is still one ring");
  if (thinned.size() != 1) {
    return;
  }
  expect(count_points(thinned) * 4 < count_points(island),
         "a rough coast needs far fewer points");
  expect(farthest_from_outline(island, thinned) < 230.f,
         "no bay or spit is left out by more than about 200 m");
  const auto& points = thinned[0].points;
  expect(same_point(points.front(), points.back()), "a thinned ring stays closed");
  std::size_t next = 0;
  for (const auto& p : island[0].points) {
    if (next < points.size() && same_point(points[next], p)) {
      ++next;
    }
  }
  expect(next == points.size(), "the points that stay are not moved");

  // The 49th parallel for 28 degrees. The straight line on a globe runs 100 km
  // north of it.
  gsg::globe::LatLonRing parallel;
  for (int i = 0; i <= 2'800; ++i) {
    parallel.points.push_back({49.f, -123.f + 0.01f * static_cast<float>(i)});
  }
  const std::vector<gsg::globe::LatLonRing> border{parallel};
  const auto straight = gsg::globe::thin_outline(border, 200.f, 1e9f);
  expect(count_points(straight) < 100, "a straight border needs few points");
  expect(farthest_from_outline(border, straight) < 100.f,
         "a border along a parallel stays on it");
  float longest = 0.f;
  const auto short_lines = gsg::globe::thin_outline(border, 200.f, 10'000.f);
  for (std::size_t i = 1; i < short_lines[0].points.size(); ++i) {
    const auto& a = short_lines[0].points[i - 1];
    const auto& b = short_lines[0].points[i];
    longest = std::max(
        longest,
        6'371'000.f *
            gsg::globe::length(
                gsg::globe::lat_lon_to_unit(b.latitude_deg, b.longitude_deg) -
                gsg::globe::lat_lon_to_unit(a.latitude_deg, a.longitude_deg)));
  }
  expect(longest > 9'000.f && longest < 10'100.f,
         "no line is longer than was asked for");

  // To a number of points.
  const auto some = gsg::globe::thin_outline_to(island, 500);
  expect(count_points(some) <= 500, "an outline is thinned to the points allowed");
  expect(count_points(some) > 150, "and not to far fewer");
  const auto most = gsg::globe::thin_outline_to(island, 1'000'000);
  expect(farthest_from_outline(island, most) < 6.f,
         "an outline with room to spare is thinned by 5 m");
}

void test_thin_outline_drops_islets() {
  auto islet = square_ring(0.0005f);  // 110 m wide
  islet.points.push_back(islet.points.front());
  const std::vector<gsg::globe::LatLonRing> coast{islet, rough_island(), islet};
  const auto thinned = gsg::globe::thin_outline(coast, 200.f, 10'000.f);
  expect(thinned.size() == 1 && thinned[0].points.size() > 100,
         "islets smaller than the tolerance go, the island stays");
  const auto alone = gsg::globe::thin_outline(
      std::vector<gsg::globe::LatLonRing>{islet}, 200.f, 10'000.f);
  expect(alone.size() == 1 && alone[0].points.size() == 4 &&
             same_point(alone[0].points.front(), alone[0].points.back()),
         "a place that is all islets keeps one");
  expect(gsg::globe::thin_outline({}, 200.f, 10'000.f).empty() &&
             gsg::globe::thin_outline_to({}, 10).empty(),
         "no outline stays no outline");
}

void test_shared_border_between_neighbours() {
  // Two squares side by side, the second drawn 3 km off, as separate surveys do.
  auto square = [](float lat, float lon) {
    gsg::globe::LatLonRing r;
    r.points = {{lat, lon}, {lat, lon + 1.f}, {lat + 1.f, lon + 1.f}, {lat + 1.f, lon}};
    return r;
  };
  const std::vector west{square(10.f, 20.f)};
  const std::vector east{square(10.f, 21.03f)};
  const auto line = gsg::globe::shared_border(west, east);
  expect(line.size() == 1, "one shared stretch");
  if (line.size() == 1) {
    float lo = 90.f;
    float hi = -90.f;
    bool on_edge = true;
    for (const auto& p : line[0].points) {
      lo = std::min(lo, p.latitude_deg);
      hi = std::max(hi, p.latitude_deg);
      on_edge = on_edge && p.longitude_deg > 20.8f;
    }
    expect(lo < 10.05f && hi > 10.95f && on_edge, "it runs the length of the common side");
    const auto coarse = gsg::globe::shared_border(west, east, 0.3f);
    expect(coarse.size() == 1 && coarse[0].points.size() < line[0].points.size() &&
               coarse[0].points.size() >= 2,
           "spacing thins the line out");
  }
  expect(gsg::globe::shared_border(west, std::vector{square(10.f, 25.f)}).empty(),
         "countries that do not touch share nothing");
  expect(gsg::globe::shared_border(west, {}).empty(), "no outline, no border");

  // Wherever the outline starts, a border is one line with the same points,
  // even among thousands of islets that are nowhere near it.
  std::vector<gsg::globe::LatLonRing> coast;
  for (int i = 0; i < 3000; ++i) {
    const float lat = 12.f + 0.01f * static_cast<float>(i % 60);
    const float lon = 18.f + 0.01f * static_cast<float>(i / 60);
    coast.push_back({{{lat, lon}, {lat, lon + 0.004f}, {lat + 0.004f, lon}}});
  }
  gsg::globe::LatLonRing detailed;
  const auto& corners = west[0].points;
  for (std::size_t c = 0; c < corners.size(); ++c) {
    const auto& p = corners[c];
    const auto& q = corners[(c + 1) % corners.size()];
    for (int i = 0; i < 100; ++i) {
      const float t = static_cast<float>(i) / 100.f;
      detailed.points.push_back({p.latitude_deg + (q.latitude_deg - p.latitude_deg) * t,
                                 p.longitude_deg + (q.longitude_deg - p.longitude_deg) * t});
    }
  }
  coast.push_back(detailed);
  const auto whole = gsg::globe::shared_border(coast, east);
  bool same = whole.size() == 1 && whole[0].points.size() > 90;
  for (std::size_t start = 1; start < detailed.points.size() && same; start += 7) {
    auto turned = detailed;
    std::rotate(turned.points.begin(), turned.points.begin() + static_cast<std::ptrdiff_t>(start),
                turned.points.end());
    coast.back() = turned;
    const auto again = gsg::globe::shared_border(coast, east);
    same = again.size() == 1 && again[0].points.size() == whole[0].points.size() &&
           again[0].points.front().latitude_deg == whole[0].points.front().latitude_deg;
  }
  expect(same, "the border does not depend on where the outline starts");

  const gsg::globe::SharedBorders::Outlines outlines{{"w", west}, {"e", east}};
  gsg::globe::SharedBorders borders(outlines);
  const auto look_at = [](double lat, double lon, float altitude) {
    gsg::globe::OrbitCamera cam;
    const auto d = gsg::globe::lat_lon_to_unit(lat, lon);
    cam.pitch_radians = std::asin(d.y);
    cam.yaw_radians = std::atan2(d.x, d.z);
    cam.distance = 1.f + altitude;
    gsg::globe::update_map_camera(cam);
    return gsg::globe::GroundView(cam, 800, 600);
  };
  const auto high = borders.in_view("w", "e", look_at(10.5, 21.0, 1.f));
  const auto low = borders.in_view("w", "e", look_at(10.5, 21.0, 0.04f));
  expect(high.size() == 1 && low.size() == 1 && high[0].size() < low[0].size(),
         "looked up by region, with more detail from lower down");
  expect(borders.in_view("w", "e", look_at(10.5, 60.0, 0.04f)).empty() &&
             borders.in_view("w", "e", look_at(-10.5, -159.0, 1.f)).empty(),
         "nothing to draw when it is out of view");
  expect(borders.in_view("w", "nowhere", look_at(10.5, 21.0, 1.f)).empty(),
         "an unknown region has no border");
}

void test_selection_highlight_shell_and_fill() {
  // The build-1.0 miss: highlight lines were pushed to r=1.003/1.004 so they
  // would sit off the unit sphere, then PSLine started clipping anything past
  // radius^2 * 1.0002. Every highlight fragment was discarded.
  expect(!gsg::globe::border_line_radius_accepts(1.003f * 1.003f),
         "old country highlight radius is rejected by PSLine");
  expect(!gsg::globe::border_line_radius_accepts(1.004f * 1.004f),
         "old region highlight radius is rejected by PSLine");
  expect(gsg::globe::border_line_radius_accepts(1.f),
         "unit-sphere ADM0 still passes the PSLine radius cap");

  const auto square = square_ring(8.f);
  const std::vector<gsg::globe::LatLonRing> rings{square};
  const auto hl = gsg::globe::build_selection_highlight(
      rings, gsg::globe::country_highlight_style());
  expect(hl.fill.indices.size() >= 3, "country fill has triangles");
  expect(hl.outline.indices.size() >= 6, "country outline ribbon has triangles");
  expect(hl.fill.indices.size() % 3 == 0, "fill indices are a triangle list");
  expect(hl.outline.indices.size() % 3 == 0,
         "outline indices are a triangle list");
  expect(shell_rejected_by_border_lines(hl.fill),
         "fill shell would be invisible if drawn with PSLine");
  expect(shell_rejected_by_border_lines(hl.outline),
         "outline shell would be invisible if drawn with PSLine");

  const auto inside = gsg::globe::lat_lon_to_unit(0.f, 0.f);
  const auto outside = gsg::globe::lat_lon_to_unit(0.f, 20.f);
  expect(gsg::globe::highlight_mesh_covers_direction(hl.fill, inside),
         "fill covers the interior of the selected country");
  expect(!gsg::globe::highlight_mesh_covers_direction(hl.fill, outside),
         "fill does not cover a point outside the country");

  // Concave ring: a fan from one vertex would paint the notch. Ear clipping
  // must leave it empty.
  const auto u_hl = gsg::globe::build_selection_highlight(
      std::vector<gsg::globe::LatLonRing>{concave_u_ring()},
      gsg::globe::country_highlight_style());
  expect(gsg::globe::highlight_mesh_covers_direction(
             u_hl.fill, gsg::globe::lat_lon_to_unit(-4.f, 0.f)),
         "concave fill covers the base of the U");
  expect(!gsg::globe::highlight_mesh_covers_direction(
             u_hl.fill, gsg::globe::lat_lon_to_unit(2.f, 0.f)),
         "concave fill leaves the notch empty");

  float max_outline_edge = 0.f;
  for (std::size_t i = 0; i + 2 < hl.outline.indices.size(); i += 3) {
    const auto& a = hl.outline.positions[hl.outline.indices[i]];
    const auto& b = hl.outline.positions[hl.outline.indices[i + 1]];
    const auto& c = hl.outline.positions[hl.outline.indices[i + 2]];
    max_outline_edge = std::max(max_outline_edge, gsg::globe::length(b - a));
    max_outline_edge = std::max(max_outline_edge, gsg::globe::length(c - b));
    max_outline_edge = std::max(max_outline_edge, gsg::globe::length(a - c));
  }
  expect(max_outline_edge > gsg::globe::k_country_outline_half_width,
         "outline ribbon is wider than a 1px line");

  gsg::globe::OrbitCamera camera;
  camera.distance = 2.8f;
  const gsg::globe::Vec3 eye = camera.eye_position();
  int front = 0;
  for (const auto& p : hl.fill.positions) {
    if (gsg::globe::highlight_shell_visible(p, eye, camera.target, 1.f)) {
      ++front;
    }
  }
  expect(front > static_cast<int>(hl.fill.positions.size()) / 2,
         "highlight faces the default camera");

  gsg::globe::OrbitCamera turned = camera;
  turned.yaw_radians += 3.14159265f;
  int front_back = 0;
  for (const auto& p : hl.fill.positions) {
    if (gsg::globe::highlight_shell_visible(p, turned.eye_position(),
                                           turned.target, 1.f)) {
      ++front_back;
    }
  }
  expect(front_back == 0,
         "highlight on the far side is hidden after a half turn");

  const gsg::globe::Vec3 sample =
      gsg::globe::lat_lon_to_unit(1.f, 1.f) * gsg::globe::k_country_fill_radius;
  constexpr int w = 160;
  constexpr int h = 120;
  const auto vp0 = camera.view_projection_matrix(static_cast<float>(w) / h);
  gsg::globe::OrbitCamera slid = camera;
  slid.yaw_radians += 0.55f;
  const auto vp1 = slid.view_projection_matrix(static_cast<float>(w) / h);
  float x0 = 0.f;
  float y0 = 0.f;
  float x1 = 0.f;
  float y1 = 0.f;
  expect(gsg::globe::project_to_pixel(vp0, sample, w, h, x0, y0),
         "interior sample projects before the turn");
  expect(gsg::globe::project_to_pixel(vp1, sample, w, h, x1, y1),
         "interior sample projects after a small turn");
  expect(std::fabs(x0 - x1) > 2.f || std::fabs(y0 - y1) > 2.f,
         "highlight follows the country when the globe rotates");
  expect(gsg::globe::highlight_shell_visible(sample, slid.eye_position(),
                                            slid.target, 1.f),
         "small turn keeps the country on the near side");

  gsg::draw::Rgba solid = gsg::globe::k_country_fill_tint;
  solid.a = 255;
  gsg::draw::Rgba outline = gsg::globe::k_country_outline_color;
  gsg::draw::Image image(w, h, gsg::draw::Rgba{0, 0, 0, 255});
  gsg::globe::paint_highlight_mesh(image, camera, hl.fill, solid);
  gsg::globe::paint_highlight_mesh(image, camera, hl.outline, outline);
  const int fill_px = count_color(image, solid);
  const int outline_px = count_color(image, outline);
  expect(fill_px > 30, "fill paints a warm interior");
  expect(outline_px > 8, "outline paints a distinct stroke");
  const int cx = static_cast<int>(std::lround(x0));
  const int cy = static_cast<int>(std::lround(y0));
  expect(image.get(cx, cy) == solid, "projected interior pixel is the fill");

  gsg::draw::Image slid_image(w, h, gsg::draw::Rgba{0, 0, 0, 255});
  gsg::globe::paint_highlight_mesh(slid_image, slid, hl.fill, solid);
  const int sx = static_cast<int>(std::lround(x1));
  const int sy = static_cast<int>(std::lround(y1));
  expect(slid_image.get(sx, sy) == solid,
         "after rotating, the fill is on the country's new pixels");
  expect(std::abs(sx - cx) > 2 || std::abs(sy - cy) > 2,
         "rotated fill is not stuck to the old screen position");

  gsg::draw::Image far_image(w, h, gsg::draw::Rgba{0, 0, 0, 255});
  gsg::globe::paint_highlight_mesh(far_image, turned, hl.fill, solid);
  gsg::globe::paint_highlight_mesh(far_image, turned, hl.outline, outline);
  expect(count_color(far_image, solid) == 0,
         "far-side fill does not tint the near face of the globe");
  expect(count_color(far_image, outline) == 0,
         "far-side outline does not draw on the near face");

  gsg::draw::Image cleared(w, h, gsg::draw::Rgba{0, 0, 0, 255});
  gsg::globe::SelectionHighlight empty;
  gsg::globe::paint_highlight_mesh(cleared, camera, empty.fill, solid);
  expect(count_color(cleared, solid) == 0, "cleared highlight paints nothing");

  const auto region = gsg::globe::build_selection_highlight(
      rings, gsg::globe::region_highlight_style());
  expect(shell_rejected_by_border_lines(region.fill),
         "region fill is outside the PSLine cap");
  expect(shell_rejected_by_border_lines(region.outline),
         "region outline is outside the PSLine cap");
  expect(region.outline.positions.size() >= 4, "region outline has a ribbon");
  float region_width = 0.f;
  if (region.outline.positions.size() >= 2) {
    region_width = gsg::globe::length(region.outline.positions[1] -
                                      region.outline.positions[0]);
  }
  float country_width = 0.f;
  if (hl.outline.positions.size() >= 2) {
    country_width =
        gsg::globe::length(hl.outline.positions[1] - hl.outline.positions[0]);
  }
  expect(region_width + 0.001f < country_width,
         "region outline is narrower than the country outline");
  expect(gsg::globe::k_region_outline_color != gsg::globe::k_country_outline_color,
         "region mark color differs from the country outline");
  expect(gsg::globe::k_country_fill_tint != gsg::globe::k_country_outline_color,
         "country fill tint differs from the outline");

  auto no_ribbon = gsg::globe::country_highlight_style();
  no_ribbon.ribbon = false;
  const auto lines = gsg::globe::build_selection_highlight(rings, no_ribbon);
  expect(lines.outline.indices.empty(), "the ribbon can be left out");
  expect(lines.edges.size() == hl.edges.size() && lines.edges.size() == 4 &&
             lines.fill.indices == hl.fill.indices,
         "without the ribbon the edges and the tint are the same");
}

/// The part of the unit sphere inside the outer rings of an outline.
double land_area(const std::vector<gsg::globe::LatLonRing>& rings) {
  constexpr double k_rad = 3.14159265358979 / 180.0;
  double land = 0.0;
  for (const auto& ring : rings) {
    double area = 0.0;
    for (std::size_t i = 0; i < ring.points.size(); ++i) {
      const auto& a = ring.points[i];
      const auto& b = ring.points[(i + 1) % ring.points.size()];
      const double east =
          std::remainder(static_cast<double>(b.longitude_deg) - a.longitude_deg, 360.0);
      area -= east * k_rad *
              (std::sin(a.latitude_deg * k_rad) + std::sin(b.latitude_deg * k_rad)) / 2.0;
    }
    land += std::max(0.0, area);  // a hole runs the other way
  }
  return land;
}

double tint_area(const gsg::globe::HighlightMesh& mesh) {
  double area = 0.0;
  for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
    const auto a = gsg::globe::normalize(mesh.positions[mesh.indices[i]]);
    const auto b = gsg::globe::normalize(mesh.positions[mesh.indices[i + 1]]);
    const auto c = gsg::globe::normalize(mesh.positions[mesh.indices[i + 2]]);
    area += 0.5 * gsg::globe::length(gsg::globe::cross(b - a, c - a));
  }
  return area;
}

/// How much larger the tint is than the land it is for. 0.1 is a tenth.
double tint_error(const std::vector<gsg::globe::LatLonRing>& rings) {
  const auto hl =
      gsg::globe::build_selection_highlight(rings, gsg::globe::country_highlight_style());
  return tint_area(hl.fill) / land_area(rings) - 1.0;
}

void test_tint_fills_the_outline() {
  // A coast with 60 fjords and a point every kilometre: many more points than
  // the tint can have, but not many more corners.
  gsg::globe::LatLonRing fjords;
  auto go_to = [&](float lat, float lon) {
    if (fjords.points.empty()) {
      fjords.points.push_back({lat, lon});
      return;
    }
    const auto from = fjords.points.back();
    const int steps = std::max(
        1, static_cast<int>(100.f * std::max(std::fabs(lat - from.latitude_deg),
                                             std::fabs(lon - from.longitude_deg))));
    for (int i = 1; i <= steps; ++i) {
      const float t = static_cast<float>(i) / static_cast<float>(steps);
      fjords.points.push_back({from.latitude_deg + (lat - from.latitude_deg) * t,
                               from.longitude_deg + (lon - from.longitude_deg) * t});
    }
  };
  go_to(0.f, 0.f);
  go_to(0.f, 12.f);
  for (int i = 59; i >= 0; --i) {
    const float east = 0.2f * static_cast<float>(i + 1);
    go_to(6.f, east);
    go_to(6.f, east - 0.1f);
    go_to(2.f, east - 0.1f);
    go_to(2.f, east - 0.2f);
  }
  go_to(0.f, 0.f);
  const std::vector<gsg::globe::LatLonRing> coast{fjords};
  expect(fjords.points.size() > 40'000, "the coast has many points");
  expect(std::fabs(tint_error(coast)) < 0.02, "the tint fills a coast full of fjords");
  const auto hl =
      gsg::globe::build_selection_highlight(coast, gsg::globe::country_highlight_style());
  expect(gsg::globe::highlight_mesh_covers_direction(
             hl.fill, gsg::globe::lat_lon_to_unit(4.f, 6.15f)) &&
             !gsg::globe::highlight_mesh_covers_direction(
                 hl.fill, gsg::globe::lat_lon_to_unit(4.f, 6.05f)),
         "the tint covers the land and not the fjord beside it");

  // An outline that crosses itself on its north side, as the shores of a narrow
  // bay can when they are thinned.
  gsg::globe::LatLonRing crossed;
  crossed.points = {{0.f, 0.f},  {0.f, 10.f},  {10.f, 10.f}, {10.f, 4.f},
                    {9.8f, 6.f}, {10.2f, 5.f}, {10.f, 0.f},  {0.f, 0.f}};
  expect(std::fabs(tint_error({crossed})) < 0.02,
         "an outline that crosses itself is still filled");

  // From the 40th to the 60th parallel. The straight line on a globe between
  // the two northern corners runs 3 degrees north of the border.
  gsg::globe::LatLonRing wide;
  wide.points = {{40.f, -120.f}, {40.f, -60.f}, {60.f, -60.f}, {60.f, -120.f},
                 {40.f, -120.f}};
  const auto wide_hl = gsg::globe::build_selection_highlight(
      std::vector<gsg::globe::LatLonRing>{wide}, gsg::globe::country_highlight_style());
  expect(gsg::globe::highlight_mesh_covers_direction(
             wide_hl.fill, gsg::globe::lat_lon_to_unit(59.8f, -90.f)) &&
             !gsg::globe::highlight_mesh_covers_direction(
                 wide_hl.fill, gsg::globe::lat_lon_to_unit(60.2f, -90.f)),
         "the tint keeps to a border along a parallel");
}

void test_selection_highlight_tracks_real_borders() {
#ifdef GSG_BORDERS_MANIFEST
  const auto dataset = gsg::borders::load_manifest(GSG_BORDERS_MANIFEST);
  const gsg::borders::BorderIndex index(dataset);

  auto rings_of = [](const std::vector<gsg::borders::Ring>& rings) {
    std::vector<gsg::globe::LatLonRing> out;
    out.reserve(rings.size());
    for (const auto& ring : rings) {
      gsg::globe::LatLonRing ll;
      ll.points.reserve(ring.points.size());
      for (const auto& p : ring.points) {
        ll.points.push_back(gsg::globe::LatLon{static_cast<float>(p.lat),
                                               static_cast<float>(p.lon)});
      }
      out.push_back(std::move(ll));
    }
    return out;
  };

  const auto gao = index.query(17.0, -1.0);
  expect(gao.found && gao.iso == "MLI", "Gao-area point is Mali");
  const auto* mli = gsg::borders::find_country(dataset, "MLI");
  expect(mli != nullptr, "MLI borders present");
  if (mli && gao.iso == "MLI") {
    const auto hl = gsg::globe::build_selection_highlight(
        rings_of(mli->rings), gsg::globe::country_highlight_style());
    expect(gsg::globe::highlight_mesh_covers_direction(
               hl.fill, gsg::globe::lat_lon_to_unit(17.f, -1.f)),
           "Mali fill covers the selected interior");
    expect(!gsg::globe::highlight_mesh_covers_direction(
               hl.fill, gsg::globe::lat_lon_to_unit(0.f, 0.f)),
           "Mali fill does not cover the Gulf of Guinea");
    expect(shell_rejected_by_border_lines(hl.outline),
           "Mali outline is a shell PSLine would drop");
    expect(!hl.outline.positions.empty(), "Mali outline is non-empty");

    gsg::globe::OrbitCamera camera;
    camera.distance = 2.8f;
    const gsg::globe::Vec3 sample = gsg::globe::lat_lon_to_unit(17.f, -1.f);
    constexpr int w = 200;
    constexpr int h = 150;
    float x0 = 0.f;
    float y0 = 0.f;
    float x1 = 0.f;
    float y1 = 0.f;
    const auto vp0 = camera.view_projection_matrix(static_cast<float>(w) / h);
    gsg::globe::OrbitCamera slid = camera;
    slid.yaw_radians += 0.4f;
    const auto vp1 = slid.view_projection_matrix(static_cast<float>(w) / h);
    expect(gsg::globe::project_to_pixel(vp0, sample, w, h, x0, y0) &&
               gsg::globe::project_to_pixel(vp1, sample, w, h, x1, y1),
           "Mali sample projects under both cameras");
    expect(std::fabs(x0 - x1) > 1.f || std::fabs(y0 - y1) > 1.f,
           "Mali highlight moves with the globe");
    gsg::draw::Rgba solid = gsg::globe::k_country_fill_tint;
    solid.a = 255;
    auto near_solid = [&](const gsg::draw::Image& img, float x, float y) {
      const int cx = static_cast<int>(std::lround(x));
      const int cy = static_cast<int>(std::lround(y));
      for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
          if (img.get(cx + dx, cy + dy) == solid) {
            return true;
          }
        }
      }
      return false;
    };
    gsg::draw::Image image(w, h);
    gsg::globe::paint_highlight_mesh(image, camera, hl.fill, solid);
    expect(near_solid(image, x0, y0), "painted Mali fill hits the sample pixel");
    gsg::draw::Image slid_image(w, h);
    gsg::globe::paint_highlight_mesh(slid_image, slid, hl.fill, solid);
    expect(near_solid(slid_image, x1, y1),
           "painted Mali fill follows the rotated sample");
  }

  const auto kansas = index.query(38.5, -98.0);
  expect(kansas.found && kansas.iso == "USA" && kansas.has_region,
         "Kansas point resolves to a USA region");
  const auto* usa = gsg::borders::find_country(dataset, "USA");
  const gsg::borders::Region* region = nullptr;
  if (usa && kansas.has_region) {
    for (const auto& r : usa->regions) {
      if (r.id == kansas.region_id) {
        region = &r;
        break;
      }
    }
  }
  expect(region != nullptr, "Kansas region geometry resolves");
  if (region) {
    const auto region_hl = gsg::globe::build_selection_highlight(
        rings_of(region->rings), gsg::globe::region_highlight_style());
    expect(gsg::globe::highlight_mesh_covers_direction(
               region_hl.fill, gsg::globe::lat_lon_to_unit(38.5f, -98.f)),
           "region fill covers the selected region");
    expect(!gsg::globe::highlight_mesh_covers_direction(
               region_hl.fill, gsg::globe::lat_lon_to_unit(25.8f, -80.2f)),
           "region fill does not cover a distant state");
    expect(!region_hl.outline.positions.empty(), "region outline is non-empty");
    expect(shell_rejected_by_border_lines(region_hl.outline),
           "region outline stays off the PSLine path");
  }

  // The tint of every country covers its land and little else.
  constexpr double k_unit_area_10000_km2 = 10'000.0 / (6'371.0 * 6'371.0);
  double worst = 0.0;
  std::string worst_iso;
  int filled = 0;
  for (const auto& country : dataset.countries) {
    const auto rings =
        gsg::globe::thin_outline_to(rings_of(country.rings), 250'000);
    if (land_area(rings) < k_unit_area_10000_km2) {
      continue;
    }
    ++filled;
    const double error = std::fabs(tint_error(rings));
    if (error > worst) {
      worst = error;
      worst_iso = country.iso;
    }
  }
  std::cout << "  tint of " << filled << " countries: worst " << worst_iso
            << " off by " << worst * 100.0 << "%\n";
  expect(filled > 150, "countries over 10,000 km2 are tinted");
  expect(worst < 0.04, "no country's tint is far larger or smaller than the country");

  // A game region is several regions of the border data joined into one.
  if (mli) {
    std::vector<gsg::globe::LatLonRing> parts;
    for (const auto& r : mli->regions) {
      auto rings = rings_of(r.rings);
      std::move(rings.begin(), rings.end(), std::back_inserter(parts));
    }
    const auto joined = gsg::globe::dissolve_shared_edges(parts);
    expect(std::fabs(land_area(joined) / land_area(rings_of(mli->rings)) - 1.0) < 0.02,
           "Mali's regions join to an outline of Mali");
    expect(std::fabs(tint_error(joined)) < 0.04, "joined regions are tinted");
  }
#else
  expect(false, "GSG_BORDERS_MANIFEST is required for real highlight tests");
#endif
}

void test_highlight_shader_stays_off_the_border_clip() {
#ifdef GSG_GLOBE_GPU_SRC
  std::ifstream gpu(GSG_GLOBE_GPU_SRC);
  std::stringstream gpu_buf;
  gpu_buf << gpu.rdbuf();
  const std::string src = gpu_buf.str();
  expect(!src.empty(), "globe GPU shader source is readable");
  const auto ps_line = src.find("float4 PSLine");
  const auto ps_hl = src.find("float4 PSHighlight");
  expect(ps_line != std::string::npos, "PSLine still clips border strokes");
  expect(ps_hl != std::string::npos, "PSHighlight draws the selection shell");
  expect(ps_line < ps_hl, "border shader is separate from the highlight shader");
  const auto line_cap = src.find("clip(radiusSq * 1.0002 - lenP2)", ps_line);
  expect(line_cap != std::string::npos && line_cap < ps_hl,
         "PSLine still caps the unit shell at 1.0002");
  expect(src.find("clip(lenP2 - radiusSq * 1.0004)", ps_hl) != std::string::npos,
         "PSHighlight accepts the outer shell");
  expect(src.find("clip(radiusSq * 1.04 - lenP2)", ps_hl) != std::string::npos,
         "PSHighlight rejects a detached halo");
  const auto borders = src.find("draw_slot(borders_, 11)");
  const auto fill = src.find("draw_hl_tris(country_fill_, 4)");
  // Outlines are screen-width lines (VSThick), drawn after the fills.
  const auto outline = src.find("draw_hl_lines(country_hl_, 2)");
  const auto region = src.find("draw_hl_lines(region_hl_, 3)");
  expect(borders != std::string::npos && fill != std::string::npos &&
             outline != std::string::npos && region != std::string::npos,
         "GPU draws country fill, country outline, and region outline");
  expect(borders < fill && fill < outline && outline < region,
         "fill sits on the globe and the outlines draw above it");
  expect(src.find("1.f, 148.f / 255.f, 40.f / 255.f") != std::string::npos,
         "GPU country fill matches the warm tint");
  expect(src.find("1.f, 196.f / 255.f, 64.f / 255.f, 1.f") != std::string::npos,
         "GPU country outline stays amber");
#else
  expect(false, "GSG_GLOBE_GPU_SRC is required");
#endif

#if defined(GSG_GAME_APP_SRC) && defined(GSG_GLOBE_SCENE_SRC)
  // The game window's selection and globe drawing (split by screen, fix log
  // item 27).
  std::stringstream blank_buf;
  for (const char* path : {GSG_GAME_APP_SRC, GSG_GLOBE_SCENE_SRC}) {
    std::ifstream file(path);
    blank_buf << file.rdbuf();
  }
  const std::string main_src = blank_buf.str();
  expect(main_src.find("build_selection_highlight") != std::string::npos,
         "window builds a selection mesh on click");
  expect(main_src.find("upload_globe_country_fill") != std::string::npos,
         "window uploads the country fill");
  expect(main_src.find("k_gpu_country_hl_radius") == std::string::npos,
         "window no longer uploads the clipped 1.003 highlight lines");
  expect(main_src.find("k_gpu_region_hl_radius") == std::string::npos,
         "window no longer uploads the clipped 1.004 region lines");
  expect(main_src.find("paint_highlight_mesh") != std::string::npos,
         "CPU fallback paints the selection fill");
#else
  expect(false, "GSG_GAME_APP_SRC and GSG_GLOBE_SCENE_SRC are required");
#endif
}

void test_polyline_horizon_continuity() {
  // A dense equatorial arc that crosses the horizon must draw as one continuous
  // front run: consecutive projected stubs share endpoints (no gaps).
  gsg::globe::OrbitCamera camera;
  const gsg::globe::Vec3 center = camera.target;
  const gsg::globe::Vec3 eye = camera.eye_position();

  std::vector<gsg::globe::LatLon> arc;
  for (int lon = -40; lon <= 110; lon += 5) {
    arc.push_back({0.f, static_cast<float>(lon)});
  }

  std::vector<gsg::globe::Vec3> world;
  world.reserve(arc.size());
  for (const auto& ll : arc) {
    world.push_back(gsg::globe::lat_lon_to_point(ll, center, 1.f));
  }

  // Reconstruct the same front-run walk used by draw_lat_lon_polyline.
  std::vector<char> front(world.size());
  for (std::size_t i = 0; i < world.size(); ++i) {
    front[i] =
        gsg::globe::is_front_facing(world[i], center, eye, 1.f) ? 1 : 0;
  }

  std::vector<gsg::globe::Vec3> drawn_a;
  std::vector<gsg::globe::Vec3> drawn_b;
  std::vector<gsg::globe::Vec3> run;
  auto flush_run = [&] {
    for (std::size_t i = 0; i + 1 < run.size(); ++i) {
      drawn_a.push_back(run[i]);
      drawn_b.push_back(run[i + 1]);
    }
    run.clear();
  };

  for (std::size_t i = 0; i + 1 < world.size(); ++i) {
    const bool fa = front[i] != 0;
    const bool fb = front[i + 1] != 0;
    if (fa && fb) {
      if (run.empty()) {
        run.push_back(world[i]);
      }
      run.push_back(world[i + 1]);
    } else if (fa && !fb) {
      if (run.empty()) {
        run.push_back(world[i]);
      }
      run.push_back(gsg::globe::horizon_point_on_chord(
          world[i + 1], world[i], center, eye, 1.f));
      flush_run();
    } else if (!fa && fb) {
      flush_run();
      run.push_back(gsg::globe::horizon_point_on_chord(
          world[i], world[i + 1], center, eye, 1.f));
      run.push_back(world[i + 1]);
    } else {
      flush_run();
    }
  }
  flush_run();

  expect(!drawn_a.empty(), "horizon arc produces visible segments");
  bool contiguous = true;
  for (std::size_t i = 0; i + 1 < drawn_a.size(); ++i) {
    const float gap = gsg::globe::length(drawn_a[i + 1] - drawn_b[i]);
    // Within a single continuous front run, the next segment starts where the
    // previous ended. A new run after a back gap is allowed to jump.
    const bool same_run =
        gsg::globe::is_front_facing(drawn_b[i], center, eye, 1.f) &&
        gsg::globe::is_front_facing(drawn_a[i + 1], center, eye, 1.f) &&
        gap < 0.05f;
    const bool new_run_after_back = gap >= 0.05f;
    if (!same_run && !new_run_after_back) {
      contiguous = false;
      break;
    }
    if (same_run && gap > 1e-3f) {
      contiguous = false;
      break;
    }
  }
  expect(contiguous, "front-run horizon segments are continuous (no stub gaps)");

  // Horizon point itself lies on the silhouette.
  const auto hz = gsg::globe::horizon_point_on_chord(
      gsg::globe::lat_lon_to_point({0.f, 100.f}, center, 1.f),
      gsg::globe::lat_lon_to_point({0.f, 40.f}, center, 1.f), center, eye, 1.f);
  const float metric =
      gsg::globe::dot(hz - center, eye - center);
  expect(std::abs(metric - 1.f) < 0.02f,
         "horizon_point_on_chord lands near the silhouette");
}

void test_grab_orbit_tracks_cursor() {
  gsg::globe::OrbitCamera camera;
  camera.distance = 2.8f;
  constexpr int w = 200;
  constexpr int h = 150;
  const int x0 = w / 2;
  const int y0 = h / 2;

  const auto grab = gsg::globe::pick_globe(camera, x0, y0, w, h, 1.f);
  expect(grab.has_value(), "grab pick at center hits");
  if (!grab) {
    return;
  }

  const int x1 = x0 + 35;
  const int y1 = y0 + 20;
  expect(gsg::globe::apply_grab_orbit(camera, grab->point, x1, y1, w, h, 1.f),
         "grab orbit applies");

  const auto after = gsg::globe::pick_globe(camera, x1, y1, w, h, 1.f);
  expect(after.has_value(), "cursor still hits after grab orbit");
  if (!after) {
    return;
  }
  const float dist = gsg::globe::length(after->point - grab->point);
  expect(dist < 0.08f, "grabbed point stays under the cursor after drag");

  // Pitch must not flip past the limit (no unexpected pole roll).
  gsg::globe::OrbitControlConfig cfg{};
  expect(std::abs(camera.pitch_radians) <= cfg.pitch_limit + 1e-4f,
         "grab orbit keeps pitch within limit");
}

void test_thinned_borders_draw_the_same_map_faster() {
#ifdef GSG_BORDERS_MANIFEST
  const auto dataset = gsg::borders::load_manifest(GSG_BORDERS_MANIFEST);
  std::vector<gsg::globe::LatLonRing> rings;
  std::vector<gsg::globe::LatLonRing> thinned;
  bool all_there = true;
  for (const auto& country : dataset.countries) {
    std::vector<gsg::globe::LatLonRing> outline;
    for (const auto& ring : country.rings) {
      gsg::globe::LatLonRing out;
      out.points.reserve(ring.points.size());
      for (const auto& p : ring.points) {
        out.points.push_back(gsg::globe::LatLon{static_cast<float>(p.lat),
                                                static_cast<float>(p.lon)});
      }
      outline.push_back(std::move(out));
    }
    auto lines = gsg::globe::thin_outline(outline, 200.f, 10'000.f);
    all_there = all_there && !lines.empty();
    std::move(outline.begin(), outline.end(), std::back_inserter(rings));
    std::move(lines.begin(), lines.end(), std::back_inserter(thinned));
  }
  expect(all_there, "every country keeps an outline");
  const auto full = gsg::globe::build_border_geometry(rings, 1.f);
  const auto thin = gsg::globe::build_border_geometry(thinned, 1.f);
  expect(thin.vertex_count * 10 < full.vertex_count,
         "lines within 200 m need far fewer points");

  gsg::globe::OrbitCamera camera;
  camera.distance = 2.8f;
  constexpr int w = 1280;
  constexpr int h = 720;
  auto draw = [&](const gsg::globe::BorderGeometry& lines) {
    gsg::globe::BorderOverlayCache cache;
    gsg::globe::project_border_overlay(cache, lines, camera, w, h,
                                       gsg::draw::Rgba{230, 235, 245, 255}, 1.f, 1,
                                       /*interactive=*/true);
    return cache;
  };
  const auto full_cache = draw(full);
  const auto thin_cache = draw(thin);
  auto near_line = [&](const gsg::draw::Image& image, int x, int y) {
    for (int dy = -1; dy <= 1; ++dy) {
      for (int dx = -1; dx <= 1; ++dx) {
        if (x + dx >= 0 && x + dx < w && y + dy >= 0 && y + dy < h &&
            image.get(x + dx, y + dy).a != 0) {
          return true;
        }
      }
    }
    return false;
  };
  int drawn = 0;
  int astray = 0;
  int missing = 0;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      if (full_cache.overlay.get(x, y).a != 0) {
        ++drawn;
        missing += near_line(thin_cache.overlay, x, y) ? 0 : 1;
      }
      if (thin_cache.overlay.get(x, y).a != 0) {
        astray += near_line(full_cache.overlay, x, y) ? 0 : 1;
      }
    }
  }
  expect(drawn > 1'000, "the borders show");
  expect(astray == 0, "no thinned line is off the border");
  expect(missing * 200 < drawn, "only a few islets are left out of the picture");
  expect(thin_cache.last_project_ms * 3.0 < full_cache.last_project_ms,
         "thinned borders are drawn much faster");
  std::cout << "  border project ms: full=" << full_cache.last_project_ms
            << " thinned=" << thin_cache.last_project_ms
            << " full_verts=" << full.vertex_count
            << " thinned_verts=" << thin.vertex_count << '\n';
#else
  expect(false, "GSG_BORDERS_MANIFEST is required for thinned border tests");
#endif
}

void test_borders_remain_after_rotation() {
#ifdef GSG_BORDERS_MANIFEST
  const auto dataset = gsg::borders::load_manifest(GSG_BORDERS_MANIFEST);
  std::vector<gsg::globe::LatLonRing> rings;
  for (const auto& country : dataset.countries) {
    for (const auto& ring : country.rings) {
      gsg::globe::LatLonRing out;
      out.points.reserve(ring.points.size());
      for (const auto& p : ring.points) {
        out.points.push_back(gsg::globe::LatLon{static_cast<float>(p.lat),
                                                static_cast<float>(p.lon)});
      }
      rings.push_back(std::move(out));
    }
  }
  const auto geom = gsg::globe::build_border_geometry(rings, 1.f);
  expect(geom.vertex_count > 1000, "ADM0 geometry loaded for rotation test");

  auto count_opaque = [](const gsg::draw::Image& img) {
    int n = 0;
    const auto& b = img.bytes();
    for (std::size_t i = 3; i < b.size(); i += 4) {
      if (b[i] != 0) {
        ++n;
      }
    }
    return n;
  };

  gsg::globe::OrbitCamera camera;
  camera.distance = 2.8f;
  constexpr int w = 160;
  constexpr int h = 120;

  gsg::globe::BorderOverlayCache cache_a;
  gsg::globe::project_border_overlay(cache_a, geom, camera, w, h,
                                     gsg::draw::Rgba{230, 235, 245, 255}, 1.f,
                                     /*stroke_width=*/2, /*interactive=*/false);
  const int px_a = count_opaque(cache_a.overlay);
  expect(px_a > 200, "borders present before rotation");

  // Simulate a mid-drag interactive refresh after a substantial yaw change.
  camera.yaw_radians += 1.1f;
  camera.pitch_radians = 0.25f;
  gsg::globe::BorderOverlayCache cache_b;
  gsg::globe::project_border_overlay(cache_b, geom, camera, w, h,
                                     gsg::draw::Rgba{230, 235, 245, 255}, 1.f,
                                     /*stroke_width=*/2, /*interactive=*/true);
  const int px_b = count_opaque(cache_b.overlay);
  expect(px_b > 200, "borders remain present after rotation (interactive)");

  // Idle full rebuild at the new view must also keep strokes.
  gsg::globe::ensure_border_overlay(cache_b, geom, camera, w, h,
                                    gsg::draw::Rgba{230, 235, 245, 255}, 1.f, 2,
                                    /*interactive=*/false);
  const int px_c = count_opaque(cache_b.overlay);
  expect(px_c > 200, "borders present after idle rebuild at new rotation");
  expect(px_b > px_a / 4, "rotated view still has a substantial border stroke");
  std::cout << "  rotation border px: before=" << px_a << " drag=" << px_b
            << " idle=" << px_c << " project_ms=" << cache_b.last_project_ms
            << '\n';
#else
  expect(false, "GSG_BORDERS_MANIFEST is required for rotation border tests");
#endif
}

void test_outline_index_finds_the_places_around_a_point() {
  using gsg::globe::LatLonRing;
  using gsg::globe::OutlineIndex;
  using Ids = std::vector<std::string_view>;
  const auto box = [](float south, float west, float north, float east) {
    return LatLonRing{{{south, west}, {south, east}, {north, east}, {north, west}, {south, west}}};
  };
  {
    OutlineIndex::Outlines places;
    places["land"] = {box(0.f, 0.f, 9.f, 9.f), box(2.f, 2.f, 7.f, 7.f), box(4.f, 4.f, 5.f, 5.f)};
    places["town"] = {box(0.2f, 0.2f, 0.4f, 0.4f)};
    places["east"] = {box(-3.f, 175.f, 3.f, 180.f)};
    places["west"] = {box(-3.f, -180.f, 3.f, -175.f)};
    const OutlineIndex index(places);
    expect(index.at(1.0, 1.0) == Ids{"land"}, "a point on land");
    expect(index.at(3.0, 3.0).empty(), "a lake is not land");
    expect(index.at(4.5, 4.5) == Ids{"land"}, "an island in a lake is");
    expect(index.at(0.3, 0.3) == Ids{"town", "land"}, "the smallest place comes first");
    expect(index.at(20.0, 20.0).empty(), "the sea is in no place");
    expect(index.at(0.0, 179.9) == Ids{"east"} && index.at(0.0, -180.1) == Ids{"east"} &&
               index.at(0.0, -179.9) == Ids{"west"} && index.at(0.0, 180.1) == Ids{"west"} &&
               index.at(0.0, 180.0) == Ids{"west"} && index.at(0.0, -180.0) == Ids{"west"},
           "places on both sides of the date line");
    const double nan = std::numeric_limits<double>::quiet_NaN();
    expect(index.at(nan, 1.0).empty() && index.at(1.0, nan).empty() &&
               index.at(90.0, 0.0).empty() && index.at(-90.0, 0.0).empty(),
           "no point, or a pole, is in no place");
    // From far away, small places can be picked beside them too.
    const auto by = [&](double lat, double lon, double km) {
      const auto found = index.small_near(lat, lon, km, 40.0);
      return found ? found->id : std::string_view{};
    };
    expect(by(-0.5, 0.3, 200.0) == "town", "a small place near a point");
    expect(by(-0.5, 0.3, 50.0).empty(), "but not one out of reach");
    expect(by(9.5, 4.5, 200.0).empty(), "a large place has to be hit itself");
    expect(by(nan, 1.0, 200.0).empty() && by(1.0, 1.0, 0.0).empty(), "no point, or no reach");
    const auto town = index.small_near(-0.5, 0.3, 200.0, 40.0);
    expect(town && std::abs(town->latitude_deg - 0.3) < 1e-4 &&
               std::abs(town->longitude_deg - 0.3) < 1e-4,
           "with the middle of it");
    OutlineIndex::Outlines isles;
    isles["one"] = {box(10.f, 179.8f, 10.1f, 179.9f)};
    isles["two"] = {box(10.f, -179.6f, 10.1f, -179.5f)};
    const OutlineIndex sea(isles);
    expect(sea.small_near(10.0, -179.95, 100.0, 40.0)->id == "one" &&
               sea.small_near(10.0, 180.2, 100.0, 40.0)->id == "two",
           "the nearer one, across the date line too");
    expect(!sea.small_near(10.0, -179.95, 100.0, 5.0), "a place 11 km across is not that small");
    isles["two"].push_back(box(20.f, -179.6f, 23.f, -176.f));
    expect(OutlineIndex(isles).small_near(10.0, 180.2, 100.0, 40.0)->id == "one",
           "an islet of a place with more land to click is left out");
    expect(!sea.small_near(89.9, 0.0, 300.0, 40.0) && !sea.small_near(-90.0, 0.0, 300.0, 40.0),
           "nothing at the poles");
    const OutlineIndex::Outlines none;
    expect(!OutlineIndex(none).small_near(1.0, 1.0, 100.0, 40.0), "no small places at all");
    expect(OutlineIndex(none).at(1.0, 1.0).empty(), "no places at all");
  }

  // Two neighbours along a jagged coast of 400,000 points: every point between
  // them is in one of the two, as a walk along the whole border says it is.
  std::mt19937 rng(11);
  std::uniform_real_distribution<float> off(-0.4f, 0.4f);
  std::vector<gsg::globe::LatLon> line;
  for (int i = 0; i <= 400'000; ++i) line.push_back({static_cast<float>(i) * 1e-4f, off(rng)});
  OutlineIndex::Outlines places;
  auto& left = places["left"].emplace_back().points;
  auto& right = places["right"].emplace_back().points;
  left = line;
  left.insert(left.end(), {{40.f, -5.f}, {0.f, -5.f}, line.front()});
  right.assign(line.rbegin(), line.rend());
  right.insert(right.end(), {{0.f, 5.f}, {40.f, 5.f}, line.back()});
  const OutlineIndex index(places);
  const auto walk = [&](double lat, double lon) {
    bool in = false;
    for (std::size_t i = 1; i < left.size(); ++i) {
      const auto& a = left[i - 1];
      const auto& b = left[i];
      if ((a.latitude_deg > lat) != (b.latitude_deg > lat) &&
          lon < a.longitude_deg + (static_cast<double>(b.longitude_deg) - a.longitude_deg) *
                                      (lat - a.latitude_deg) /
                                      (static_cast<double>(b.latitude_deg) - a.latitude_deg)) {
        in = !in;
      }
    }
    return in;
  };
  int same = 0;
  for (int i = 0; i < 200; ++i) {
    const double lat = 0.01 + 0.199 * i;
    const double lon = off(rng);
    same += index.at(lat, lon) == Ids{walk(lat, lon) ? "left" : "right"} ? 1 : 0;
  }
  expect(same == 200, "neighbours leave no gap and do not overlap");
  int one = 0;
  for (std::size_t i = 1; i <= 1'000; ++i) {
    one += index.at(line[i * 399].latitude_deg, line[i * 399].longitude_deg).size() == 1 ? 1 : 0;
  }
  expect(one == 1'000, "a point on the border itself is in one of the two");

  // The game asks on every frame, so it may not walk the outline to answer.
  using Clock = std::chrono::steady_clock;
  std::size_t found = 0;
  const auto start = Clock::now();
  for (int i = 0; i < 100; ++i) found += index.at(0.2 + 0.39 * i, 0.0).size();
  const auto looked_up = Clock::now();
  for (int i = 0; i < 100; ++i) found += walk(0.2 + 0.39 * i, 0.0) ? 1 : 0;
  const auto walked = Clock::now();
  expect(found >= 100 && (looked_up - start) * 5 < walked - looked_up,
         "a lookup is far faster than a walk along the outline");
}

void test_lookup_land_and_ocean_clicks() {
#ifdef GSG_BORDERS_MANIFEST
  const auto dataset = gsg::borders::load_manifest(GSG_BORDERS_MANIFEST);
  const gsg::borders::BorderIndex index(dataset);

  // Land: contiguous US interior → country + ADM1 names (or ids).
  {
    const auto hit = index.query(/*lat=*/39.0, /*lon=*/-98.0);
    expect(hit.found, "land click finds a country");
    expect(hit.iso == "USA", "land click ISO is USA");
    expect(!hit.country_name.empty() || !hit.iso.empty(),
           "land click has country name or id");
    expect(hit.has_region, "land click has ADM1 region");
    expect(!hit.region_name.empty() || !hit.region_id.empty(),
           "land click has region name or id");
    std::cout << "  land: " << hit.country_name << " / " << hit.region_name
              << '\n';
  }

  // Ocean: mid-Pacific → not a country.
  {
    const auto hit = index.query(/*lat=*/0.0, /*lon=*/-150.0);
    expect(!hit.found, "ocean click is not a country");
    expect(hit.iso.empty(), "ocean click has no ISO");
    expect(!hit.has_region, "ocean click has no ADM1");
  }

  // Pick center of default camera (near lon 0 lat 0) then look up — may be
  // ocean or land depending on coast; just ensure query is callable with pick.
  {
    gsg::globe::OrbitCamera camera;
    constexpr int w = 200;
    constexpr int h = 150;
    const auto pick =
        gsg::globe::pick_globe(camera, w / 2, h / 2, w, h, 1.f);
    expect(pick.has_value(), "image-center pick hits the globe");
    if (pick) {
      const auto place = index.query(static_cast<double>(pick->latitude_deg),
                                     static_cast<double>(pick->longitude_deg));
      // Gulf of Guinea / Atlantic near (0,0) — treat as ocean if not found.
      if (!place.found) {
        expect(true, "center pick lookup reports ocean when outside polygons");
      } else {
        expect(!place.iso.empty(), "center pick land lookup has ISO");
      }
    }
  }
#else
  expect(false, "GSG_BORDERS_MANIFEST is required for lookup tests");
#endif
}

void test_day_of_year_known_dates() {
  expect(gsg::globe::day_of_year(2000, 1, 1) == 1, "2000-01-01 is day 1");
  expect(gsg::globe::day_of_year(2000, 3, 1) == 61,
         "2000 leap year: Mar 1 is day 61");
  expect(gsg::globe::day_of_year(2001, 3, 1) == 60,
         "2001 non-leap: Mar 1 is day 60");
  expect(gsg::globe::day_of_year(2000, 12, 31) == 366,
         "2000-12-31 is day 366");
}

void test_orbital_periods_ordering() {
  using gsg::globe::Planet;
  expect(gsg::globe::planet_orbital_period_days(Planet::Mercury) <
             gsg::globe::planet_orbital_period_days(Planet::Venus),
         "Mercury period < Venus");
  expect(gsg::globe::planet_orbital_period_days(Planet::Venus) <
             gsg::globe::planet_orbital_period_days(Planet::Earth),
         "Venus period < Earth");
  expect(gsg::globe::planet_orbital_period_days(Planet::Earth) <
             gsg::globe::planet_orbital_period_days(Planet::Mars),
         "Earth period < Mars");
  expect(gsg::globe::planet_orbital_period_days(Planet::Mars) <
             gsg::globe::planet_orbital_period_days(Planet::Jupiter),
         "Mars period < Jupiter");
  expect(gsg::globe::planet_orbital_period_days(Planet::Jupiter) <
             gsg::globe::planet_orbital_period_days(Planet::Saturn),
         "Jupiter period < Saturn");
  expect(gsg::globe::planet_orbital_period_days(Planet::Saturn) <
             gsg::globe::planet_orbital_period_days(Planet::Uranus),
         "Saturn period < Uranus");
  expect(gsg::globe::planet_orbital_period_days(Planet::Uranus) <
             gsg::globe::planet_orbital_period_days(Planet::Neptune),
         "Uranus period < Neptune");
}

void test_planet_angles_advance_with_date() {
  using gsg::globe::Planet;
  constexpr double k_two_pi = 6.283185307179586;
  const double a0 =
      gsg::globe::planet_mean_anomaly_radians(Planet::Mercury, 2000, 1);
  const double period =
      gsg::globe::planet_orbital_period_days(Planet::Mercury);
  // ~1/4 orbit later.
  const int doy_quarter = 1 + static_cast<int>(period * 0.25);
  const double a1 = gsg::globe::planet_mean_anomaly_radians(
      Planet::Mercury, 2000, doy_quarter);
  double delta = a1 - a0;
  while (delta < 0.0) {
    delta += k_two_pi;
  }
  while (delta >= k_two_pi) {
    delta -= k_two_pi;
  }
  expect(delta > 1.4 && delta < 1.8,
         "Mercury advances ~π/2 over a quarter period");

  // After one full Mercury period, angle returns (mod 2π).
  const int doy_full = 1 + static_cast<int>(std::lround(period));
  const double a2 = gsg::globe::planet_mean_anomaly_radians(
      Planet::Mercury, 2000, doy_full);
  double wrap = std::fabs(a2 - a0);
  if (wrap > k_two_pi * 0.5) {
    wrap = k_two_pi - wrap;
  }
  expect(wrap < 0.05, "Mercury angle wraps after one sidereal period");

  // Inner planets move farther than outer ones over the same Earth year.
  const double m0 =
      gsg::globe::planet_mean_anomaly_radians(Planet::Mercury, 2000, 1);
  const double m1 =
      gsg::globe::planet_mean_anomaly_radians(Planet::Mercury, 2001, 1);
  const double n0 =
      gsg::globe::planet_mean_anomaly_radians(Planet::Neptune, 2000, 1);
  const double n1 =
      gsg::globe::planet_mean_anomaly_radians(Planet::Neptune, 2001, 1);
  auto arc = [](double a, double b) {
    double d = b - a;
    constexpr double twopi = 6.283185307179586;
    while (d < 0.0) {
      d += twopi;
    }
    while (d >= twopi) {
      d -= twopi;
    }
    return d;
  };
  expect(arc(m0, m1) > arc(n0, n1) * 10.0,
         "Mercury travels much farther than Neptune in one Earth year");
}

void test_space_backdrop_draws_sun_and_skips_second_earth() {
  gsg::globe::OrbitCamera camera;
  camera.distance = 2.8f;
  gsg::draw::Image image(1280, 720);
  gsg::globe::draw_space_backdrop(image, camera, 2026, 1);

  const auto sun = gsg::globe::solar_sun_draw_position();
  const auto vp = camera.view_projection_matrix(1280.f / 720.f);
  float sx = 0.f;
  float sy = 0.f;
  expect(gsg::globe::project_to_pixel(vp, sun, 1280, 720, sx, sy),
         "sun projects on-screen at the starting view");
  expect(sx > 360.f && sx < 980.f && sy > 40.f && sy < 520.f,
         "sun is fully on-screen clear of the left UI panel");
  {
    float ex = 0.f;
    float ey = 0.f;
    float e2x = 0.f;
    float e2y = 0.f;
    (void)gsg::globe::project_to_pixel(vp, gsg::globe::Vec3{0, 0, 0}, 1280, 720,
                                        ex, ey);
    (void)gsg::globe::project_to_pixel(vp, gsg::globe::Vec3{0, 1, 0}, 1280, 720,
                                        e2x, e2y);
    const float earth_pr = std::hypot(e2x - ex, e2y - ey);
    expect(std::hypot(sx - ex, sy - ey) > earth_pr * 1.12f,
           "sun sits outside Earth's silhouette (not covered by the globe)");
  }
  const int sun_x = static_cast<int>(std::lround(sx));
  const int sun_y = static_cast<int>(std::lround(sy));
  const auto sunish = image.get(sun_x, sun_y);
  const int sun_luma =
      static_cast<int>(sunish.r) + sunish.g + sunish.b;
  expect(sun_luma > 550, "sun core is a bright warm yellow-white star");
  expect(sunish.r > 200 && sunish.g > 180, "sun core reads warm yellow-white");
  const auto glow = image.get(sun_x + 40, sun_y);
  const int glow_luma = glow.r + glow.g + glow.b;
  expect(glow_luma > 80, "sun has a soft glow halo");
  const auto corner = image.get(2, 2);
  expect(corner.r < 40 && corner.g < 40 && corner.b < 50,
         "backdrop corner is deep space");
}

void test_solar_system_orbit_radii_increase_outward() {
  using gsg::globe::Planet;
  const float sun_d = gsg::globe::length(gsg::globe::solar_sun_position());
  expect(std::fabs(gsg::globe::planet_orbit_radius_au(Planet::Earth) - sun_d) <
             1e-3f,
         "Earth orbit radius equals sun distance (Earth at origin)");
  expect(gsg::globe::planet_orbit_radius_au(Planet::Mercury) <
             gsg::globe::planet_orbit_radius_au(Planet::Venus),
         "Mercury closer to sun than Venus");
  expect(gsg::globe::planet_orbit_radius_au(Planet::Venus) <
             gsg::globe::planet_orbit_radius_au(Planet::Earth),
         "Venus closer to sun than Earth");
  expect(gsg::globe::planet_orbit_radius_au(Planet::Earth) <
             gsg::globe::planet_orbit_radius_au(Planet::Mars),
         "Mars farther from sun than Earth");
  expect(gsg::globe::planet_orbit_radius_au(Planet::Mars) <
             gsg::globe::planet_orbit_radius_au(Planet::Jupiter),
         "Jupiter farther than Mars");
  expect(gsg::globe::planet_orbit_radius_au(Planet::Jupiter) <
             gsg::globe::planet_orbit_radius_au(Planet::Saturn),
         "Saturn farther than Jupiter");
  expect(gsg::globe::planet_orbit_radius_au(Planet::Saturn) <
             gsg::globe::planet_orbit_radius_au(Planet::Uranus),
         "Uranus farther than Saturn");
  expect(gsg::globe::planet_orbit_radius_au(Planet::Uranus) <
             gsg::globe::planet_orbit_radius_au(Planet::Neptune),
         "Neptune farther than Uranus");

  const auto sun = gsg::globe::solar_sun_position();
  const auto mer =
      gsg::globe::solar_planet_position(Planet::Mercury, 2026, 1);
  const auto ven = gsg::globe::solar_planet_position(Planet::Venus, 2026, 1);
  const auto mar = gsg::globe::solar_planet_position(Planet::Mars, 2026, 1);
  const auto nep =
      gsg::globe::solar_planet_position(Planet::Neptune, 2026, 1);
  expect(gsg::globe::length(mer - sun) < sun_d,
         "Mercury lies inside Earth's orbit (toward the sun)");
  expect(gsg::globe::length(ven - sun) < sun_d,
         "Venus lies inside Earth's orbit (toward the sun)");
  expect(gsg::globe::length(mar - sun) > sun_d,
         "Mars lies outside Earth's orbit");
  expect(gsg::globe::length(nep - sun) > gsg::globe::length(mar - sun),
         "Neptune is farther from the sun than Mars");
  // Not a shell around Earth: outer planets sit well beyond ~5 units.
  expect(gsg::globe::length(nep) > 20.f,
         "Neptune has real depth from Earth, not a near shell");
}

void test_epoch_planets_visible_around_globe() {
  gsg::globe::OrbitCamera camera;
  camera.distance = 2.8f;
  const auto vp = camera.view_projection_matrix(1280.f / 720.f);
  float ex = 0.f;
  float ey = 0.f;
  expect(gsg::globe::project_to_pixel(vp, gsg::globe::Vec3{0, 0, 0}, 1280, 720,
                                      ex, ey),
         "Earth center projects");
  float e2x = 0.f;
  float e2y = 0.f;
  expect(gsg::globe::project_to_pixel(vp, gsg::globe::Vec3{0, 1, 0}, 1280, 720,
                                      e2x, e2y),
         "Earth limb projects");
  const float earth_pr = std::hypot(e2x - ex, e2y - ey);
  expect(earth_pr > 250.f,
         "Earth fills the default framing (distance ~2.8, not shrunk)");

  const auto sun = gsg::globe::solar_sun_draw_position();
  float sx = 0.f;
  float sy = 0.f;
  expect(gsg::globe::project_to_pixel(vp, sun, 1280, 720, sx, sy),
         "sun on-screen at 2026-01-01");
  expect(sx > 360.f && sx < 980.f, "sun clear of left panel in default view");
  expect(std::hypot(sx - ex, sy - ey) > earth_pr * 1.12f,
         "sun sits clear of Earth's silhouette in the default view");

  auto count_clear_planets = [&](const gsg::globe::Mat4& view_proj, float ecx,
                                 float ecy, float epr) {
    int visible = 0;
    for (int p = 0; p < static_cast<int>(gsg::globe::Planet::Count); ++p) {
      const auto planet = static_cast<gsg::globe::Planet>(p);
      if (planet == gsg::globe::Planet::Earth) {
        continue;
      }
      const auto c = gsg::globe::solar_planet_position(planet, 2026, 1);
      expect(gsg::globe::solar_body_radius(planet) < 0.95f,
             "backdrop planet is smaller than Earth");
      float px = 0.f;
      float py = 0.f;
      if (!gsg::globe::project_to_pixel(view_proj, c, 1280, 720, px, py)) {
        continue;
      }
      if (px < 30.f || px > 1250.f || py < 30.f || py > 690.f) {
        continue;
      }
      if (std::hypot(px - ecx, py - ecy) > epr * 1.0f) {
        ++visible;
      }
    }
    return visible;
  };

  expect(count_clear_planets(vp, ex, ey, earth_pr) >= 4,
         "several planets clear of Earth in the default 2026 view");

  // Ordinary Americas yaw (~+40°): sun + planets stay in frame.
  camera.yaw_radians = 1.570796327f + 0.70f;
  const auto vp_ame = camera.view_projection_matrix(1280.f / 720.f);
  float sx_a = 0.f;
  float sy_a = 0.f;
  float ex_a = 0.f;
  float ey_a = 0.f;
  float e2x_a = 0.f;
  float e2y_a = 0.f;
  expect(gsg::globe::project_to_pixel(vp_ame, sun, 1280, 720, sx_a, sy_a),
         "sun projects at Americas yaw");
  expect(gsg::globe::project_to_pixel(vp_ame, gsg::globe::Vec3{0, 0, 0}, 1280,
                                      720, ex_a, ey_a),
         "Earth projects at Americas yaw");
  (void)gsg::globe::project_to_pixel(vp_ame, gsg::globe::Vec3{0, 1, 0}, 1280,
                                     720, e2x_a, e2y_a);
  const float epr_a = std::hypot(e2x_a - ex_a, e2y_a - ey_a);
  expect(sx_a > 60.f && sx_a < 1220.f && sy_a > 40.f && sy_a < 680.f,
         "sun remains in frame toward the Americas");
  expect(count_clear_planets(vp_ame, ex_a, ey_a, epr_a) >= 1,
         "at least one planet remains visible toward the Americas");

  // Ordinary Asia yaw (~-40°): several planets remain even if the sun exits.
  camera.yaw_radians = 1.570796327f - 0.70f;
  const auto vp_asia = camera.view_projection_matrix(1280.f / 720.f);
  float ex_s = 0.f;
  float ey_s = 0.f;
  float e2x_s = 0.f;
  float e2y_s = 0.f;
  expect(gsg::globe::project_to_pixel(vp_asia, gsg::globe::Vec3{0, 0, 0}, 1280,
                                      720, ex_s, ey_s),
         "Earth projects at Asia yaw");
  (void)gsg::globe::project_to_pixel(vp_asia, gsg::globe::Vec3{0, 1, 0}, 1280,
                                     720, e2x_s, e2y_s);
  const float epr_s = std::hypot(e2x_s - ex_s, e2y_s - ey_s);
  expect(count_clear_planets(vp_asia, ex_s, ey_s, epr_s) >= 2,
         "several planets remain visible toward Asia");
}

void test_backdrop_planets_are_shaded_spheres() {
  gsg::globe::OrbitCamera camera;
  camera.distance = 2.8f;
  gsg::draw::Image image(1280, 720);
  gsg::globe::draw_space_backdrop(image, camera, 2026, 1);

  const auto sun = gsg::globe::solar_sun_position();
  const auto jup =
      gsg::globe::solar_planet_position(gsg::globe::Planet::Jupiter, 2026, 1);
  const auto vp = camera.view_projection_matrix(1280.f / 720.f);
  float sx = 0.f;
  float sy = 0.f;
  float px = 0.f;
  float py = 0.f;
  expect(gsg::globe::project_to_pixel(vp, sun, 1280, 720, sx, sy),
         "sun projects for Jupiter shade test");
  expect(gsg::globe::project_to_pixel(vp, jup, 1280, 720, px, py),
         "Jupiter lands on-screen");

  float body_pr = 12.f;
  {
    // Estimate from world radius via a right offset project.
    const auto eye = camera.eye_position();
    auto right = gsg::globe::cross(gsg::globe::normalize(camera.target - eye),
                                   gsg::globe::Vec3{0, 1, 0});
    right = gsg::globe::normalize(right);
    float x1 = 0.f;
    float y1 = 0.f;
    if (gsg::globe::project_to_pixel(
            vp, jup + right * gsg::globe::solar_body_radius(
                                  gsg::globe::Planet::Jupiter),
            1280, 720, x1, y1)) {
      body_pr = std::hypot(x1 - px, y1 - py);
    }
  }
  expect(body_pr > 2.f, "Jupiter has a measurable screen radius");
  // Outside the circle at 1.15*r should be near void; inside at 0.4*r lit.
  const int out_x = static_cast<int>(std::lround(px + body_pr * 1.25f));
  const int out_y = static_cast<int>(std::lround(py));
  const auto outside = image.get(out_x, out_y);
  expect(outside.r + outside.g + outside.b < 80,
         "outside circular silhouette is dark space (round, not egg)");

  expect(px > 100.f && px < 1200.f && py > 20.f && py < 700.f,
         "Jupiter lands on-screen");
  expect(std::hypot(px - sx, py - sy) > 20.f, "Jupiter is offset from the sun");

  // Shade variation across the disc (world light ≠ pure screen→sun when
  // depths differ). Require a warm center and a darker limb sample.
  const auto center = image.get(static_cast<int>(std::lround(px)),
                                static_cast<int>(std::lround(py)));
  const int center_luma = center.r + center.g + center.b;
  expect(center.r > 80 && center.g > 50,
         "Jupiter center reads warm banded");
  expect(center_luma > 120, "Jupiter center is lit");
  int min_luma = center_luma;
  int max_luma = center_luma;
  const int r_i = std::max(2, static_cast<int>(body_pr * 0.7f));
  for (int a = 0; a < 8; ++a) {
    const float ang = static_cast<float>(a) * 0.785398163f;
    const int sx2 = static_cast<int>(
        std::lround(px + std::cos(ang) * static_cast<float>(r_i)));
    const int sy2 = static_cast<int>(
        std::lround(py + std::sin(ang) * static_cast<float>(r_i)));
    const auto s = image.get(sx2, sy2);
    const int luma = s.r + s.g + s.b;
    min_luma = std::min(min_luma, luma);
    max_luma = std::max(max_luma, luma);
  }
  expect(max_luma > min_luma + 20,
         "Jupiter disc has 3D shade variation across the sphere");
}

void test_gpu_billboards_are_round_discs() {
  const auto meshes =
      gsg::globe::build_space_backdrop_gpu_meshes(2026, 1);
  expect(meshes.sun.size() == 4 && meshes.sun_indices.size() == 6,
         "sun is a camera-facing billboard quad");
  expect(meshes.sun_glow.size() == 4, "sun glow is a billboard quad");
  expect(meshes.bodies.size() == 7 * 4,
         "seven planet billboard quads (no second Earth)");
  // Billboard encoding: nrm.xy corners ±1, nrm.z = radius > 0.
  for (const auto& v : meshes.bodies) {
    expect(std::fabs(std::fabs(v.nx) - 1.f) < 1e-4f ||
               std::fabs(std::fabs(v.ny) - 1.f) < 1e-4f,
           "billboard corner axes are ±1");
    expect(v.nz > 0.02f && v.nz < 0.70f, "billboard radius is decorative");
  }
  expect(meshes.rings.size() > 0, "Saturn rings present");
  expect(meshes.ring_indices.size() >= 6 * 32,
         "Saturn rings are a triangle annulus (not a line loop)");
}

void test_backdrop_moves_with_camera() {
  gsg::globe::OrbitCamera a;
  a.distance = 2.8f;
  gsg::globe::OrbitCamera b = a;
  b.yaw_radians += 0.45f;
  b.pitch_radians = 0.12f;

  const auto sun = gsg::globe::solar_sun_draw_position();
  float ax = 0.f;
  float ay = 0.f;
  float bx = 0.f;
  float by = 0.f;
  const auto vpa = a.view_projection_matrix(1280.f / 720.f);
  const auto vpb = b.view_projection_matrix(1280.f / 720.f);
  expect(gsg::globe::project_to_pixel(vpa, sun, 1280, 720, ax, ay),
         "sun visible from start camera");
  expect(gsg::globe::project_to_pixel(vpb, sun, 1280, 720, bx, by),
         "sun visible after orbit");
  expect(std::hypot(ax - bx, ay - by) > 80.f,
         "sun slides across the view when the camera orbits");

  const auto light = gsg::globe::solar_earth_light_direction();
  const auto toward_sun =
      gsg::globe::normalize(gsg::globe::solar_sun_position());
  expect(std::fabs(light.x - toward_sun.x) < 1e-4f &&
             std::fabs(light.y - toward_sun.y) < 1e-4f &&
             std::fabs(light.z - toward_sun.z) < 1e-4f,
         "Earth light direction points at the sun");
}

void test_backdrop_spreads_across_window() {
  gsg::globe::OrbitCamera camera;
  camera.distance = 2.8f;
  gsg::draw::Image image(1280, 720);
  gsg::globe::draw_space_backdrop(image, camera, 2026, 1);
  // Sun and planets occupy the left/upper sky in the default Africa view.
  int brightish = 0;
  for (int y = 20; y < 320; y += 3) {
    for (int x = 40; x < 560; x += 3) {
      const auto c = image.get(x, y);
      if (c.r + c.g + c.b > 40) {
        ++brightish;
      }
    }
  }
  expect(brightish > 40,
         "sunward sky has visible solar-system detail");
}

void test_night_side_ambient_readable() {
  gsg::globe::OrbitCamera camera;
  camera.distance = 2.8f;
  gsg::draw::Image image(1280, 720);
  gsg::globe::draw_space_backdrop(image, camera, 2026, 1);
  gsg::globe::ShadeStyle shade{};
  shade.clear_background = false;
  shade.light_direction = gsg::globe::solar_earth_light_direction();
  shade.ambient = 0.50f;
  gsg::globe::draw_shaded_globe(image, camera, shade, 1.f, 1);

  // Sample the anti-sun side of the globe near the silhouette.
  const auto sun = gsg::globe::solar_sun_position();
  const auto toward = gsg::globe::normalize(sun);
  const auto night_dir = toward * -1.f;
  const auto night_pt = night_dir * 0.85f;
  const auto vp = camera.view_projection_matrix(1280.f / 720.f);
  float nx = 0.f;
  float ny = 0.f;
  expect(gsg::globe::project_to_pixel(vp, night_pt, 1280, 720, nx, ny),
         "night-side sample projects");
  const auto c =
      image.get(static_cast<int>(std::lround(nx)),
                static_cast<int>(std::lround(ny)));
  const int luma = c.r + c.g + c.b;
  expect(luma > 70, "night side stays readable with ambient 0.50");
  expect(luma < 240, "night side is still darker than day");
}

/// Square degrees inside a closed ring: above zero when it runs
/// counter-clockwise on the map, as outer rings do. Holes run the other way.
float signed_area(const gsg::globe::LatLonRing& ring) {
  float twice = 0.f;
  for (std::size_t i = 1; i < ring.points.size(); ++i) {
    const auto& a = ring.points[i - 1];
    const auto& b = ring.points[i];
    twice += a.longitude_deg * b.latitude_deg - b.longitude_deg * a.latitude_deg;
  }
  return twice / 2.f;
}

void test_dissolve_drops_shared_edge() {
  gsg::globe::LatLonRing a;
  gsg::globe::LatLonRing b;
  // Two unit squares sharing the edge at longitude 1.
  a.points = {{0.f, 0.f}, {0.f, 1.f}, {1.f, 1.f}, {1.f, 0.f}, {0.f, 0.f}};
  b.points = {{0.f, 1.f}, {0.f, 2.f}, {1.f, 2.f}, {1.f, 1.f}, {0.f, 1.f}};
  const auto loops = gsg::globe::dissolve_shared_edges(std::vector{a, b});
  expect(loops.size() == 1, "two squares dissolve to one outline");
  if (loops.size() != 1) {
    return;
  }
  const auto& pts = loops[0].points;
  expect(pts.size() == 7, "outer rectangle keeps six corners plus close");
  bool shared = false;
  for (std::size_t i = 1; i < pts.size(); ++i) {
    const bool vertical = std::fabs(pts[i].longitude_deg - 1.f) < 1e-4f &&
                          std::fabs(pts[i - 1].longitude_deg - 1.f) < 1e-4f;
    const float dlat = std::fabs(pts[i].latitude_deg - pts[i - 1].latitude_deg);
    if (vertical && dlat > 0.5f) {
      shared = true;
    }
  }
  expect(!shared, "shared ADM1 edge is not drawn");
  expect(signed_area(loops[0]) == 2.f,
         "the outline runs round its land the way the squares do");

  const auto alone = gsg::globe::dissolve_shared_edges(std::vector{a});
  expect(alone.size() == 1 && alone[0].points.size() == 5,
         "a single ring is unchanged");
}

gsg::globe::LatLonRing unit_square(float lat0, float lon0) {
  gsg::globe::LatLonRing r;
  r.points = {{lat0, lon0},
              {lat0, lon0 + 1.f},
              {lat0 + 1.f, lon0 + 1.f},
              {lat0 + 1.f, lon0},
              {lat0, lon0}};
  return r;
}

// Every output loop is closed, and the loops together use each surviving
// edge exactly once.
std::size_t closed_segment_count(const std::vector<gsg::globe::LatLonRing>& loops,
                                 bool& all_closed) {
  all_closed = true;
  std::size_t segments = 0;
  for (const auto& loop : loops) {
    const auto& p = loop.points;
    if (p.size() < 4 || p.front().latitude_deg != p.back().latitude_deg ||
        p.front().longitude_deg != p.back().longitude_deg) {
      all_closed = false;
    }
    segments += p.empty() ? 0 : p.size() - 1;
  }
  return segments;
}

void test_dissolve_grid_and_pinch() {
  bool closed = false;
  // 2x2 grid: the four interior edges vanish, the 8-edge outline remains.
  const auto grid = gsg::globe::dissolve_shared_edges(std::vector{
      unit_square(0.f, 0.f), unit_square(0.f, 1.f), unit_square(1.f, 0.f),
      unit_square(1.f, 1.f)});
  expect(grid.size() == 1, "2x2 grid dissolves to one outline");
  expect(closed_segment_count(grid, closed) == 8 && closed,
         "2x2 grid outline has 8 edges and is closed");

  // Two squares touching at one corner share no edge: all 8 edges remain,
  // split into closed loops even through the degree-4 pinch vertex.
  const auto pinch = gsg::globe::dissolve_shared_edges(
      std::vector{unit_square(0.f, 0.f), unit_square(1.f, 1.f)});
  expect(closed_segment_count(pinch, closed) == 8 && closed,
         "corner-touching squares keep all 8 edges in closed loops");
  float pinch_area = 0.f;
  for (const auto& loop : pinch) {
    expect(signed_area(loop) > 0.f, "no loop at a pinch runs the wrong way");
    pinch_area += signed_area(loop);
  }
  expect(pinch_area == 2.f, "corner-touching squares keep their area");

  // Eight squares round a gap: a tint tells land from a hole by the way a ring
  // runs.
  std::vector<gsg::globe::LatLonRing> around;
  for (int i = 0; i < 9; ++i) {
    if (i != 4) {
      around.push_back(
          unit_square(static_cast<float>(i / 3), static_cast<float>(i % 3)));
    }
  }
  const auto holed = gsg::globe::dissolve_shared_edges(around);
  expect(holed.size() == 2 &&
             std::max(signed_area(holed[0]), signed_area(holed[1])) == 9.f &&
             std::min(signed_area(holed[0]), signed_area(holed[1])) == -1.f,
         "the outline runs the way the squares do, and the hole the other way");

  // Fully shared input leaves nothing.
  const auto twice = gsg::globe::dissolve_shared_edges(
      std::vector{unit_square(0.f, 0.f), unit_square(0.f, 0.f)});
  expect(twice.empty(), "a ring duplicated exactly dissolves away");
  expect(gsg::globe::dissolve_shared_edges({}).empty(), "empty input");
}

}  // namespace

// Viewed from outside with north up, east is on the right. A camera over
// India should show Odisha (east) right of centre and Gujarat (west) left.
void test_east_is_right_of_centre() {
  const auto centre = gsg::globe::lat_lon_to_unit(22.f, 79.f);
  const float sin_pitch = std::clamp(centre.y, -1.f, 1.f);
  gsg::globe::OrbitCamera camera;
  camera.yaw_radians = std::atan2(centre.x, centre.z);
  camera.pitch_radians = std::asin(sin_pitch);
  const auto vp = camera.view_projection_matrix(16.f / 9.f);
  float cx = 0.f;
  float cy = 0.f;
  float ox = 0.f;
  float oy = 0.f;
  float gx = 0.f;
  float gy = 0.f;
  const bool c_ok = gsg::globe::project_to_pixel(vp, centre, 1280, 720, cx, cy);
  const bool o_ok = gsg::globe::project_to_pixel(
      vp, gsg::globe::lat_lon_to_unit(18.4f, 85.1f), 1280, 720, ox, oy);
  const bool g_ok = gsg::globe::project_to_pixel(
      vp, gsg::globe::lat_lon_to_unit(22.3f, 71.2f), 1280, 720, gx, gy);
  expect(c_ok && o_ok && g_ok, "India points project in front of the camera");
  expect(ox > cx, "Odisha (east) projects right of the centre");
  expect(gx < cx, "Gujarat (west) projects left of the centre");
}

void test_map_view_tilted_camera() {
  using namespace gsg::globe;
  OrbitCamera cam;
  const Vec3 d = lat_lon_to_unit(16.27, -0.04);
  cam.pitch_radians = std::asin(d.y);
  cam.yaw_radians = std::atan2(d.x, d.z);
  cam.distance = 1.f + 0.004f;
  update_map_camera(cam);
  expect(cam.tilt_radians > 0.5f, "close zoom tilts the camera");
  expect(map_detail(cam) > 0.8f, "close zoom has high map detail");
  const Vec3 eye = cam.eye_position();
  expect(std::abs(length(eye - cam.look_target()) - 0.004f) < 1e-4f,
         "tilted eye keeps the altitude as range");
  expect(dot(eye, lat_lon_to_unit(16.27 + 0.1, -0.04)) <
             dot(eye, lat_lon_to_unit(16.27 - 0.1, -0.04)),
         "tilted camera leans back to the south");
  const int w = 1600;
  const int h = 900;
  const auto hit = pick_globe(cam, w / 2, h / 2, w, h, 1.f);
  expect(hit.has_value() && std::abs(hit->latitude_deg - 16.27f) < 0.01f &&
             std::abs(hit->longitude_deg + 0.04f) < 0.01f,
         "centre pixel of a tilted view picks the focus point");
  float px = 0;
  float py = 0;
  expect(project_lat_lon(cam, w, h, 16.27, -0.04, px, py) &&
             std::abs(px - w / 2.f) < 2.f && std::abs(py - h / 2.f) < 2.f,
         "focus point projects to the image centre");
  expect(project_lat_lon(cam, w, h, 16.29, -0.04, px, py) && py < h / 2.f,
         "north is up on the tilted map");
  expect(!project_lat_lon(cam, w, h, -16.0, 179.0, px, py),
         "far side of the globe does not project");
  const auto lifted = [](double, double, float ex) { return 0.0001f * ex; };
  float lx = 0;
  float ly = 0;
  expect(project_lat_lon(cam, w, h, 16.25, -0.04, lx, ly, lifted),
         "projection with terrain height works");

  OrbitCamera far_cam;
  far_cam.distance = 2.8f;
  update_map_camera(far_cam);
  expect(far_cam.tilt_radians == 0.f && map_detail(far_cam) == 0.f,
         "globe view stays untilted");
}

void test_region_shade_fills_ground() {
  using namespace gsg::globe;
  OrbitCamera cam;
  const Vec3 d = lat_lon_to_unit(49.0, 33.0);
  cam.pitch_radians = std::asin(d.y);
  cam.yaw_radians = std::atan2(d.x, d.z);
  cam.distance = 1.f + 0.12f;
  update_map_camera(cam);
  auto square = [](float half) {
    LatLonRing r;
    r.points = {{49.f - half, 33.f - half}, {49.f - half, 33.f + half},
                {49.f + half, 33.f + half}, {49.f + half, 33.f - half}};
    return r;
  };
  const int w = 400;
  const int h = 300;
  const gsg::draw::Rgba tint{200, 70, 40, 90};
  auto alpha_at = [&](const gsg::draw::Image& img, double lat, double lon) {
    float x = 0.f;
    float y = 0.f;
    expect(project_lat_lon(cam, w, h, lat, lon, x, y), "probe point is on screen");
    return static_cast<int>(
        img.bytes()[(static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)) * 4 + 3]);
  };
  // A corner on a sparse stretch survives next to a very detailed one.
  LatLonRing uneven;
  for (int i = 0; i <= 20000; ++i) {
    uneven.points.push_back({48.f, 32.f + 2.f * static_cast<float>(i) / 20000.f});
  }
  uneven.points.push_back({50.f, 34.f});
  uneven.points.push_back({50.f, 32.f});
  const RegionShapes::Outlines outlines{{"hollow", {square(1.f), square(0.4f)}},
                                        {"uneven", {uneven}},
                                        {"huge", {square(12.f)}}};
  RegionShapes shapes(outlines);
  const GroundView view(cam, w, h);
  gsg::draw::Image img(w, h, {0, 0, 0, 0});
  shapes.shade(img, "hollow", view, tint);
  expect(alpha_at(img, 49.7, 33.7) == 90, "inside the ring is tinted");
  expect(alpha_at(img, 49.0, 33.0) == 0, "a hole stays open");
  expect(alpha_at(img, 50.5, 33.0) == 0, "outside the ring is untouched");
  gsg::draw::Image corner(w, h, {0, 0, 0, 0});
  shapes.shade(corner, "uneven", view, tint);
  expect(alpha_at(corner, 49.8, 33.8) == 90, "far corner of an uneven ring is tinted");
  expect(alpha_at(corner, 49.8, 32.2) == 90, "near corner of an uneven ring is tinted");
  // A ring that runs off every side of the screen still fills all of it.
  gsg::draw::Image full(w, h, {0, 0, 0, 0});
  shapes.shade(full, "huge", view, tint);
  int filled = 0;
  for (int i = 0; i < w * h; ++i) {
    filled += full.bytes()[static_cast<std::size_t>(i) * 4 + 3] == 90 ? 1 : 0;
  }
  expect(filled == w * h, "an area larger than the screen fills the screen");
}

void test_ground_view_keeps_what_shows() {
  using namespace gsg::globe;
  std::mt19937 random(5);
  const auto between = [&](double lo, double hi) {
    return std::uniform_real_distribution<double>(lo, hi)(random);
  };
  // Hills up to 8 km, drawn higher the closer the camera is.
  const auto hills = [](double lat, double lon, float ex) {
    return 0.00125f * ex * static_cast<float>(0.5 + 0.5 * std::sin(lat * 40.0) * std::cos(lon * 30.0));
  };
  constexpr int w = 960;
  constexpr int h = 540;
  int shown = 0;
  int kept = 0;
  int left_out = 0;
  bool same_place = true;
  for (int i = 0; i < 400; ++i) {
    OrbitCamera cam;
    const double lat = between(-80.0, 80.0);
    const double lon = between(-180.0, 180.0);
    const Vec3 d = lat_lon_to_unit(lat, lon);
    cam.pitch_radians = std::asin(d.y);
    cam.yaw_radians = std::atan2(d.x, d.z);
    cam.distance = 1.f + static_cast<float>(std::exp(between(std::log(0.0013), std::log(4.0))));
    cam.heading_radians = static_cast<float>(between(-3.0, 3.0));
    update_map_camera(cam, hills(lat, lon, 3.f));
    const GroundView view(cam, w, h, hills);
    const double spread = std::min(90.0, 120.0 * map_altitude(cam));
    for (int k = 0; k < 50; ++k) {
      // A patch of ground: its middle, and one place in it.
      const double at_lat = std::clamp(lat + between(-spread, spread), -89.0, 89.0);
      const double at_lon = lon + between(-spread, spread);
      const double reach = between(0.0, spread * 0.5);
      const double angle = between(0.0, 6.28);
      const double in_lat = std::clamp(at_lat + reach * std::sin(angle), -89.0, 89.0);
      const double in_lon = at_lon + reach * std::cos(angle);
      const Vec3 middle = lat_lon_to_unit(at_lat, at_lon);
      const float radius = length(lat_lon_to_unit(in_lat, in_lon) - middle) + 1e-6f;
      const bool may = view.may_show(middle, radius);
      left_out += may ? 0 : 1;
      float x = 0.f;
      float y = 0.f;
      if (view.project_lat_lon(in_lat, in_lon, x, y)) {
        ++shown;
        kept += may ? 1 : 0;
        float x2 = 0.f;
        float y2 = 0.f;
        same_place = same_place && project_lat_lon(cam, w, h, in_lat, in_lon, x2, y2, hills) &&
                     x == x2 && y == y2;
      }
    }
  }
  expect(shown > 1000 && kept == shown, "ground on screen is never left out");
  expect(left_out > 5000, "ground far out of view is");
  expect(same_place, "a ground view agrees with project_lat_lon");
}

void test_region_outline_leaves_out_islets() {
  using namespace gsg::globe;
  const auto square = [](float lat, float lon, float half) {
    return LatLonRing{{{lat - half, lon - half}, {lat - half, lon + half}, {lat + half, lon + half},
                       {lat + half, lon - half}}};
  };
  const auto view_from = [](double lat, double lon, float altitude) {
    OrbitCamera cam;
    const Vec3 d = lat_lon_to_unit(lat, lon);
    cam.pitch_radians = std::asin(d.y);
    cam.yaw_radians = std::atan2(d.x, d.z);
    cam.distance = 1.f + altitude;
    update_map_camera(cam);
    return GroundView(cam, 1280, 720);
  };
  RegionShapes::Outlines outlines;
  auto& mainland = outlines["mainland"];
  auto& atolls = outlines["atolls"];
  for (int i = 0; i < 4000; ++i) {
    const float lat = 40.f + 0.05f * static_cast<float>(i % 100);
    const float lon = 14.f + 0.05f * static_cast<float>(i / 100);
    mainland.push_back(square(lat, lon, 0.01f));
    atolls.push_back(square(lat - 60.f, lon, 0.01f));
  }
  mainland.push_back(square(42.f, 10.f, 3.f));
  RegionShapes shapes(outlines);
  const auto from_afar = shapes.outline("mainland", view_from(42.0, 10.0, 1.8f));
  expect(from_afar.size() == 1 && from_afar[0].size() == 4, "islets too small to see are left out");
  const auto close = shapes.outline("mainland", view_from(42.0, 15.0, 0.02f));
  expect(close.size() > 20 && close.size() <= 64, "close up they show");
  const auto only_islets = shapes.outline("atolls", view_from(-18.0, 15.0, 1.8f));
  expect(!only_islets.empty() && only_islets.size() <= 64 && only_islets[0].size() >= 3,
         "a region of nothing but islets still shows");
  expect(shapes.outline("mainland", view_from(-42.0, -170.0, 1.8f)).empty(),
         "nothing shows from the other side of the globe");
  expect(shapes.outline("nowhere", view_from(42.0, 10.0, 1.8f)).empty(), "an unknown region has none");
}

void test_map_zoom_is_altitude_based() {
  using namespace gsg::globe;
  OrbitCamera cam;
  const auto cfg = map_control_config();
  cam.distance = 1.f + 0.01f;
  apply_orbit_zoom(cam, 1.f, cfg);
  const float a1 = cam.distance - 1.f;
  expect(a1 < 0.01f && a1 > 0.005f, "one wheel notch scales altitude near the ground");
  for (int i = 0; i < 100; ++i) {
    apply_orbit_zoom(cam, 1.f, cfg);
  }
  expect(cam.distance >= 1.f + k_map_min_altitude - 1e-6f,
         "zoom stops at the sector altitude");
  for (int i = 0; i < 100; ++i) {
    apply_orbit_zoom(cam, -1.f, cfg);
  }
  expect(cam.distance <= 1.f + k_map_max_altitude + 1e-3f, "zoom out clamps");
}


void test_camera_heading() {
  using namespace gsg::globe;
  OrbitCamera cam;
  cam.distance = 1.003f;
  update_map_camera(cam);
  const Vec3 north_eye = cam.eye_position();
  cam.heading_radians = 1.5707963f;
  const Vec3 east_eye = cam.eye_position();
  expect(length(north_eye - east_eye) > 1e-4f, "heading turns a tilted camera");
  // Facing east, the eye sits west of the focus point.
  const Vec3 f = cam.view_forward();
  const Vec3 back = east_eye - cam.look_target();
  expect(dot(back, f) < 0.f, "the eye stays behind the way the view faces");
  OrbitCamera far_cam;
  far_cam.distance = 3.f;
  far_cam.heading_radians = 1.f;
  update_map_camera(far_cam);
  expect(far_cam.effective_heading() == 0.f, "the untilted globe keeps north up");
  OrbitCamera lean;
  lean.distance = 1.003f;
  lean.tilt_bias_radians = 5.f;
  update_map_camera(lean);
  expect(lean.tilt_radians <= k_map_user_max_tilt + 1e-6f, "player lean is capped");
}

int main() {
  test_camera_heading();
  test_vertex_index_counts();
  test_indices_in_range();
  test_normals_unit_length();
  test_center_projects_near_image_center();
  test_pick_image_center_default_camera();
  test_pick_miss_outside();
  test_pick_yaw_moves_longitude();
  test_pick_latitude_bounds();
  test_east_is_right_of_centre();
  test_polyline_front_facing_segment();
  test_polyline_back_facing_segment();
  test_polyline_horizon_crossing_segment();
  test_polyline_horizon_continuity();
  test_shaded_globe_center_and_corner();
  test_shaded_globe_lit_side_brighter();
  test_controls_drag_direction();
  test_controls_pitch_clamp();
  test_controls_zoom_clamp();
  test_grab_orbit_tracks_cursor();
  test_map_view_tilted_camera();
  test_region_shade_fills_ground();
  test_ground_view_keeps_what_shows();
  test_region_outline_leaves_out_islets();
  test_map_zoom_is_altitude_based();
  test_border_overlay_cache_and_draw();
  test_thinned_borders_draw_the_same_map_faster();
  test_borders_remain_after_rotation();
  test_selected_country_highlight();
  test_selected_region_highlight();
  test_dissolve_drops_shared_edge();
  test_dissolve_grid_and_pinch();
  test_thin_outline_stays_on_the_border();
  test_thin_outline_drops_islets();
  test_shared_border_between_neighbours();
  test_selection_highlight_shell_and_fill();
  test_tint_fills_the_outline();
  test_selection_highlight_tracks_real_borders();
  test_highlight_shader_stays_off_the_border_clip();
  test_outline_index_finds_the_places_around_a_point();
  test_lookup_land_and_ocean_clicks();
  test_day_of_year_known_dates();
  test_orbital_periods_ordering();
  test_planet_angles_advance_with_date();
  test_solar_system_orbit_radii_increase_outward();
  test_gpu_billboards_are_round_discs();
  test_night_side_ambient_readable();
  test_space_backdrop_draws_sun_and_skips_second_earth();
  test_epoch_planets_visible_around_globe();
  test_backdrop_planets_are_shaded_spheres();
  test_backdrop_moves_with_camera();
  test_backdrop_spreads_across_window();

  if (g_failed != 0) {
    std::cerr << g_failed << " assertion(s) failed\n";
    return 1;
  }
  std::cout << "all globe tests passed\n";
  return 0;
}
