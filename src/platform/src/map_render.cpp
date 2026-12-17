#include "map_render.hpp"

#include "gsg/draw/image.hpp"
#include "gsg/globe/map_view.hpp"
#include "gsg/text/raster.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace gsg::app {
namespace {

constexpr double k_rad = 3.14159265358979323846 / 180.0;

void lat_lon_of(globe::Vec3 d, double& lat, double& lon) {
  const globe::Vec3 n = globe::normalize(d);
  lat = std::asin(std::clamp(static_cast<double>(n.y), -1.0, 1.0)) / k_rad;
  lon = std::atan2(-static_cast<double>(n.z), static_cast<double>(n.x)) / k_rad;
}

}  // namespace

std::vector<render::GlobeGpuTextureMip> texture_mips(const terrain::Texture& tex) {
  std::vector<render::GlobeGpuTextureMip> out;
  for (std::size_t i = 0; i < tex.mips.size(); ++i) {
    const auto& m = tex.mips[i];
    // GPU block-compressed mips must be at least one 4x4 block; the DDS
    // writer stops at 4 px, so every level is valid as is.
    out.push_back({tex.level_data(i), m.row_pitch, m.rows});
  }
  return out;
}

DXGI_FORMAT dxgi_format(terrain::TexFormat f) noexcept {
  return static_cast<DXGI_FORMAT>(static_cast<std::uint32_t>(f));
}

void build_sector_lines(const terrain::Theater& theater,
                        std::vector<render::GlobeGpuColorVertex>& verts,
                        std::vector<std::uint32_t>& indices) {
  verts.clear();
  indices.clear();
  // Deduplicate shared edges (quantised endpoints, either direction).
  std::map<std::pair<std::pair<long long, long long>, std::pair<long long, long long>>, bool> seen;
  auto key = [](const terrain::LatLon& p) {
    return std::make_pair(std::llround(p.lat * 1e6), std::llround(p.lon * 1e6));
  };
  auto push = [&](globe::Vec3 a, globe::Vec3 b) {
    const auto i0 = static_cast<std::uint32_t>(verts.size());
    // side (+/-1), end sign (+1 start / -1 end); see VSThick.
    verts.push_back({a.x, a.y, a.z, b.x, b.y, b.z, -1.f, 1.f, 0.f});
    verts.push_back({a.x, a.y, a.z, b.x, b.y, b.z, 1.f, 1.f, 0.f});
    verts.push_back({b.x, b.y, b.z, a.x, a.y, a.z, 1.f, -1.f, 0.f});
    verts.push_back({b.x, b.y, b.z, a.x, a.y, a.z, -1.f, -1.f, 0.f});
    indices.insert(indices.end(), {i0, i0 + 1, i0 + 2, i0, i0 + 2, i0 + 3});
  };
  for (const auto& sector : theater.sectors) {
    const auto& ring = sector.ring;
    for (std::size_t i = 0; i < ring.size(); ++i) {
      const auto& p = ring[i];
      const auto& q = ring[(i + 1) % ring.size()];
      auto k1 = key(p);
      auto k2 = key(q);
      if (k2 < k1) {
        std::swap(k1, k2);
      }
      if (!seen.emplace(std::make_pair(k1, k2), true).second) {
        continue;
      }
      // Split long edges so the ribbon follows the relief.
      const int steps = 8;
      globe::Vec3 prev = globe::lat_lon_to_unit(p.lat, p.lon);
      for (int s = 1; s <= steps; ++s) {
        const double t = static_cast<double>(s) / steps;
        const globe::Vec3 cur = globe::lat_lon_to_unit(p.lat + (q.lat - p.lat) * t,
                                                      p.lon + (q.lon - p.lon) * t);
        push(prev, cur);
        prev = cur;
      }
    }
  }
}

const terrain::Theater* theater_for_camera(const terrain::TerrainSet& terrain,
                                           const globe::OrbitCamera& camera) {
  if (globe::map_detail(camera) < 0.45f) {
    return nullptr;
  }
  double lat = 0;
  double lon = 0;
  lat_lon_of(camera.focus_direction(), lat, lon);
  return terrain.nearest_theater(lat, lon, 4.0);
}

void prepare_map_camera(globe::OrbitCamera& camera,
                        const terrain::TerrainSet* terrain) {
  double lat = 0;
  double lon = 0;
  lat_lon_of(camera.focus_direction(), lat, lon);
  float ground = 0.f;
  if (terrain && terrain->loaded()) {
    ground = terrain->displacement_units(lat, lon, globe::map_exaggeration(camera));
  }
  globe::update_map_camera(camera, ground);
}

void apply_map_constants(render::GlobeGpuConstants& c,
                         const globe::OrbitCamera& camera,
                         const terrain::TerrainSet* terrain,
                         const terrain::Theater* active) {
  double lat = 0;
  double lon = 0;
  lat_lon_of(camera.focus_direction(), lat, lon);

  const float detail = globe::map_detail(camera);
  const float ex = globe::map_exaggeration(camera);
  c.terrain_on = terrain && terrain->loaded();
  c.lift_per_metre = static_cast<float>(ex / terrain::k_earth_radius_m);
  c.detail = detail;
  // Shells sit 25-75 km up at the globe view; bring them to the ground as
  // the camera comes down (never above a close camera).
  const float alt = globe::map_altitude(camera);
  c.highlight_lift = std::clamp(alt * 0.6f, 0.002f, 1.f);
  // Hill shading: strong at the globe (10 km texels flatten slopes), mild up
  // close where the 30 m theater heights carry real slopes.
  c.relief_exaggeration = 14.f - 11.f * detail;
  c.theater_on = active != nullptr;
  if (active) {
    c.theater_rect[0] = static_cast<float>(active->west);
    c.theater_rect[1] = static_cast<float>(active->south);
    c.theater_rect[2] = static_cast<float>(active->east);
    c.theater_rect[3] = static_cast<float>(active->north);
  }
  // Dense patch under a close camera: a window a few altitudes wide, biased
  // north (the tilted camera looks north).
  c.patch_on = detail > 0.35f;
  if (c.patch_on) {
    const double span = std::clamp(static_cast<double>(alt) * 14.0 / k_rad, 0.05, 25.0);
    const double coslat = std::max(0.2, std::cos(lat * k_rad));
    const double south = std::max(-89.0, lat - span * 0.45);
    const double north = std::min(89.0, lat + span * 0.75);
    c.patch_rect[0] = static_cast<float>(lon - span * 0.6 / coslat);
    c.patch_rect[1] = static_cast<float>(south);
    c.patch_rect[2] = static_cast<float>(lon + span * 0.6 / coslat);
    c.patch_rect[3] = static_cast<float>(north);
    // The shader's longitude range is (-180, 180]; skip the patch across
    // the dateline rather than draw it wrapped.
    if (c.patch_rect[0] < -180.f || c.patch_rect[2] > 180.f) {
      c.patch_on = false;
    }
  }
  c.sector_alpha = std::clamp((detail - 0.6f) / 0.2f, 0.f, 1.f);
  c.sector_line_px = 2.5f;
}

namespace {

void label(draw::Image& image, int x, int y, std::string_view text, int size,
           draw::Rgba color) {
  const auto m = text::measure(text, size);
  if (m.width <= 0 || m.height <= 0) {
    return;
  }
  text::CoverageBuffer cov(m.width, m.height, 0);
  text::rasterize(text, cov, 0, 0, 255, size);
  const int x0 = x - m.width / 2;
  const int y0 = y - m.height / 2;
  // Soft dark halo so labels read on bright sand and on the dark surround.
  const draw::Rgba shadow{6, 10, 14, static_cast<std::uint8_t>(color.a * 0.75f)};
  for (const auto& d : {std::pair{1, 1}, std::pair{-1, 1}, std::pair{1, -1},
                        std::pair{-1, -1}, std::pair{0, 2}}) {
    image.blit_coverage(x0 + d.first, y0 + d.second, cov.width, cov.height,
                        cov.pixels.data(), shadow);
  }
  image.blit_coverage(x0, y0, cov.width, cov.height, cov.pixels.data(), color);
}

}  // namespace

void draw_sector_labels(draw::Image& image, const globe::OrbitCamera& camera,
                        const terrain::TerrainSet& terrain,
                        const terrain::Theater& theater, float alpha) {
  if (alpha <= 0.01f) {
    return;
  }
  const globe::SurfaceHeightFn height = [&terrain](double la, double lo, float ex) {
    return terrain.displacement_units(la, lo, ex);
  };
  const auto a = static_cast<std::uint8_t>(std::clamp(alpha, 0.f, 1.f) * 255.f);
  for (const auto& s : theater.sectors) {
    float px = 0;
    float py = 0;
    if (!globe::project_lat_lon(camera, image.width(), image.height(),
                                s.label.lat, s.label.lon, px, py, height)) {
      continue;
    }
    label(image, static_cast<int>(px), static_cast<int>(py),
          "Sector " + s.name, 17, draw::Rgba{238, 242, 244, a});
  }
}

}  // namespace gsg::app
