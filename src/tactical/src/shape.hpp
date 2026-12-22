#pragma once

// Modelling tools for the soldiers and vehicles: smooth lofted bodies, boxes
// with real bevels, turned parts and flat-sided hulls whose edges are
// chamfered automatically. All of them write plain triangles into a Mesh.

#include "raster.hpp"

#include <functional>
#include <span>
#include <vector>

namespace gsg::tactical::gfx {

/// A placed set of axes. x is forward, y up and z to the right.
struct Frame {
  V3 o;
  V3 x{1.f, 0.f, 0.f};
  V3 y{0.f, 1.f, 0.f};
  V3 z{0.f, 0.f, 1.f};

  [[nodiscard]] V3 at(float a, float b, float c) const { return o + x * a + y * b + z * c; }
  [[nodiscard]] V3 at(V3 p) const { return at(p.x, p.y, p.z); }
  [[nodiscard]] V3 dir(V3 d) const { return x * d.x + y * d.y + z * d.z; }
  /// The same axes moved to a local point.
  [[nodiscard]] Frame moved(float a, float b, float c) const { return {at(a, b, c), x, y, z}; }
  /// Turned about its own y axis (positive swings x toward -z).
  [[nodiscard]] Frame yawed(float ang) const;
  /// Turned about its own z axis (positive lifts x toward y).
  [[nodiscard]] Frame pitched(float ang) const;
  /// Turned about its own x axis (positive tips y toward z).
  [[nodiscard]] Frame rolled(float ang) const;
};

/// Axes with x along `dir` and y as close to `up` as possible.
[[nodiscard]] Frame frame_along(V3 origin, V3 dir, V3 up);
/// Blend of two placements.
[[nodiscard]] Frame blend(const Frame& a, const Frame& b, float t);

/// One cross-section of a lofted body.
struct Ring {
  V3 c;               ///< centre
  V3 u, v;            ///< axes of the section
  float front = 0.f;  ///< radius toward +u
  float back = 0.f;   ///< radius toward -u
  float side = 0.f;   ///< radius along v
  float square = 1.f; ///< 1 = round, lower = boxier
  Col col;
};

/// Smooth skin over a grid of points. `at(row, seg)` gives the points;
/// segments wrap around. Normals come from the surface itself and point away
/// from `middle(row)`.
void skin_grid(Mesh& m, int rows, int segs, const std::function<V3(int, int)>& at,
               const std::function<V3(int)>& middle, const std::function<Col(int, int)>& col,
               Mat mat);

/// Smooth body through the sections, `sub` rows between neighbours.
void loft(Mesh& m, std::span<const Ring> rings, int segs, int sub, Mat mat,
          bool cap_start = false, bool cap_end = false);

/// Box with bevelled edges. `top` narrows the +y face.
void bevel_box(Mesh& m, const Frame& f, V3 half, float bevel, Col col, Mat mat, float top = 1.f);
/// Same, between two corners in the frame's own space.
void bevel_box(Mesh& m, const Frame& f, V3 lo, V3 hi, float bevel, Col col, Mat mat);

/// Part turned on a lathe: `profile` points are (distance along the axis,
/// radius). Edges sharper than about 35 degrees stay crisp.
struct Turn {
  float along = 0.f;
  float radius = 0.f;
};
void turned(Mesh& m, V3 origin, V3 axis, std::span<const Turn> profile, int segs, Col col, Mat mat);

/// Convex block described by the planes that cut it.
class Block {
public:
  /// Keep the side of the plane that faces away from `n`.
  Block& cut(V3 n, V3 through);
  Block& cut(V3 n, V3 through, Col col);
  /// Planes for a convex side profile (x, y), `half` wide at `y0` and
  /// `half_top` wide at `y1`.
  Block& profile(std::span<const V3> prof, float half, float half_top, float y0, float y1);
  /// Write it out with every edge chamfered by about `bevel`.
  void build(Mesh& m, float bevel, Col col, Mat mat) const;

private:
  struct Plane {
    V3 n;
    float d = 0.f;
    bool tinted = false;
    Col col;
  };
  std::vector<Plane> planes_;
};

/// Where a two-part limb bends so that it runs from `a` to `b`; the joint
/// goes toward `pole`. `b` is pulled in when it is out of reach.
[[nodiscard]] V3 bend_joint(V3 a, V3& b, float upper, float lower, V3 pole);

}  // namespace gsg::tactical::gfx
