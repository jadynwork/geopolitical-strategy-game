#include "gsg/globe/border_overlay.hpp"

#include "gsg/globe/raster.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <thread>
#include <unordered_map>
#include <utility>

namespace gsg::globe {
namespace {

bool nearly_equal(float a, float b) noexcept {
  return std::fabs(a - b) <= 1e-6f;
}

constexpr float k_front_eps = 1e-4f;

float front_metric(Vec3 point, Vec3 center, Vec3 eye) noexcept {
  return dot(point - center, eye - center);
}

bool front_at(Vec3 p, Vec3 center, Vec3 eye, float thresh) noexcept {
  return front_metric(p, center, eye) >= thresh - k_front_eps;
}

bool ring_may_be_front(const RingBounds& b, Vec3 center, Vec3 eye,
                       float thresh) noexcept {
  const float xs[2] = {b.min_p.x, b.max_p.x};
  const float ys[2] = {b.min_p.y, b.max_p.y};
  const float zs[2] = {b.min_p.z, b.max_p.z};
  for (float x : xs) {
    for (float y : ys) {
      for (float z : zs) {
        if (front_at(Vec3{x, y, z}, center, eye, thresh)) {
          return true;
        }
      }
    }
  }
  return false;
}

Vec3 point_on_chord(Vec3 a, Vec3 b, float t, Vec3 center,
                    float radius) noexcept {
  const Vec3 lerped = a * (1.f - t) + b * t;
  const Vec3 from_c = lerped - center;
  const float len = length(from_c);
  if (len <= 1e-8f) {
    return center + Vec3{radius, 0.f, 0.f};
  }
  return center + from_c * (radius / len);
}

Vec3 horizon_on_chord_iters(Vec3 back, Vec3 front, Vec3 center, Vec3 eye,
                            float radius, int iters) noexcept {
  const float thresh = radius * radius;
  float lo = 0.f;
  float hi = 1.f;
  for (int i = 0; i < iters; ++i) {
    const float mid = 0.5f * (lo + hi);
    const Vec3 p = point_on_chord(back, front, mid, center, radius);
    if (front_at(p, center, eye, thresh)) {
      hi = mid;
    } else {
      lo = mid;
    }
  }
  return point_on_chord(back, front, hi, center, radius);
}

void draw_world_polyline_vp(gsg::draw::Image& image, const OrbitCamera& camera,
                            std::span<const Vec3> points, gsg::draw::Rgba color,
                            float radius, const Mat4& vp, int stroke_width,
                            int horizon_iters, std::vector<char>& front_scratch,
                            std::vector<Vec3>& run_scratch) noexcept {
  if (points.size() < 2 || image.width() <= 0 || image.height() <= 0) {
    return;
  }

  const Vec3 center = camera.target;
  const Vec3 eye = camera.eye_position();
  const float thresh = radius * radius;
  const int width = stroke_width < 1 ? 1 : stroke_width;
  const int img_w = image.width();
  const int img_h = image.height();

  auto project_draw = [&](Vec3 wa, Vec3 wb) {
    float ax = 0.f;
    float ay = 0.f;
    float bx = 0.f;
    float by = 0.f;
    if (!project_to_pixel(vp, wa, img_w, img_h, ax, ay)) {
      return;
    }
    if (!project_to_pixel(vp, wb, img_w, img_h, bx, by)) {
      return;
    }
    if (width <= 1) {
      draw_image_line(image, static_cast<int>(std::lround(ax)),
                      static_cast<int>(std::lround(ay)),
                      static_cast<int>(std::lround(bx)),
                      static_cast<int>(std::lround(by)), color);
    } else {
      draw_image_line_thick(image, static_cast<int>(std::lround(ax)),
                            static_cast<int>(std::lround(ay)),
                            static_cast<int>(std::lround(bx)),
                            static_cast<int>(std::lround(by)), color, width);
    }
  };

  front_scratch.resize(points.size());
  for (std::size_t i = 0; i < points.size(); ++i) {
    front_scratch[i] = front_at(points[i], center, eye, thresh) ? 1 : 0;
  }

  run_scratch.clear();
  if (run_scratch.capacity() < 64) {
    run_scratch.reserve(64);
  }
  auto flush_run = [&] {
    for (std::size_t i = 0; i + 1 < run_scratch.size(); ++i) {
      project_draw(run_scratch[i], run_scratch[i + 1]);
    }
    run_scratch.clear();
  };

  for (std::size_t i = 0; i + 1 < points.size(); ++i) {
    const bool fa = front_scratch[i] != 0;
    const bool fb = front_scratch[i + 1] != 0;
    if (fa && fb) {
      if (run_scratch.empty()) {
        run_scratch.push_back(points[i]);
      }
      run_scratch.push_back(points[i + 1]);
    } else if (fa && !fb) {
      if (run_scratch.empty()) {
        run_scratch.push_back(points[i]);
      }
      run_scratch.push_back(horizon_on_chord_iters(
          points[i + 1], points[i], center, eye, radius, horizon_iters));
      flush_run();
    } else if (!fa && fb) {
      flush_run();
      run_scratch.push_back(horizon_on_chord_iters(
          points[i], points[i + 1], center, eye, radius, horizon_iters));
      run_scratch.push_back(points[i + 1]);
    } else {
      flush_run();
    }
  }
  flush_run();
}

void clear_overlay(gsg::draw::Image& image) {
  auto& bytes = image.bytes();
  std::fill(bytes.begin(), bytes.end(), static_cast<std::uint8_t>(0));
}

}  // namespace

bool BorderViewKey::matches(const BorderViewKey& o) const noexcept {
  return width == o.width && height == o.height &&
         interactive == o.interactive && nearly_equal(yaw, o.yaw) &&
         nearly_equal(pitch, o.pitch) && nearly_equal(distance, o.distance) &&
         nearly_equal(fovy, o.fovy) && nearly_equal(target.x, o.target.x) &&
         nearly_equal(target.y, o.target.y) &&
         nearly_equal(target.z, o.target.z);
}

BorderViewKey make_border_view_key(const OrbitCamera& camera, int width,
                                   int height, bool interactive) noexcept {
  BorderViewKey key;
  key.width = width;
  key.height = height;
  key.yaw = camera.yaw_radians;
  key.pitch = camera.pitch_radians;
  key.distance = camera.distance;
  key.fovy = camera.fovy_radians;
  key.target = camera.target;
  key.interactive = interactive;
  return key;
}

BorderGeometry build_border_geometry(std::span<const LatLonRing> rings,
                                     float radius) {
  BorderGeometry geo;
  geo.rings.reserve(rings.size());
  geo.ring_bounds.reserve(rings.size());
  for (const auto& ring : rings) {
    std::vector<Vec3> pts;
    pts.reserve(ring.points.size());
    RingBounds bounds{};
    bool first = true;
    for (const auto& ll : ring.points) {
      const Vec3 p = lat_lon_to_point(ll, Vec3{0.f, 0.f, 0.f}, radius);
      pts.push_back(p);
      if (first) {
        bounds.min_p = bounds.max_p = p;
        first = false;
      } else {
        bounds.min_p.x = std::min(bounds.min_p.x, p.x);
        bounds.min_p.y = std::min(bounds.min_p.y, p.y);
        bounds.min_p.z = std::min(bounds.min_p.z, p.z);
        bounds.max_p.x = std::max(bounds.max_p.x, p.x);
        bounds.max_p.y = std::max(bounds.max_p.y, p.y);
        bounds.max_p.z = std::max(bounds.max_p.z, p.z);
      }
    }
    geo.vertex_count += pts.size();
    geo.ring_bounds.push_back(bounds);
    geo.rings.push_back(std::move(pts));
  }
  return geo;
}

BorderGeometry build_lod_border_geometry(const BorderGeometry& full,
                                         int stride) {
  BorderGeometry lod;
  if (stride < 1) {
    stride = 1;
  }
  lod.rings.reserve(full.rings.size());
  lod.ring_bounds.reserve(full.ring_bounds.size());
  for (std::size_t ri = 0; ri < full.rings.size(); ++ri) {
    const auto& src = full.rings[ri];
    if (src.size() < 2) {
      continue;
    }
    // Large rings use `stride`. Small rings keep ~8 samples so islands stay
    // visible without paying full vertex cost.
    int step = stride;
    if (src.size() < 64) {
      step = std::max(1, static_cast<int>(src.size()) / 8);
    }
    std::vector<Vec3> pts;
    pts.reserve((src.size() / static_cast<std::size_t>(step)) + 2);
    for (std::size_t i = 0; i < src.size();
         i += static_cast<std::size_t>(step)) {
      pts.push_back(src[i]);
    }
    const Vec3& last = src.back();
    if (pts.empty() || pts.back().x != last.x || pts.back().y != last.y ||
        pts.back().z != last.z) {
      pts.push_back(last);
    }
    // Closed ring shorter than step: force a mid sample so the stroke remains.
    if (pts.size() < 2 ||
        (pts.size() == 2 && pts[0].x == pts[1].x && pts[0].y == pts[1].y &&
         pts[0].z == pts[1].z)) {
      pts.clear();
      pts.push_back(src.front());
      pts.push_back(src[src.size() / 2]);
      if (src.back().x != pts.back().x || src.back().y != pts.back().y ||
          src.back().z != pts.back().z) {
        pts.push_back(src.back());
      }
    }
    if (pts.size() < 2) {
      continue;
    }
    lod.vertex_count += pts.size();
    if (ri < full.ring_bounds.size()) {
      lod.ring_bounds.push_back(full.ring_bounds[ri]);
    } else {
      RingBounds b{pts.front(), pts.front()};
      for (const auto& p : pts) {
        b.min_p.x = std::min(b.min_p.x, p.x);
        b.min_p.y = std::min(b.min_p.y, p.y);
        b.min_p.z = std::min(b.min_p.z, p.z);
        b.max_p.x = std::max(b.max_p.x, p.x);
        b.max_p.y = std::max(b.max_p.y, p.y);
        b.max_p.z = std::max(b.max_p.z, p.z);
      }
      lod.ring_bounds.push_back(b);
    }
    lod.rings.push_back(std::move(pts));
  }
  return lod;
}

void draw_world_polyline(gsg::draw::Image& image, const OrbitCamera& camera,
                         std::span<const Vec3> points, gsg::draw::Rgba color,
                         float radius) noexcept {
  if (image.width() <= 0 || image.height() <= 0) {
    return;
  }
  const float aspect = static_cast<float>(image.width()) /
                       static_cast<float>(image.height());
  const Mat4 vp = camera.view_projection_matrix(aspect);
  std::vector<char> front;
  std::vector<Vec3> run;
  draw_world_polyline_vp(image, camera, points, color, radius, vp, 1,
                         /*horizon_iters=*/24, front, run);
}

void project_border_overlay(BorderOverlayCache& cache,
                            const BorderGeometry& geometry,
                            const OrbitCamera& camera, int width, int height,
                            gsg::draw::Rgba color, float radius,
                            int stroke_width, bool interactive) {
  const auto t0 = std::chrono::steady_clock::now();

  cache.key = make_border_view_key(camera, width, height, interactive);
  if (cache.overlay.width() != width || cache.overlay.height() != height) {
    cache.overlay = gsg::draw::Image(width, height, gsg::draw::Rgba{0, 0, 0, 0});
  } else {
    clear_overlay(cache.overlay);
  }
  cache.valid = false;

  if (width <= 0 || height <= 0 || geometry.rings.empty()) {
    cache.valid = true;
    cache.last_project_ms = 0.0;
    return;
  }

  const float aspect = static_cast<float>(width) / static_cast<float>(height);
  const Mat4 vp = camera.view_projection_matrix(aspect);
  int sw = stroke_width < 1 ? 1 : stroke_width;
  if (interactive && sw > 1) {
    sw = 1;
  }
  // Interactive: fewer bisection steps; idle keeps the precise silhouette.
  const int horizon_iters = interactive ? 10 : 24;

  const Vec3 center = camera.target;
  const Vec3 eye = camera.eye_position();
  const float thresh = radius * radius;

  auto draw_ring = [&](gsg::draw::Image& dest, std::size_t ring_i,
                       std::vector<char>& front_buf,
                       std::vector<Vec3>& run_buf) {
    if (ring_i < geometry.ring_bounds.size() &&
        !ring_may_be_front(geometry.ring_bounds[ring_i], center, eye, thresh)) {
      return;
    }
    draw_world_polyline_vp(dest, camera, geometry.rings[ring_i], color, radius,
                           vp, sw, horizon_iters, front_buf, run_buf);
  };

  // Drag path: single thread. Multi-thread scratch clear/merge of full-frame
  // RGBA buffers was often slower than drawing the LOD set once.
  if (interactive || geometry.rings.size() < 32) {
    for (std::size_t i = 0; i < geometry.rings.size(); ++i) {
      draw_ring(cache.overlay, i, cache.front_scratch, cache.run_scratch);
    }
  } else {
    unsigned nthreads = std::thread::hardware_concurrency();
    if (nthreads < 1) {
      nthreads = 1;
    }
    if (nthreads > 8) {
      nthreads = 8;
    }

    if (cache.scratch.size() < nthreads) {
      cache.scratch.resize(nthreads);
    }
    std::vector<std::vector<char>> front_bufs(nthreads);
    std::vector<std::vector<Vec3>> run_bufs(nthreads);
    for (unsigned t = 0; t < nthreads; ++t) {
      if (cache.scratch[t].width() != width ||
          cache.scratch[t].height() != height) {
        cache.scratch[t] =
            gsg::draw::Image(width, height, gsg::draw::Rgba{0, 0, 0, 0});
      } else {
        clear_overlay(cache.scratch[t]);
      }
    }

    std::vector<std::thread> pool;
    pool.reserve(nthreads);
    const std::size_t n = geometry.rings.size();
    for (unsigned t = 0; t < nthreads; ++t) {
      pool.emplace_back([&, t] {
        const std::size_t begin = n * static_cast<std::size_t>(t) / nthreads;
        const std::size_t end =
            n * static_cast<std::size_t>(t + 1) / nthreads;
        for (std::size_t i = begin; i < end; ++i) {
          draw_ring(cache.scratch[t], i, front_bufs[t], run_bufs[t]);
        }
      });
    }
    for (auto& th : pool) {
      th.join();
    }

    auto& dst = cache.overlay.bytes();
    for (unsigned t = 0; t < nthreads; ++t) {
      const auto& src = cache.scratch[t].bytes();
      for (std::size_t i = 0; i + 3 < src.size(); i += 4) {
        if (src[i + 3] != 0) {
          dst[i] = src[i];
          dst[i + 1] = src[i + 1];
          dst[i + 2] = src[i + 2];
          dst[i + 3] = src[i + 3];
        }
      }
    }
  }

  const auto t1 = std::chrono::steady_clock::now();
  cache.last_project_ms =
      std::chrono::duration<double, std::milli>(t1 - t0).count();
  cache.valid = true;
}

bool ensure_border_overlay(BorderOverlayCache& cache,
                           const BorderGeometry& geometry,
                           const OrbitCamera& camera, int width, int height,
                           gsg::draw::Rgba color, float radius,
                           int stroke_width, bool interactive) {
  const BorderViewKey key =
      make_border_view_key(camera, width, height, interactive);
  if (cache.valid && cache.key.matches(key)) {
    return false;
  }
  project_border_overlay(cache, geometry, camera, width, height, color, radius,
                         stroke_width, interactive);
  return true;
}

namespace {

struct QPoint {
  std::int32_t lon = 0;
  std::int32_t lat = 0;
  bool operator==(const QPoint& o) const noexcept {
    return lon == o.lon && lat == o.lat;
  }
};

struct QPointHash {
  std::size_t operator()(QPoint p) const noexcept {
    const auto a = static_cast<std::uint32_t>(p.lon);
    const auto b = static_cast<std::uint32_t>(p.lat);
    return (static_cast<std::size_t>(a) * 0x9E3779B1u) ^ b;
  }
};

[[nodiscard]] QPoint quantize(LatLon p) noexcept {
  return QPoint{static_cast<std::int32_t>(std::llround(p.longitude_deg * 1.0e7)),
                static_cast<std::int32_t>(std::llround(p.latitude_deg * 1.0e7))};
}

[[nodiscard]] LatLon dequantize(QPoint p) noexcept {
  return LatLon{static_cast<float>(p.lat) * 1.0e-7f,
                static_cast<float>(p.lon) * 1.0e-7f};
}

}  // namespace

std::vector<LatLonRing> dissolve_shared_edges(std::span<const LatLonRing> rings) {
  struct EdgeKey {
    QPoint a{};
    QPoint b{};
    bool operator==(const EdgeKey& o) const noexcept { return a == o.a && b == o.b; }
  };
  struct EdgeHash {
    std::size_t operator()(const EdgeKey& e) const noexcept {
      QPointHash h;
      return h(e.a) * 0x9E3779B1u ^ h(e.b);
    }
  };

  std::unordered_map<EdgeKey, int, EdgeHash> counts;
  counts.reserve(rings.size() * 8);
  auto add_ring_edges = [&](const LatLonRing& ring) {
    if (ring.points.size() < 2) {
      return;
    }
    const std::size_t n = ring.points.size();
    const bool closed = quantize(ring.points.front()) == quantize(ring.points.back());
    const std::size_t seg = closed ? n - 1 : n;
    for (std::size_t i = 0; i < seg; ++i) {
      QPoint a = quantize(ring.points[i]);
      QPoint b = quantize(ring.points[(i + 1) % n]);
      if (a == b) {
        continue;
      }
      if (b.lon < a.lon || (b.lon == a.lon && b.lat < a.lat)) {
        std::swap(a, b);
      }
      ++counts[EdgeKey{a, b}];
    }
    // An open ring of three or more points is treated as a loop.
    if (!closed && n >= 3) {
      QPoint a = quantize(ring.points.back());
      QPoint b = quantize(ring.points.front());
      if (a != b) {
        if (b.lon < a.lon || (b.lon == a.lon && b.lat < a.lat)) {
          std::swap(a, b);
        }
        ++counts[EdgeKey{a, b}];
      }
    }
  };
  for (const auto& ring : rings) {
    add_ring_edges(ring);
  }

  std::unordered_map<QPoint, std::vector<QPoint>, QPointHash> adj;
  adj.reserve(counts.size());
  for (const auto& [edge, count] : counts) {
    if (count != 1) {
      continue;
    }
    adj[edge.a].push_back(edge.b);
    adj[edge.b].push_back(edge.a);
  }

  struct DirHash {
    std::size_t operator()(const EdgeKey& e) const noexcept { return EdgeHash{}(e); }
  };
  std::unordered_map<EdgeKey, bool, DirHash> used;
  used.reserve(adj.size() * 2);

  std::vector<LatLonRing> out;
  for (const auto& [start, neighbors] : adj) {
    for (QPoint next : neighbors) {
      EdgeKey dir{start, next};
      if (used[dir]) {
        continue;
      }
      LatLonRing loop;
      QPoint cur = start;
      QPoint nxt = next;
      QPoint began = start;
      while (!used[EdgeKey{cur, nxt}]) {
        used[EdgeKey{cur, nxt}] = true;
        used[EdgeKey{nxt, cur}] = true;
        loop.points.push_back(dequantize(cur));
        const QPoint arrived = nxt;
        QPoint step = cur;
        const auto it = adj.find(arrived);
        if (it != adj.end()) {
          for (QPoint cand : it->second) {
            if (cand == cur) {
              continue;
            }
            if (!used[EdgeKey{arrived, cand}]) {
              step = cand;
              break;
            }
            step = cand;
          }
        }
        cur = arrived;
        nxt = step;
        if (cur == began) {
          break;
        }
        if (loop.points.size() > adj.size() + 2) {
          break;
        }
      }
      if (loop.points.size() >= 3) {
        loop.points.push_back(loop.points.front());
        out.push_back(std::move(loop));
      }
    }
  }
  return out;
}

void blit_border_overlay(gsg::draw::Image& dest,
                         const gsg::draw::Image& overlay) noexcept {
  if (dest.width() != overlay.width() || dest.height() != overlay.height()) {
    return;
  }
  auto& dst = dest.bytes();
  const auto& src = overlay.bytes();
  for (std::size_t i = 0; i + 3 < src.size(); i += 4) {
    if (src[i + 3] != 0) {
      dst[i] = src[i];
      dst[i + 1] = src[i + 1];
      dst[i + 2] = src[i + 2];
      dst[i + 3] = 255;
    }
  }
}

}  // namespace gsg::globe
