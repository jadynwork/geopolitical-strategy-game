#pragma once

// Small software 3D rasterizer for the battlefield: orthographic isometric
// camera, z-buffer, sun shadow map, baked ground ambient occlusion and
// procedural material detail. Everything is built from primitives in code;
// no image assets.

#include "gsg/draw/image.hpp"

#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

namespace gsg::tactical::gfx {

struct V3 {
  float x = 0.f, y = 0.f, z = 0.f;
};
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 normalize(V3 a) {
  const float l = length(a);
  return l > 1e-8f ? a * (1.f / l) : V3{0.f, 1.f, 0.f};
}
inline V3 lerp(V3 a, V3 b, float t) { return a + (b - a) * t; }

/// Linear-ish colour, 0..1 per channel.
struct Col {
  float r = 1.f, g = 1.f, b = 1.f;
};
inline Col operator*(Col a, float s) { return {a.r * s, a.g * s, a.b * s}; }
inline Col operator*(Col a, Col b) { return {a.r * b.r, a.g * b.g, a.b * b.b}; }
inline Col operator+(Col a, Col b) { return {a.r + b.r, a.g + b.g, a.b + b.b}; }
inline Col mix(Col a, Col b, float t) {
  return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}
inline Col rgb(int r, int g, int b) {
  return {static_cast<float>(r) / 255.f, static_cast<float>(g) / 255.f,
          static_cast<float>(b) / 255.f};
}

/// Surface families with their own procedural detail.
enum class Mat : std::uint8_t {
  Flat,
  Sand,
  Road,
  MudBrick,
  Plaster,
  Sandbag,
  Metal,      ///< corrugated: ribs along x
  MetalZ,     ///< corrugated: ribs along z
  Paint,      ///< vehicle paint
  Cloth,
  Camo,
  Skin,
  Foliage,
  Wood,
  Concrete,
  Rubber,
  Rock,
  Emissive,   ///< unlit (muzzle flash, lights)
  Brick,      ///< fired brick courses with mortar lines
  Snow,
  Water,
  Grass,      ///< ground: grass with mud showing through
  Thatch,
};

struct Vtx {
  V3 p;
  V3 n;
  Col c;
};

struct Tri {
  Vtx v[3];
  Mat mat = Mat::Flat;
  /// Drawn from both sides (thin leaves, cloth); others are back-face culled.
  bool two_sided = false;
  /// Object-space origin, so procedural detail on moving objects stays put.
  V3 origin;
};

/// Placement of a mesh part: scale, rotation about y, then translation.
struct Xf {
  V3 pos;
  float yaw = 0.f;  ///< radians
  float scale = 1.f;
  [[nodiscard]] V3 point(V3 p) const {
    const float c = std::cos(yaw);
    const float s = std::sin(yaw);
    p = p * scale;
    return {pos.x + p.x * c + p.z * s, pos.y + p.y, pos.z - p.x * s + p.z * c};
  }
  [[nodiscard]] V3 dir(V3 d) const {
    const float c = std::cos(yaw);
    const float s = std::sin(yaw);
    return {d.x * c + d.z * s, d.y, -d.x * s + d.z * c};
  }
};

class Mesh {
public:
  std::vector<Tri> tris;
  /// Built to be seen from a distance: small bevels are left sharp and round
  /// parts get fewer sides (see shape.hpp).
  bool coarse = false;

  void clear() { tris.clear(); }
  void append(const Mesh& other, const Xf& xf);
  void append(const Mesh& other) { tris.insert(tris.end(), other.tris.begin(), other.tris.end()); }
  void set_origin(V3 o) {
    for (auto& t : tris) {
      t.origin = o;
    }
  }

  /// Flat two-sided triangle.
  void tri(V3 a, V3 b, V3 c, Col col, Mat mat);
  void tri(V3 a, V3 b, V3 c, Col ca, Col cb, Col cc, Mat mat);
  /// Flat quad facing `outward` (winding fixed to match). a-b-c-d in order
  /// around the edge.
  void face(V3 a, V3 b, V3 c, V3 d, V3 outward, Col col, Mat mat);
  /// Smooth triangle from vertices with normals (winding fixed from them).
  void smooth(const Vtx& a, const Vtx& b, const Vtx& c, Mat mat);
  /// Axis-aligned box [lo, hi]; `top` colours the upper face.
  void box(V3 lo, V3 hi, Col col, Mat mat);
  void box(V3 lo, V3 hi, Col side, Col top, Mat mat);
  /// Box rotated about y by `yaw` around its centre.
  void box_rot(V3 center, V3 half, float yaw, Col col, Mat mat);
  /// Box between two points with a square cross-section (limbs, barrels).
  void beam(V3 a, V3 b, float half_w, float half_h, Col col, Mat mat);
  /// Smooth-shaded cylinder along y. `top_r` lets it taper.
  void cylinder(V3 base, float r, float top_r, float h, int segs, Col col,
                Mat mat, bool caps = true);
  /// Cylinder along an arbitrary axis (wheels, gun barrels).
  void cylinder_axis(V3 a, V3 b, float r, int segs, Col col, Mat mat,
                     bool caps = true);
  /// Smooth ellipsoid. `hemi` keeps only the upper half.
  void ellipsoid(V3 c, V3 r, int rings, int segs, Col col, Mat mat,
                 bool hemi = false);
  /// Tapered capsule between two points (limbs).
  void capsule(V3 a, V3 b, float ra, float rb, Col col, Mat mat, int segs = 8);
  /// Rounded box (superellipsoid): sandbags, cushions.
  void pillow(V3 c, V3 r, Col col, Mat mat);
};

/// Orthographic isometric camera.
struct Camera {
  float yaw = 0.70f;     ///< radians around y
  float pitch = 0.66f;   ///< radians down from horizontal
  float zoom = 62.f;     ///< pixels per world unit
  V3 target{15.f, 0.f, 15.f};
  int width = 1280;
  int height = 720;
  /// Extra screen offset (used for cached renders larger than the view).
  float off_x = 0.f;
  float off_y = 0.f;

  [[nodiscard]] V3 right() const { return {std::cos(yaw), 0.f, -std::sin(yaw)}; }
  [[nodiscard]] V3 forward() const {
    // Direction the camera looks (into the scene, downward).
    const float cp = std::cos(pitch);
    return {std::sin(yaw) * cp * -1.f, -std::sin(pitch), std::cos(yaw) * cp * -1.f};
  }
  [[nodiscard]] V3 up() const { return cross(right(), forward()); }
  /// Screen x, y (pixels) and depth (larger = farther).
  [[nodiscard]] V3 project(V3 p) const {
    const V3 d = p - target;
    const V3 r = right();
    const V3 u = up();
    const V3 f = forward();
    return {static_cast<float>(width) * 0.5f + off_x + dot(d, r) * zoom,
            static_cast<float>(height) * 0.5f + off_y - dot(d, u) * zoom,
            dot(d, f)};
  }
  /// World point on the ground plane (y = ground_y) under a screen pixel.
  [[nodiscard]] V3 unproject_ground(float sx, float sy, float ground_y = 0.f) const;
};

// Fix log item 22: a stronger key light and less fill than before (sun
// 1.22, sky 0.84, bounce 0.42), so faces in shade drop well below faces in
// sun, as in the reference art.
struct Light {
  V3 to_sun = normalize(V3{-0.55f, 0.72f, 0.42f});
  Col sun = rgb(255, 236, 204) * 1.42f;
  Col sky = rgb(150, 162, 184) * 0.70f;
  Col bounce = rgb(215, 172, 120) * 0.34f;
};

/// Depth map seen from the sun, covering the battlefield.
class ShadowMap {
public:
  void build(const std::vector<const Mesh*>& meshes, const Light& light,
             V3 lo, V3 hi, int resolution);
  /// 0 = fully shadowed, 1 = lit. Soft 4-tap.
  [[nodiscard]] float lit(V3 p) const;
  [[nodiscard]] bool ready() const { return !depth_.empty(); }

private:
  [[nodiscard]] V3 to_map(V3 p) const;
  int res_ = 0;
  V3 right_, up_, fwd_;
  V3 center_;
  float scale_ = 1.f;
  std::vector<float> depth_;
};

/// Ground-level ambient occlusion from a height field (texels per unit).
class AoField {
public:
  void build(const std::vector<float>& heights, int w, int h, float texels_per_unit,
             V3 origin);
  [[nodiscard]] float at(V3 p) const;
  [[nodiscard]] int width() const { return w_; }
  [[nodiscard]] int height() const { return h_; }
  [[nodiscard]] float texels_per_unit() const { return tpu_; }
  [[nodiscard]] V3 origin() const { return origin_; }
  [[nodiscard]] const std::vector<float>& values() const { return ao_; }

private:
  int w_ = 0, h_ = 0;
  float tpu_ = 1.f;
  V3 origin_;
  std::vector<float> ao_;
};

struct ShadeContext {
  const Light* light = nullptr;
  const ShadowMap* shadow = nullptr;
  const AoField* ao = nullptr;
};

/// Colour + depth target. Depth is camera depth (smaller = nearer).
class RenderTarget {
public:
  void resize(int w, int h);
  void clear(Col background);
  [[nodiscard]] int width() const { return w_; }
  [[nodiscard]] int height() const { return h_; }
  std::vector<float> depth;
  std::vector<Col> color;

private:
  int w_ = 0, h_ = 0;
};

/// Draw meshes into the target, shaded. Splits the target into bands across
/// threads.
void render(RenderTarget& rt, const Camera& cam,
            const std::vector<const Mesh*>& meshes, const ShadeContext& ctx,
            int threads = 0);

/// Blend a world-space polygon (triangulated) over the target with depth test
/// against what is there, no depth write. `additive` adds instead of blending.
void overlay(RenderTarget& rt, const Camera& cam, const Mesh& mesh,
             float alpha, bool additive, float depth_bias = 0.02f);

/// Darken pixels covered by `mesh` projected along the sun onto y = 0
/// (contact shadows for moving units). Each pixel darkens once.
void planar_shadow(RenderTarget& rt, const Camera& cam, const Mesh& mesh,
                   const Light& light, float strength);

/// Tone-map and grade the target into an 8-bit image.
void resolve(const RenderTarget& rt, gsg::draw::Image& out, int dst_x = 0,
             int dst_y = 0, bool vignette = true);

/// Procedural value noise in [0,1] (deterministic).
[[nodiscard]] float noise2(float x, float y);
[[nodiscard]] float fbm2(float x, float y, int octaves);
[[nodiscard]] float hash2(int x, int y);

}  // namespace gsg::tactical::gfx
