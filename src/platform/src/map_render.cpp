#include "map_render.hpp"

#include "gsg/draw/image.hpp"
#include "gsg/globe/map_view.hpp"
#include "gsg/globe/thin_outline.hpp"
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

std::vector<globe::LatLonRing> outline_for_globe(
    std::span<const globe::LatLonRing> outline) {
  // The lines follow the world's relief, which has a height every 10 km.
  return globe::thin_outline(outline, 200.f, 10'000.f);
}

std::vector<globe::LatLonRing> outline_for_highlight(
    std::span<const globe::LatLonRing> outline) {
  return globe::thin_outline_to(outline, k_highlight_points);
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

std::uint32_t prop_seed(const std::string& theater_id) noexcept {
  std::uint32_t h = 2166136261u;
  for (const char c : theater_id) {
    h = (h ^ static_cast<std::uint8_t>(c)) * 16777619u;
  }
  return h;
}

void scatter_real_theater_props(terrain::TerrainSet& terrain,
                                const terrain::FeatureSet* features) {
  for (auto& t : terrain.mutable_theaters()) {
    t.props = terrain::scatter_props(t, features, prop_seed(t.id));
  }
}

std::vector<render::GlobeGpuPropInstance> prop_instances(const terrain::Theater& theater,
                                                         std::uint32_t& buildings) {
  std::vector<render::GlobeGpuPropInstance> out;
  out.reserve(theater.props.size());
  buildings = 0;
  for (const auto& p : theater.props) {
    render::GlobeGpuPropInstance g;
    g.lat = static_cast<float>(p.lat);
    g.lon = static_cast<float>(p.lon);
    g.yaw = p.yaw;
    g.kind = p.kind == terrain::PropKind::Tree ? 1.f : 0.f;
    g.width_m = p.width_m;
    g.depth_m = p.depth_m;
    g.height_m = p.height_m;
    g.r = p.rgb[0] / 255.f;
    g.g = p.rgb[1] / 255.f;
    g.b = p.rgb[2] / 255.f;
    if (p.kind == terrain::PropKind::Building) {
      ++buildings;
    }
    out.push_back(g);
  }
  // scatter_props already puts buildings first; keep that order safe.
  std::stable_partition(out.begin(), out.end(),
                        [](const render::GlobeGpuPropInstance& g) { return g.kind < 0.5f; });
  return out;
}

namespace {

template <typename T>
[[nodiscard]] bool finished(const std::future<T>& job) {
  return job.valid() && job.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

}  // namespace

TheaterStream::TheaterStream(const terrain::TerrainSet& terrain,
                             const terrain::FeatureSet* features, render::GroundLoader loader)
    : terrain_(terrain), features_(features), loader_(std::move(loader)) {}

TheaterStream::~TheaterStream() {
  if (build_.valid()) {
    build_.wait();
  }
  if (load_.valid()) {
    load_.wait();
  }
}

const terrain::Theater* TheaterStream::find(double lat, double lon) const {
  // Real imagery wins wherever it covers the camera.
  for (const auto& t : terrain_.theaters()) {
    const double mlat = (t.north - t.south) / 6.0;
    const double mlon = (t.east - t.west) / 6.0;
    if (lat > t.south + mlat && lat < t.north - mlat && lon > t.west + mlon &&
        lon < t.east - mlon) {
      return &t;
    }
  }
  const std::string id = terrain::theater_cell(lat, lon).id;
  for (const auto& t : cache_) {
    if (t->id == id) {
      return t.get();
    }
  }
  return nullptr;
}

void TheaterStream::keep(std::unique_ptr<terrain::Theater> theater) {
  // Keep a few cells; never drop one that is in use.
  while (cache_.size() >= 4) {
    cache_.erase(std::find_if(cache_.begin(), cache_.end(), [this](const auto& c) {
      return c.get() != loaded_ && c.get() != loading_;
    }));
  }
  cache_.push_back(std::move(theater));
}

std::optional<render::GlobeGpuTheater> TheaterStream::update(const globe::OrbitCamera& camera,
                                                             bool wait) {
  std::optional<render::GlobeGpuTheater> arrived;
  if (finished(load_)) {
    arrived = load_.get();
    loaded_ = std::exchange(loading_, nullptr);
  }
  if (finished(build_)) {
    keep(build_.get());
  }
  shown_ = nullptr;
  if (!terrain_.loaded() || globe::map_detail(camera) < 0.45f) {
    return arrived;
  }
  double lat = 0;
  double lon = 0;
  lat_lon_of(camera.focus_direction(), lat, lon);
  const terrain::Theater* wanted = find(lat, lon);
  if (!wanted) {
    const terrain::TheaterCell cell = terrain::theater_cell(lat, lon);
    if (terrain::cell_land_fraction(terrain_, cell) < 0.04f) {
      return arrived;
    }
    if (!build_.valid()) {
      build_ = std::async(std::launch::async, [this, adm = admin_, cell] {
        terrain::SynthOptions opts;
        opts.admin = adm;
        // Close-up imagery only: the map's regions are the states themselves,
        // so the theater's lettered sectors are not fitted or named.
        auto th = std::make_unique<terrain::Theater>(
            terrain::synthesize_theater(terrain_, features_, cell, opts));
        th->props = terrain::scatter_props(*th, features_, prop_seed(th->id));
        return th;
      });
    }
    if (wait) {
      keep(build_.get());
      wanted = find(lat, lon);
    }
  }
  if (wanted && wanted != loaded_ && !load_.valid()) {
    loading_ = wanted;
    load_ = std::async(std::launch::async, [this, th = wanted] {
      const auto color = texture_mips(th->color);
      const auto height = texture_mips(th->height);
      std::uint32_t buildings = 0;
      const auto props = prop_instances(*th, buildings);
      return loader_.load_theater(
          {dxgi_format(th->color.format), th->color.width, th->color.height, color},
          {dxgi_format(th->height.format), th->height.width, th->height.height, height}, props,
          buildings);
    });
    if (wait) {
      arrived = load_.get();
      loaded_ = std::exchange(loading_, nullptr);
    }
  }
  // The last theater stays while the camera is still over it.
  if (loaded_ && (loaded_ == wanted || loaded_->contains(lat, lon))) {
    shown_ = loaded_;
  }
  return arrived;
}

namespace {

// Land patches exist below this altitude (globe units).
constexpr float k_land_patch_altitude = 0.33f;

/// State / province lines of a land patch as thick-line ribbons.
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

}  // namespace

// Box for the camera: about three altitudes across, on a power-of-two grid
// of sizes and quarter-box steps so small moves reuse the same patch.
std::optional<LandPatchStream::Box> LandPatchStream::box_around(const globe::OrbitCamera& camera) {
  const float alt = globe::map_altitude(camera);
  if (alt > k_land_patch_altitude) {
    return std::nullopt;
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
  Box box;
  box.west = clon - lon_size * 0.5;
  box.east = clon + lon_size * 0.5;
  box.south = std::max(-85.0, clat - size * 0.5);
  box.north = std::min(85.0, clat + size * 0.5);
  if (box.west < -180.0 || box.east > 180.0) {
    return std::nullopt;  // the shader's longitudes don't wrap
  }
  char buf[96];
  std::snprintf(buf, sizeof(buf), "%d:%.5f:%.5f", level, clat, clon);
  box.key = buf;
  return box;
}

LandPatchStream::~LandPatchStream() {
  if (job_.valid()) {
    job_.wait();
  }
}

std::optional<render::GlobeGpuLandPatch> LandPatchStream::update(const globe::OrbitCamera& camera,
                                                                 bool wait) {
  if (!admin_ || admin_->empty() || !terrain_.loaded()) {
    return std::nullopt;
  }
  std::optional<render::GlobeGpuLandPatch> arrived;
  const auto collect = [&] {
    if (finished(job_)) {
      arrived = job_.get();
      shown_ = std::move(next_);
    }
  };
  collect();
  const auto box = box_around(camera);
  if (!box || box->key == shown_.key) {
    return arrived;
  }
  if (!job_.valid()) {
    next_ = *box;
    job_ = std::async(std::launch::async, [this, box = *box] {
      const auto patch = terrain::make_land_patch(terrain_, *admin_, box.west, box.south, box.east,
                                                  box.north, 2048);
      std::vector<render::GlobeGpuColorVertex> vertices;
      std::vector<std::uint32_t> indices;
      build_state_lines(patch, vertices, indices);
      return loader_.load_land_patch(patch.rgba, patch.size, vertices, indices);
    });
  }
  if (wait) {
    job_.wait();
    collect();
  }
  return arrived;
}

void LandPatchStream::apply(render::GlobeGpuConstants& c,
                            const globe::OrbitCamera& camera) const noexcept {
  c.land_on = !shown_.key.empty() && globe::map_altitude(camera) <= k_land_patch_altitude;
  if (c.land_on) {
    c.land_rect[0] = static_cast<float>(shown_.west);
    c.land_rect[1] = static_cast<float>(shown_.south);
    c.land_rect[2] = static_cast<float>(shown_.east);
    c.land_rect[3] = static_cast<float>(shown_.north);
  }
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
  // No lettered sector grid: states and provinces are the regions at every
  // zoom, so their lines and names stay on all the way down.
  c.sector_alpha = 0.f;
  c.sector_line_px = 3.4f;
}

namespace {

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

}  // namespace

std::string upper_utf8(std::string_view text) { return text::to_upper(text); }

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
