#pragma once

#include "gsg/draw/image.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/math.hpp"
#include "gsg/globe/polyline.hpp"

#include <cstddef>
#include <span>
#include <vector>

namespace gsg::globe {

/// One closed or open outline in latitude/longitude degrees.
struct LatLonRing {
  std::vector<LatLon> points;
};

struct RingBounds {
  Vec3 min_p{};
  Vec3 max_p{};
};

/// Precomputed sphere-space vertices for ADM0 (or any) outlines.
/// Built once; full imported resolution is kept — no simplification.
struct BorderGeometry {
  std::vector<std::vector<Vec3>> rings;
  std::vector<RingBounds> ring_bounds;  ///< Parallel to `rings` (AABB cull).
  /// Total input vertices (sum of ring sizes).
  std::size_t vertex_count = 0;
};

/// Camera / size fingerprint for the projected overlay cache.
struct BorderViewKey {
  int width = 0;
  int height = 0;
  float yaw = 0.f;
  float pitch = 0.f;
  float distance = 0.f;
  float fovy = 0.f;
  Vec3 target{};
  bool interactive = false;

  [[nodiscard]] bool matches(const BorderViewKey& o) const noexcept;
};

[[nodiscard]] BorderViewKey make_border_view_key(const OrbitCamera& camera,
                                                 int width, int height,
                                                 bool interactive) noexcept;

/// Convert lat/lon rings to unit-sphere (or `radius`) world points once.
[[nodiscard]] BorderGeometry build_border_geometry(
    std::span<const LatLonRing> rings, float radius = 1.f);

/// Projected border strokes. Rebuild when `BorderViewKey` changes.
struct BorderOverlayCache {
  BorderViewKey key{};
  gsg::draw::Image overlay;  ///< Transparent (a=0) clear; borders opaque.
  bool valid = false;
  /// Last rebuild time in milliseconds (for measurements / logs).
  double last_project_ms = 0.0;
  /// Reused per-thread scratch overlays (avoids realloc each project).
  std::vector<gsg::draw::Image> scratch;
};

/// Rebuild `cache.overlay` from `geometry` for this camera/size.
/// Continuous front-run polylines with horizon splits (no stub gaps).
/// `interactive`: thinner strokes + ring AABB cull for drag frames.
void project_border_overlay(BorderOverlayCache& cache,
                            const BorderGeometry& geometry,
                            const OrbitCamera& camera, int width, int height,
                            gsg::draw::Rgba color, float radius = 1.f,
                            int stroke_width = 1, bool interactive = false);

/// Ensure cache matches camera/size; rebuild only when the view key changes.
void ensure_border_overlay(BorderOverlayCache& cache,
                           const BorderGeometry& geometry,
                           const OrbitCamera& camera, int width, int height,
                           gsg::draw::Rgba color, float radius = 1.f,
                           int stroke_width = 1, bool interactive = false);

/// Copy opaque overlay pixels onto `dest` (same dimensions required).
void blit_border_overlay(gsg::draw::Image& dest,
                         const gsg::draw::Image& overlay) noexcept;

/// Draw world-space polylines with far-side hide + continuous horizon splits.
void draw_world_polyline(gsg::draw::Image& image, const OrbitCamera& camera,
                         std::span<const Vec3> points, gsg::draw::Rgba color,
                         float radius = 1.f) noexcept;

}  // namespace gsg::globe
