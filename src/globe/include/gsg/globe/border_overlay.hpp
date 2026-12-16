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

/// Drop edges shared by two or more rings and stitch the rest into closed
/// loops. Shared ADM1 borders disappear; the outer (and hole) outlines remain.
/// Built once at load — not per frame.
[[nodiscard]] std::vector<LatLonRing> dissolve_shared_edges(
    std::span<const LatLonRing> rings);

/// Decimated copy for drag frames: keep every `stride`-th vertex (and endpoints).
/// Countries stay present; full geometry is used again when idle.
[[nodiscard]] BorderGeometry build_lod_border_geometry(
    const BorderGeometry& full, int stride);

/// Default interactive stride (vertices kept ≈ full / stride).
inline constexpr int k_interactive_border_stride = 48;

/// Projected border strokes. Rebuild when `BorderViewKey` changes.
struct BorderOverlayCache {
  BorderViewKey key{};
  gsg::draw::Image overlay;  ///< Transparent (a=0) clear; borders opaque.
  bool valid = false;
  /// Last rebuild time in milliseconds (for measurements / logs).
  double last_project_ms = 0.0;
  /// Reused per-thread scratch overlays (idle multi-thread path).
  std::vector<gsg::draw::Image> scratch;
  /// Reused polyline walk buffers (avoids per-ring heap traffic).
  std::vector<char> front_scratch;
  std::vector<Vec3> run_scratch;
};

/// Rebuild `cache.overlay` from `geometry` for this camera/size.
/// Continuous front-run polylines with horizon splits (no stub gaps).
/// `interactive`: thinner strokes, ring AABB cull, single-thread path,
/// faster horizon solve. Pass an LOD geometry for drag; full for idle.
void project_border_overlay(BorderOverlayCache& cache,
                            const BorderGeometry& geometry,
                            const OrbitCamera& camera, int width, int height,
                            gsg::draw::Rgba color, float radius = 1.f,
                            int stroke_width = 1, bool interactive = false);

/// Ensure cache matches camera/size; rebuild only when the view key changes.
/// Returns true if a rebuild ran (so `last_project_ms` is for this call).
bool ensure_border_overlay(BorderOverlayCache& cache,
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
