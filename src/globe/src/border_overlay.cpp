#include "gsg/globe/border_overlay.hpp"

#include "gsg/globe/raster.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <thread>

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
  // If every AABB corner is clearly back-facing, skip the ring.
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

void draw_world_polyline_vp(gsg::draw::Image& image, const OrbitCamera& camera,
                            std::span<const Vec3> points, gsg::draw::Rgba color,
                            float radius, const Mat4& vp,
                            int stroke_width) noexcept {
  if (points.size() < 2 || image.width() <= 0 || image.height() <= 0) {
    return;
  }

  const Vec3 center = camera.target;
  const Vec3 eye = camera.eye_position();
  const float thresh = radius * radius;
  const int width = stroke_width < 1 ? 1 : stroke_width;

  auto project_draw = [&](Vec3 wa, Vec3 wb) {
    float ax = 0.f;
    float ay = 0.f;
    float bx = 0.f;
    float by = 0.f;
    if (!project_to_pixel(vp, wa, image.width(), image.height(), ax, ay)) {
      return;
    }
    if (!project_to_pixel(vp, wb, image.width(), image.height(), bx, by)) {
      return;
    }
    draw_image_line_thick(image, static_cast<int>(std::lround(ax)),
                          static_cast<int>(std::lround(ay)),
                          static_cast<int>(std::lround(bx)),
                          static_cast<int>(std::lround(by)), color, width);
  };

  std::vector<char> front(points.size());
  for (std::size_t i = 0; i < points.size(); ++i) {
    front[i] = front_at(points[i], center, eye, thresh) ? 1 : 0;
  }

  std::vector<Vec3> run;
  run.reserve(64);
  auto flush_run = [&] {
    for (std::size_t i = 0; i + 1 < run.size(); ++i) {
      project_draw(run[i], run[i + 1]);
    }
    run.clear();
  };

  for (std::size_t i = 0; i + 1 < points.size(); ++i) {
    const bool fa = front[i] != 0;
    const bool fb = front[i + 1] != 0;
    if (fa && fb) {
      if (run.empty()) {
        run.push_back(points[i]);
      }
      run.push_back(points[i + 1]);
    } else if (fa && !fb) {
      if (run.empty()) {
        run.push_back(points[i]);
      }
      run.push_back(horizon_point_on_chord(points[i + 1], points[i], center,
                                           eye, radius));
      flush_run();
    } else if (!fa && fb) {
      flush_run();
      run.push_back(horizon_point_on_chord(points[i], points[i + 1], center,
                                           eye, radius));
      run.push_back(points[i + 1]);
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

void draw_world_polyline(gsg::draw::Image& image, const OrbitCamera& camera,
                         std::span<const Vec3> points, gsg::draw::Rgba color,
                         float radius) noexcept {
  if (image.width() <= 0 || image.height() <= 0) {
    return;
  }
  const float aspect = static_cast<float>(image.width()) /
                       static_cast<float>(image.height());
  const Mat4 vp = camera.view_projection_matrix(aspect);
  draw_world_polyline_vp(image, camera, points, color, radius, vp, 1);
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
    sw = 1;  // Cheaper during drag; full stroke restored when idle.
  }

  const Vec3 center = camera.target;
  const Vec3 eye = camera.eye_position();
  const float thresh = radius * radius;

  unsigned nthreads = std::thread::hardware_concurrency();
  if (nthreads < 1) {
    nthreads = 1;
  }
  if (nthreads > 8) {
    nthreads = 8;
  }

  auto draw_ring = [&](gsg::draw::Image& dest, std::size_t ring_i) {
    if (ring_i < geometry.ring_bounds.size() &&
        !ring_may_be_front(geometry.ring_bounds[ring_i], center, eye, thresh)) {
      return;
    }
    draw_world_polyline_vp(dest, camera, geometry.rings[ring_i], color, radius,
                           vp, sw);
  };

  if (nthreads == 1 || geometry.rings.size() < 32) {
    for (std::size_t i = 0; i < geometry.rings.size(); ++i) {
      draw_ring(cache.overlay, i);
    }
  } else {
    if (cache.scratch.size() < nthreads) {
      cache.scratch.resize(nthreads);
    }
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
          draw_ring(cache.scratch[t], i);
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

void ensure_border_overlay(BorderOverlayCache& cache,
                           const BorderGeometry& geometry,
                           const OrbitCamera& camera, int width, int height,
                           gsg::draw::Rgba color, float radius,
                           int stroke_width, bool interactive) {
  const BorderViewKey key =
      make_border_view_key(camera, width, height, interactive);
  if (cache.valid && cache.key.matches(key)) {
    return;
  }
  project_border_overlay(cache, geometry, camera, width, height, color, radius,
                         stroke_width, interactive);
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
