#include "map_render.hpp"

#include "gsg/draw/image.hpp"
#include "gsg/globe/map_view.hpp"
#include "gsg/terrain/synth.hpp"
#include "gsg/text/raster.hpp"
#include "gsg/text/utf8.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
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
  std::vector<std::array<terrain::LatLon, 2>> edges;
  for (const auto& sector : theater.sectors) {
    edges.clear();
    if (!sector.outline.empty()) {
      edges = sector.outline;  // fitted to a state outline (see admin.hpp)
    } else {
      for (std::size_t i = 0; i < sector.ring.size(); ++i) {
        edges.push_back({sector.ring[i], sector.ring[(i + 1) % sector.ring.size()]});
      }
    }
    for (const auto& edge : edges) {
      const auto& p = edge[0];
      const auto& q = edge[1];
      auto k1 = key(p);
      auto k2 = key(q);
      if (k2 < k1) {
        std::swap(k1, k2);
      }
      if (!seen.emplace(std::make_pair(k1, k2), true).second) {
        continue;
      }
      // Split long edges so the ribbon follows the relief.
      const double span = std::max(std::abs(q.lat - p.lat), std::abs(q.lon - p.lon));
      const int steps = std::clamp(static_cast<int>(span / 0.01) + 1, 1, 8);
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

void build_thick_lines(std::span<const std::array<globe::Vec3, 2>> edges,
                       std::vector<render::GlobeGpuColorVertex>& verts,
                       std::vector<std::uint32_t>& indices) {
  verts.clear();
  indices.clear();
  verts.reserve(edges.size() * 4);
  indices.reserve(edges.size() * 6);
  for (const auto& e : edges) {
    const globe::Vec3 a = e[0];
    const globe::Vec3 b = e[1];
    const auto i0 = static_cast<std::uint32_t>(verts.size());
    verts.push_back({a.x, a.y, a.z, b.x, b.y, b.z, -1.f, 1.f, 0.f});
    verts.push_back({a.x, a.y, a.z, b.x, b.y, b.z, 1.f, 1.f, 0.f});
    verts.push_back({b.x, b.y, b.z, a.x, a.y, a.z, 1.f, -1.f, 0.f});
    verts.push_back({b.x, b.y, b.z, a.x, a.y, a.z, -1.f, -1.f, 0.f});
    indices.insert(indices.end(), {i0, i0 + 1, i0 + 2, i0, i0 + 2, i0 + 3});
  }
}

void build_admin_set(const borders::Dataset& dataset, terrain::AdminSet& out) {
  auto rings_of = [](const std::vector<borders::Ring>& rings) {
    std::vector<std::vector<terrain::LatLon>> r;
    r.reserve(rings.size());
    for (const auto& ring : rings) {
      std::vector<terrain::LatLon> pts;
      pts.reserve(ring.points.size());
      for (const auto& p : ring.points) {
        pts.push_back({p.lat, p.lon});
      }
      r.push_back(std::move(pts));
    }
    return r;
  };
  for (const auto& country : dataset.countries) {
    if (country.regions.empty()) {
      out.add(country.name, country.iso, rings_of(country.rings));
      continue;
    }
    for (const auto& region : country.regions) {
      out.add(region.name.empty() ? country.name : region.name, country.iso,
              rings_of(region.rings));
    }
  }
  out.finish();
}

void build_admin_lines(const terrain::Theater& theater,
                       std::vector<render::GlobeGpuColorVertex>& verts,
                       std::vector<std::uint32_t>& indices) {
  std::vector<std::array<globe::Vec3, 2>> edges;
  edges.reserve(theater.admin_edges.size());
  for (const auto& e : theater.admin_edges) {
    edges.push_back({globe::lat_lon_to_unit(e[0].lat, e[0].lon),
                     globe::lat_lon_to_unit(e[1].lat, e[1].lon)});
  }
  build_thick_lines(edges, verts, indices);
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

TheaterStream::TheaterStream(const terrain::TerrainSet& terrain,
                             const terrain::FeatureSet* features)
    : terrain_(terrain), features_(features) {}

TheaterStream::~TheaterStream() {
  if (job_.valid()) {
    job_.wait();
  }
}

const terrain::Theater* TheaterStream::cached(const std::string& id) const {
  for (const auto& t : cache_) {
    if (t->id == id) {
      return t.get();
    }
  }
  return nullptr;
}

void TheaterStream::collect() {
  if (!job_.valid() ||
      job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
    return;
  }
  auto t = job_.get();
  job_id_.clear();
  if (!t) {
    return;
  }
  // Keep a few cells; never drop the one on screen.
  while (cache_.size() >= 4) {
    auto it = std::find_if(cache_.begin(), cache_.end(),
                           [this](const auto& c) { return c.get() != last_; });
    if (it == cache_.end()) {
      break;
    }
    cache_.erase(it);
  }
  cache_.push_back(std::move(t));
}

const terrain::Theater* TheaterStream::update(const globe::OrbitCamera& camera,
                                              bool wait) {
  collect();
  if (!terrain_.loaded() || globe::map_detail(camera) < 0.45f) {
    return last_ = nullptr;
  }
  double lat = 0;
  double lon = 0;
  lat_lon_of(camera.focus_direction(), lat, lon);
  // Real imagery wins wherever it covers the camera.
  for (const auto& t : terrain_.theaters()) {
    const double mlat = (t.north - t.south) / 6.0;
    const double mlon = (t.east - t.west) / 6.0;
    if (lat > t.south + mlat && lat < t.north - mlat && lon > t.west + mlon &&
        lon < t.east - mlon) {
      return last_ = &t;
    }
  }
  const terrain::TheaterCell cell = terrain::theater_cell(lat, lon);
  if (const auto* hit = cached(cell.id)) {
    return last_ = hit;
  }
  if (terrain::cell_land_fraction(terrain_, cell) < 0.04f) {
    return last_ = nullptr;
  }
  if (job_id_ != cell.id && !job_.valid()) {
    job_id_ = cell.id;
    const terrain::TerrainSet* t = &terrain_;
    const terrain::FeatureSet* f = features_;
    const terrain::AdminSet* adm = admin_;
    job_ = std::async(std::launch::async, [t, f, adm, cell] {
      terrain::SynthOptions opts;
      opts.admin = adm;
      auto th = std::make_unique<terrain::Theater>(terrain::synthesize_theater(*t, f, cell, opts));
      if (adm != nullptr && !adm->empty()) {
        // Sectors follow state and country borders; name the pieces again.
        terrain::fit_sectors_to_admin(*th, *adm);
        terrain::describe_sectors(*th, *t, f);
      }
      return th;
    });
  }
  if (wait && job_.valid()) {
    job_.wait();
    collect();
    if (const auto* hit = cached(cell.id)) {
      return last_ = hit;
    }
  }
  // Keep showing the previous theater while the camera is still over it.
  if (last_ && last_->contains(lat, lon)) {
    return last_;
  }
  return last_ = nullptr;
}

namespace {

// Land patches exist below this altitude (globe units).
constexpr float k_land_patch_altitude = 0.33f;

struct PatchBox {
  std::string key;
  double west = 0, south = 0, east = 0, north = 0;
};

// Box for the camera: about three altitudes across, on a power-of-two grid
// of sizes and quarter-box steps so small moves reuse the same patch.
bool patch_box(const globe::OrbitCamera& camera, PatchBox& box) {
  const float alt = globe::map_altitude(camera);
  if (alt > k_land_patch_altitude) {
    return false;
  }
  double lat = 0;
  double lon = 0;
  lat_lon_of(camera.focus_direction(), lat, lon);
  const double km = std::clamp(static_cast<double>(alt) * 6371.0 * 3.2, 40.0, 5200.0);
  const int level = static_cast<int>(std::ceil(std::log2(km / 111.2)));
  const double size = std::ldexp(1.0, level);
  const double step = size / 4.0;
  const double clat = std::clamp(std::round(lat / step) * step, -80.0, 80.0);
  const double lon_size = size / std::max(0.2, std::cos(clat * k_rad));
  const double lstep = lon_size / 4.0;
  const double clon = std::round(lon / lstep) * lstep;
  box.west = clon - lon_size * 0.5;
  box.east = clon + lon_size * 0.5;
  box.south = std::max(-85.0, clat - size * 0.5);
  box.north = std::min(85.0, clat + size * 0.5);
  if (box.west < -180.0 || box.east > 180.0) {
    return false;  // the shader's longitudes don't wrap
  }
  char buf[96];
  std::snprintf(buf, sizeof(buf), "%d:%.5f:%.5f", level, clat, clon);
  box.key = buf;
  return true;
}

}  // namespace

LandPatchStream::~LandPatchStream() {
  if (job_.valid()) {
    job_.wait();
  }
}

const terrain::LandPatch* LandPatchStream::update(const globe::OrbitCamera& camera, bool wait) {
  if (!admin_ || admin_->empty() || !terrain_.loaded()) {
    return nullptr;
  }
  const terrain::LandPatch* fresh = nullptr;
  auto collect = [&] {
    if (job_.valid() &&
        job_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
      current_ = job_.get();
      current_key_ = job_key_;
      job_key_.clear();
      fresh = current_.get();
    }
  };
  collect();
  PatchBox box;
  if (!patch_box(camera, box) || box.key == current_key_) {
    return fresh;
  }
  if (!job_.valid() && box.key != job_key_) {
    job_key_ = box.key;
    const terrain::TerrainSet* t = &terrain_;
    const terrain::AdminSet* adm = admin_;
    job_ = std::async(std::launch::async, [t, adm, box] {
      return std::make_unique<terrain::LandPatch>(
          terrain::make_land_patch(*t, *adm, box.west, box.south, box.east, box.north, 2048));
    });
  }
  if (wait && job_.valid()) {
    job_.wait();
    collect();
  }
  return fresh;
}

void LandPatchStream::apply(render::GlobeGpuConstants& c,
                            const globe::OrbitCamera& camera) const noexcept {
  c.land_on = current_ && globe::map_altitude(camera) <= k_land_patch_altitude;
  if (c.land_on) {
    c.land_rect[0] = static_cast<float>(current_->west);
    c.land_rect[1] = static_cast<float>(current_->south);
    c.land_rect[2] = static_cast<float>(current_->east);
    c.land_rect[3] = static_cast<float>(current_->north);
  }
}

void build_state_lines(const terrain::LandPatch& patch,
                       std::vector<render::GlobeGpuColorVertex>& verts,
                       std::vector<std::uint32_t>& indices) {
  std::vector<std::array<globe::Vec3, 2>> edges;
  edges.reserve(patch.edges.size());
  for (const auto& e : patch.edges) {
    edges.push_back({globe::lat_lon_to_unit(e[0].lat, e[0].lon),
                     globe::lat_lon_to_unit(e[1].lat, e[1].lon)});
  }
  build_thick_lines(edges, verts, indices);
}

std::vector<render::GlobeGpuTextureMip> land_patch_mips(const terrain::LandPatch& p) {
  std::vector<render::GlobeGpuTextureMip> mips;
  if (p.size > 0 && p.rgba.size() >= static_cast<std::size_t>(p.size) * p.size * 4) {
    mips.push_back({p.rgba.data(), static_cast<std::size_t>(p.size) * 4, p.size});
  }
  return mips;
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
  c.sector_alpha = std::clamp((detail - 0.62f) / 0.1f, 0.f, 1.f);
  c.sector_line_px = 3.4f;
}

namespace {

/// Blend over an opaque scene (snapshots) or write straight into the
/// transparent UI overlay (game), so both look the same once composited.
void put(draw::Image& image, int x, int y, draw::Rgba c) {
  if (x < 0 || y < 0 || x >= image.width() || y >= image.height()) {
    return;
  }
  std::uint8_t* p = image.bytes().data() + (static_cast<std::size_t>(y) * image.width() + x) * 4;
  if (p[3] == 255) {
    const int a = c.a;
    p[0] = static_cast<std::uint8_t>((c.r * a + p[0] * (255 - a)) / 255);
    p[1] = static_cast<std::uint8_t>((c.g * a + p[1] * (255 - a)) / 255);
    p[2] = static_cast<std::uint8_t>((c.b * a + p[2] * (255 - a)) / 255);
  } else {
    p[0] = c.r;
    p[1] = c.g;
    p[2] = c.b;
    p[3] = c.a;
  }
}

void box(draw::Image& image, int x, int y, int w, int h, draw::Rgba fill,
         draw::Rgba edge) {
  for (int yy = y; yy < y + h; ++yy) {
    for (int xx = x; xx < x + w; ++xx) {
      const bool border = yy == y || yy == y + h - 1 || xx == x || xx == x + w - 1;
      put(image, xx, yy, border ? edge : fill);
    }
  }
}

void label(draw::Image& image, int x, int y, std::string_view text, int size,
           draw::Rgba color, bool halo = true) {
  const auto m = text::measure(text, size);
  if (m.width <= 0 || m.height <= 0) {
    return;
  }
  text::CoverageBuffer cov(m.width, m.height, 0);
  text::rasterize(text, cov, 0, 0, 255, size);
  const int x0 = x - m.width / 2;
  const int y0 = y - m.height / 2;
  if (halo) {
    // Soft dark halo so labels read on bright sand and on the dark surround.
    const draw::Rgba shadow{6, 10, 14, static_cast<std::uint8_t>(color.a * 0.55f)};
    for (const auto& d : {std::pair{1, 1}, std::pair{-1, 1}, std::pair{1, -1},
                          std::pair{-1, -1}, std::pair{0, 2}, std::pair{2, 0},
                          std::pair{-2, 0}, std::pair{0, -2}}) {
      image.blit_coverage(x0 + d.first, y0 + d.second, cov.width, cov.height,
                          cov.pixels.data(), shadow);
    }
  }
  image.blit_coverage(x0, y0, cov.width, cov.height, cov.pixels.data(), color);
  // Second pass one pixel right: a heavier, map-label weight.
  image.blit_coverage(x0 + 1, y0, cov.width, cov.height, cov.pixels.data(), color);
}

/// "SECTOR A-1" tag on a dark plate, like the edge tags of the reference map.
void tag(draw::Image& image, int x, int y, std::string_view text, std::uint8_t a) {
  const int size = 18;
  const auto m = text::measure(text, size);
  const int w = m.width + 26;
  const int h = m.height + 10;
  box(image, x - w / 2, y - h / 2, w, h,
      draw::Rgba{16, 30, 40, static_cast<std::uint8_t>(a * 0.86f)},
      draw::Rgba{120, 160, 176, static_cast<std::uint8_t>(a * 0.9f)});
  label(image, x, y, text, size, draw::Rgba{232, 238, 240, a}, false);
}

}  // namespace

void draw_sector_labels(draw::Image& image, const globe::OrbitCamera& camera,
                        const terrain::TerrainSet& terrain,
                        const terrain::Theater& theater, float alpha,
                        bool region_style) {
  if (alpha <= 0.01f) {
    return;
  }
  const globe::SurfaceHeightFn height = [&terrain](double la, double lo, float ex) {
    return terrain.displacement_units(la, lo, ex);
  };
  const auto a = static_cast<std::uint8_t>(std::clamp(alpha, 0.f, 1.f) * 255.f);
  // Label size follows the on-screen size of a sector.
  const float detail = globe::map_detail(camera);
  int size = static_cast<int>(std::lround(17.f + 11.f * std::clamp((detail - 0.7f) / 0.22f, 0.f, 1.f)));
  if (region_style) {
    size = std::max(size + 3, 21);
  }
  char last_col = 'A';
  for (const auto& s : theater.sectors) {
    last_col = std::max(last_col, s.name.empty() ? 'A' : s.name[0]);
  }
  // State / province names, under the sector labels in a warm tone.
  for (const auto& area : theater.areas) {
    float px = 0;
    float py = 0;
    if (globe::project_lat_lon(camera, image.width(), image.height(), area.label.lat,
                               area.label.lon, px, py, height)) {
      const std::string up = upper_utf8(area.name);
      label(image, static_cast<int>(px), static_cast<int>(py) + size * 2, up,
            std::max(13, size * 3 / 4), draw::Rgba{255, 214, 140, a});
    }
  }
  for (const auto& s : theater.sectors) {
    float px = 0;
    float py = 0;
    // Pieces of a sector split by a state border ("B-2b") are small: smaller
    // label, no subtitle.
    const bool piece = s.name.size() > 3;
    const int ssize = piece ? std::max(12, size * 2 / 3) : size;
    if (globe::project_lat_lon(camera, image.width(), image.height(),
                               s.label.lat, s.label.lon, px, py, height)) {
      const int lift = s.subtitle.empty() || piece ? 0 : ssize / 2;
      label(image, static_cast<int>(px), static_cast<int>(py) - lift,
            (region_style ? "SECTOR " : "Sector ") + s.name, ssize,
            draw::Rgba{240, 243, 244, a});
      if (!s.subtitle.empty() && !piece) {
        const int sub = std::max(13, size * 4 / 5);
        label(image, static_cast<int>(px), static_cast<int>(py) - lift + size,
              s.subtitle, sub, draw::Rgba{214, 220, 222, a});
      }
    }
    // Edge tags on the outer columns, at the sector's outer frame edge.
    const char col = s.name.empty() ? ' ' : s.name[0];
    if (region_style || (col != 'A' && col != last_col)) {
      continue;
    }
    const auto& ring = s.ring;
    double best = col == 'A' ? 1e9 : -1e9;
    terrain::LatLon at = s.label;
    for (std::size_t i = 0; i < ring.size(); ++i) {
      const auto& p = ring[i];
      const auto& q = ring[(i + 1) % ring.size()];
      const double mid = (p.lon + q.lon) * 0.5;
      // Frame edges are the vertical ones at the extreme longitude.
      if (std::abs(p.lon - q.lon) < 1e-9 && ((col == 'A' && mid < best) || (col != 'A' && mid > best))) {
        best = mid;
        at = {(p.lat + q.lat) * 0.5, mid};
      }
    }
    // Sit the tag just outside the frame so it never covers the label.
    const double out = (theater.east - theater.west) * 0.045;
    at.lon += col == 'A' ? -out : out;
    if (globe::project_lat_lon(camera, image.width(), image.height(), at.lat,
                               at.lon, px, py, height)) {
      std::string t = "SECTOR " + s.name;
      tag(image, static_cast<int>(px), static_cast<int>(py), t, a);
    }
  }
}

std::string upper_utf8(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  std::size_t pos = 0;
  while (pos < text.size()) {
    const std::size_t start = pos;
    char32_t cp = text::next_codepoint(text, pos);
    if (cp == text::k_replacement_char) {
      out.append(text.substr(start, pos - start));
      continue;
    }
    if (cp < 0x80) {
      out.push_back(static_cast<char>(std::toupper(static_cast<int>(cp))));
      continue;
    }
    if (cp >= 0xE0 && cp <= 0xFE && cp != 0xF7) {
      cp -= 0x20;  // à..þ -> À..Þ
    } else if (cp == 0xFF) {
      cp = 0x178;  // ÿ -> Ÿ
    } else if ((cp >= 0x100 && cp <= 0x137) || (cp >= 0x14A && cp <= 0x177)) {
      cp &= ~char32_t{1};  // pairs: upper even, lower odd
    } else if ((cp >= 0x139 && cp <= 0x148) || (cp >= 0x179 && cp <= 0x17E)) {
      if ((cp & 1u) == 0) {
        cp -= 1;  // pairs: upper odd, lower even
      }
    }
    if (cp < 0x800) {
      out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      out.append(text.substr(start, pos - start));
    }
  }
  return out;
}

void draw_state_labels(draw::Image& image, const globe::OrbitCamera& camera,
                       const terrain::TerrainSet& terrain,
                       const std::vector<StateLabel>& states,
                       std::string_view focus_id, float sector_alpha) {
  const float fade = 1.f - 0.75f * std::clamp(sector_alpha, 0.f, 1.f);
  if (states.empty() || fade <= 0.01f || image.height() <= 0) {
    return;
  }
  const globe::SurfaceHeightFn height = [&terrain](double la, double lo, float ex) {
    return terrain.loaded() ? terrain.displacement_units(la, lo, ex) : 0.f;
  };
  // Ground kilometres per pixel at the focus (45 degree field of view).
  const double km_px = 0.83 * globe::map_altitude(camera) * terrain::k_earth_radius_m / 1000.0 /
                       static_cast<double>(image.height());
  struct Item {
    const StateLabel* s;
    float x, y;
    int size;
  };
  std::vector<Item> items;
  for (const auto& st : states) {
    const double px_size = std::sqrt(std::max(st.area_km2, 1.0)) / km_px;
    if (px_size < 55.0) {
      continue;
    }
    float x = 0;
    float y = 0;
    if (!globe::project_lat_lon(camera, image.width(), image.height(), st.lat, st.lon, x, y,
                                height)) {
      continue;
    }
    const int size = static_cast<int>(std::clamp(px_size / 9.0, 12.0, 22.0));
    items.push_back({&st, x, y, size});
  }
  std::sort(items.begin(), items.end(),
            [](const Item& a, const Item& b) { return a.s->area_km2 > b.s->area_km2; });
  struct Box {
    int x0, y0, x1, y1;
  };
  // The region view's title and hint strips sit top centre: keep clear.
  std::vector<Box> taken{{image.width() / 2 - 460, 0, image.width() / 2 + 460, 84}};
  const auto a = static_cast<std::uint8_t>(fade * 255.f);
  for (const auto& it : items) {
    const std::string up = upper_utf8(it.s->name);
    const auto m = text::measure(up, it.size);
    const Box b{static_cast<int>(it.x) - m.width / 2 - 6, static_cast<int>(it.y) - m.height / 2 - 3,
                static_cast<int>(it.x) + m.width / 2 + 6, static_cast<int>(it.y) + m.height / 2 + 3};
    bool clash = false;
    for (const auto& t : taken) {
      clash = clash || (b.x0 < t.x1 && t.x0 < b.x1 && b.y0 < t.y1 && t.y0 < b.y1);
    }
    if (clash) {
      continue;
    }
    taken.push_back(b);
    const bool focus = !focus_id.empty() && it.s->id == focus_id;
    const draw::Rgba color = focus ? draw::Rgba{255, 226, 150, a} : draw::Rgba{236, 236, 228, a};
    label(image, static_cast<int>(it.x), static_cast<int>(it.y), up, it.size, color);
  }
}

}  // namespace gsg::app
