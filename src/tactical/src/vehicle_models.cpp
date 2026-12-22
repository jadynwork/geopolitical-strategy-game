// Fighting vehicles and gun trucks, facing +x with the ground at y = 0. Hulls
// are flat plates with broken edges, turrets turn on their rings, and running
// gear, hatches and stowage are modelled rather than painted on.

#include "models.hpp"
#include "shape.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace gsg::tactical::gfx {
namespace {

constexpr float k_pi = 3.14159265f;

const Col k_dark = rgb(36, 37, 36);
const Col k_glass = rgb(38, 50, 58);
const Col k_lamp = rgb(206, 208, 196);
const Col k_rubber = rgb(38, 38, 37);

void append_framed(Mesh& out, const Mesh& part, const Frame& f) {
  out.tris.reserve(out.tris.size() + part.tris.size());
  for (Tri t : part.tris) {
    for (auto& v : t.v) {
      v.p = f.at(v.p);
      v.n = f.dir(v.n);
    }
    out.tris.push_back(t);
  }
}

struct Paint {
  Col base;
  Col steel;   ///< tracks, exhausts, bare metal
  Col canvas;  ///< tarps and bags
  bool burnt = false;
};

Paint paint_for(const VehicleLook& look) {
  Paint p;
  p.steel = rgb(66, 62, 56);
  p.canvas = rgb(116, 108, 78);
  if (look.kind == VehicleKind::Pickup) {
    p.base = look.insurgent ? rgb(150, 60, 44) : rgb(104, 112, 76);
  } else {
    switch (look.camo) {
      case Camo::Desert: p.base = rgb(122, 118, 80); break;
      case Camo::Woodland: p.base = rgb(92, 102, 66); break;
      case Camo::Jungle: p.base = rgb(82, 98, 60); break;
      case Camo::Snow: p.base = rgb(186, 192, 188); break;
    }
    if (look.opfor) {
      p.base = p.base * Col{0.8f, 0.84f, 0.88f};
    }
  }
  if (look.destroyed) {
    p.base = mix(rgb(50, 44, 40), p.base, 0.12f);
    p.steel = rgb(78, 58, 44);
    p.canvas = rgb(44, 40, 36);
    p.burnt = true;
  }
  return p;
}

// --- shared parts ------------------------------------------------------------

/// Pressed wheel with its tyre. `out` is +1 for the right side, -1 left.
void road_wheel(Mesh& m, V3 c, float r, float half_w, float out, Col disc, bool tyre) {
  const V3 axis{0.f, 0.f, out};
  if (tyre) {
    const std::array<Turn, 7> t = {{{-half_w, r * 0.55f}, {-half_w, r * 0.9f}, {-half_w * 0.6f, r},
                                    {half_w * 0.6f, r}, {half_w, r * 0.9f}, {half_w, r * 0.68f},
                                    {half_w * 0.7f, r * 0.64f}}};
    turned(m, c, axis, t, 16, k_rubber, Mat::Rubber);
  }
  const float rim = tyre ? r * 0.66f : r * 0.72f;
  const std::array<Turn, 8> d = {{{-half_w, rim}, {half_w * 0.86f, rim}, {half_w * 0.86f, rim * 0.86f},
                                  {half_w * 0.35f, rim * 0.74f}, {half_w * 0.45f, rim * 0.42f},
                                  {half_w * 1.02f, rim * 0.36f}, {half_w * 1.12f, rim * 0.22f},
                                  {half_w * 1.12f, 0.f}}};
  turned(m, c, axis, d, 14, disc, Mat::Paint);
}

/// Point and direction along a closed track run.
struct TrackRun {
  std::vector<V3> path;
  float total = 0.f;
  std::vector<float> at;

  void arc(float cx, float cy, float r, float from, float to, int steps) {
    for (int i = 0; i <= steps; ++i) {
      const float a = from + (to - from) * static_cast<float>(i) / static_cast<float>(steps);
      path.push_back({cx + std::cos(a) * r, cy + std::sin(a) * r, 0.f});
    }
  }
  void close() {
    at.clear();
    total = 0.f;
    for (std::size_t i = 0; i < path.size(); ++i) {
      at.push_back(total);
      total += length(path[(i + 1) % path.size()] - path[i]);
    }
  }
  [[nodiscard]] Frame sample(float s) const {
    std::size_t i = 0;
    while (i + 1 < at.size() && at[i + 1] <= s) {
      ++i;
    }
    const V3 a = path[i];
    const V3 b = path[(i + 1) % path.size()];
    const float len = std::max(1e-5f, length(b - a));
    // The path runs clockwise seen from +z, so "up" is away from the wheels.
    const V3 along = (b - a) * (1.f / len);
    return frame_along(a + along * (s - at[i]), along, V3{along.y * -1.f, along.x, 0.f});
  }
};

struct TrackSpec {
  float front_x, front_y, front_r;  ///< sprocket
  float rear_x, rear_y, rear_r;     ///< idler
  float wheel_from, wheel_to, wheel_r;
  int wheels;
  float top_y;                      ///< height of the return run
  float z, half_w;
};

void track(Mesh& m, const TrackSpec& t, float side, const Paint& p) {
  TrackRun run;
  // Along the ground toward the front, up round the sprocket, back over the
  // return rollers with a little sag, and down round the idler.
  run.path.push_back({t.wheel_from - 0.04f, 0.012f, 0.f});
  run.path.push_back({t.wheel_to + 0.04f, 0.012f, 0.f});
  run.arc(t.front_x, t.front_y, t.front_r, -0.85f, k_pi * 0.5f, 6);
  const int spans = 4;
  for (int i = 1; i < spans * 2; ++i) {
    const float k = static_cast<float>(i) / static_cast<float>(spans * 2);
    const float x = t.front_x + (t.rear_x - t.front_x) * k;
    run.path.push_back({x, t.top_y - (i % 2 == 1 ? 0.014f : 0.f), 0.f});
  }
  run.arc(t.rear_x, t.rear_y, t.rear_r, k_pi * 0.5f, k_pi + 0.85f, 6);
  run.close();
  const float z = side * t.z;
  const int links = m.coarse ? 46 : 72;
  const float pitch = run.total / static_cast<float>(links);
  for (int i = 0; i < links; ++i) {
    const float s = pitch * (static_cast<float>(i) + 0.5f);
    Frame f = run.sample(s);
    f.o.z = z;
    const Col c = p.steel * (i % 2 == 0 ? 0.8f : 0.68f);
    bevel_box(m, f, {pitch * 0.44f, 0.011f, t.half_w}, 0.004f, c, Mat::Flat);
    if (!m.coarse) {
      bevel_box(m, f.moved(0.f, -0.012f, 0.f), {pitch * 0.12f, 0.007f, t.half_w * 0.94f}, 0.002f,
                p.steel * 0.95f, Mat::Flat);
    }
  }
  // Road wheels, sprocket, idler, return rollers.
  const Col disc = p.base * 0.86f;
  for (int i = 0; i < t.wheels; ++i) {
    const float x = t.wheel_from + (t.wheel_to - t.wheel_from) * static_cast<float>(i) /
                                       static_cast<float>(t.wheels - 1);
    road_wheel(m, {x, t.wheel_r + 0.022f, z}, t.wheel_r, t.half_w * 0.86f, side, disc, !p.burnt);
  }
  road_wheel(m, {t.front_x, t.front_y, z}, t.front_r * 0.86f, t.half_w * 0.82f, side, disc * 0.9f, false);
  road_wheel(m, {t.rear_x, t.rear_y, z}, t.rear_r * 0.86f, t.half_w * 0.82f, side, disc * 0.9f, false);
  for (int i = 0; i < 3; ++i) {
    const float x = t.front_x + (t.rear_x - t.front_x) * (0.25f + 0.25f * static_cast<float>(i));
    m.cylinder_axis({x, t.top_y - 0.05f, z - side * t.half_w * 0.5f}, {x, t.top_y - 0.05f, z + side * t.half_w * 0.6f},
                    0.035f, 8, disc * 0.8f, Mat::Paint);
  }
}

void hatch(Mesh& m, V3 c, float r, Col col) {
  const std::array<Turn, 5> t = {{{0.f, r * 1.08f}, {0.012f, r * 1.06f}, {0.013f, r * 0.96f}, {0.026f, r * 0.8f}, {0.028f, 0.f}}};
  turned(m, c, {0, 1, 0}, t, 14, col, Mat::Paint);
  m.beam(c + V3{-r * 0.2f, 0.03f, -r * 0.35f}, c + V3{-r * 0.2f, 0.03f, r * 0.35f}, 0.007f, 0.007f, col * 0.7f, Mat::Flat);
}

/// Vision block: a dark glass face in a small hood.
void periscope(Mesh& m, const Frame& f, Col col) {
  bevel_box(m, f, {0.018f, 0.02f, 0.026f}, 0.005f, col, Mat::Paint);
  bevel_box(m, f.moved(0.016f, 0.003f, 0.f), {0.004f, 0.012f, 0.021f}, 0.002f, k_glass, Mat::Flat);
}

void headlight(Mesh& m, V3 c, float r, Col col) {
  const std::array<Turn, 4> shell = {{{-r * 1.1f, r * 0.4f}, {-r * 0.4f, r}, {r * 0.3f, r}, {r * 0.3f, r * 0.8f}}};
  turned(m, c, {1, 0, 0}, shell, 10, col, Mat::Paint);
  const std::array<Turn, 2> glass = {{{r * 0.26f, r * 0.84f}, {r * 0.4f, 0.f}}};
  turned(m, c, {1, 0, 0}, glass, 10, k_lamp, Mat::Flat);
}

/// Rows of smoke dischargers fanned to one side.
void smoke_tubes(Mesh& m, const Frame& f, int count, float side, Col col) {
  for (int i = 0; i < count; ++i) {
    const Frame t = f.moved(static_cast<float>(i) * -0.045f, 0.f, 0.f).yawed(-side * (0.35f + 0.16f * static_cast<float>(i))).pitched(0.55f);
    m.cylinder_axis(t.at(-0.03f, 0.f, 0.f), t.at(0.05f, 0.f, 0.f), 0.017f, 8, col, Mat::Paint);
  }
}

void antenna(Mesh& m, V3 base, float h) {
  m.cylinder(base, 0.012f, 0.009f, 0.05f, 6, k_dark, Mat::Flat);
  m.beam(base + V3{0.f, 0.05f, 0.f}, base + V3{-h * 0.12f, h, 0.f}, 0.0028f, 0.0028f, k_dark, Mat::Flat);
}

void cable(Mesh& m, std::span<const V3> pts, Col col) {
  for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
    m.cylinder_axis(pts[i], pts[i + 1], 0.0095f, 6, col, Mat::Flat, false);
  }
}

void bedroll(Mesh& m, V3 a, V3 b, float r, Col col) {
  m.cylinder_axis(a, b, r, 9, col, Mat::Cloth);
  for (float t : {0.25f, 0.75f}) {
    const V3 c = lerp(a, b, t);
    const V3 d = normalize(b - a) * 0.008f;
    m.cylinder_axis(c - d, c + d, r * 1.06f, 9, col * 0.5f, Mat::Flat);
  }
}

void crate(Mesh& m, const Frame& f, V3 half, Col col) {
  bevel_box(m, f, half, 0.006f, col, Mat::Cloth);
  for (float x : {-0.62f, 0.62f}) {
    bevel_box(m, f.moved(half.x * x, 0.f, 0.f), {half.x * 0.09f, half.y * 1.04f, half.z * 1.03f}, 0.003f, col * 0.7f, Mat::Flat);
  }
}

/// Weld seam or panel gap.
void seam(Mesh& m, V3 a, V3 b, Col col) { m.beam(a, b, 0.004f, 0.004f, col * 0.68f, Mat::Flat); }

// --- BMP-2 -------------------------------------------------------------------

void bmp_hull(Mesh& m, const Paint& p) {
  const Col c = p.base;
  // Boat-shaped lower hull and the wide upper hull with its long glacis.
  const std::array<V3, 4> lower = {{{-1.2f, 0.17f, 0}, {0.82f, 0.17f, 0}, {1.22f, 0.46f, 0}, {-1.24f, 0.46f, 0}}};
  Block{}.profile(lower, 0.39f, 0.39f, 0.17f, 0.46f).build(m, 0.012f, c * 0.8f, Mat::Paint);
  const std::array<V3, 5> upper = {{{-1.27f, 0.43f, 0}, {1.16f, 0.43f, 0}, {1.33f, 0.5f, 0}, {0.5f, 0.665f, 0}, {-1.25f, 0.675f, 0}}};
  Block b;
  b.profile(upper, 0.6f, 0.55f, 0.43f, 0.67f);
  b.cut({0.5f, 0.f, 1.f}, {1.32f, 0.5f, 0.46f}).cut({0.5f, 0.f, -1.f}, {1.32f, 0.5f, -0.46f});
  b.build(m, 0.018f, c, Mat::Paint);

  for (float side : {-1.f, 1.f}) {
    TrackSpec t{1.02f, 0.3f, 0.135f, -1.08f, 0.28f, 0.13f, -0.86f, 0.76f, 0.128f, 6, 0.42f, 0.5f, 0.09f};
    track(m, t, side, p);
    // Fender, front mudguard and the slim side skirt with its slots.
    bevel_box(m, Frame{}, {-1.27f, 0.435f, side * 0.4f}, {1.12f, 0.452f, side * 0.635f}, 0.006f, c * 0.95f, Mat::Paint);
    bevel_box(m, Frame{{1.17f, 0.405f, side * 0.518f}}.pitched(-0.75f), {0.08f, 0.008f, 0.115f}, 0.004f, c * 0.95f, Mat::Paint);
    bevel_box(m, Frame{}, {-1.24f, 0.345f, side * 0.618f}, {0.98f, 0.44f, side * 0.634f}, 0.006f, c * 0.92f, Mat::Paint);
    for (int i = 0; i < 6; ++i) {
      const float x = -1.02f + 0.36f * static_cast<float>(i);
      bevel_box(m, Frame{}, {x, 0.388f, side * 0.63f}, {x + 0.2f, 0.402f, side * 0.638f}, 0.003f, c * 0.45f, Mat::Flat);
    }
    // Firing ports with their round vision blocks.
    for (int i = 0; i < 3; ++i) {
      const float x = -1.02f + 0.24f * static_cast<float>(i);
      m.cylinder_axis({x, 0.555f, side * 0.555f}, {x, 0.56f, side * 0.594f}, 0.032f, 10, c * 0.82f, Mat::Paint);
      m.cylinder_axis({x, 0.56f, side * 0.59f}, {x, 0.56f, side * 0.6f}, 0.016f, 8, k_dark, Mat::Flat);
    }
    // Stowage boxes on the fender.
    bevel_box(m, Frame{}, {0.08f, 0.452f, side * 0.575f}, {0.36f, 0.53f, side * 0.632f}, 0.012f, c * 0.9f, Mat::Paint);
    headlight(m, {0.98f, 0.63f, side * 0.4f}, 0.034f, c * 0.9f);
    m.beam({1.03f, 0.6f, side * 0.4f - 0.05f}, {1.03f, 0.68f, side * 0.4f - 0.05f}, 0.005f, 0.005f, c * 0.7f, Mat::Flat);
    m.beam({1.03f, 0.6f, side * 0.4f + 0.05f}, {1.03f, 0.68f, side * 0.4f + 0.05f}, 0.005f, 0.005f, c * 0.7f, Mat::Flat);
    m.beam({1.03f, 0.68f, side * 0.4f - 0.05f}, {1.03f, 0.68f, side * 0.4f + 0.05f}, 0.005f, 0.005f, c * 0.7f, Mat::Flat);
    // Rear doors, bulged for the fuel they carry.
    bevel_box(m, Frame{}, {-1.33f, 0.24f, side * 0.04f}, {-1.25f, 0.62f, side * 0.34f}, 0.025f, c * 0.95f, Mat::Paint);
    m.cylinder_axis({-1.35f, 0.5f, side * 0.19f}, {-1.32f, 0.5f, side * 0.19f}, 0.028f, 8, k_dark, Mat::Flat);
    bevel_box(m, Frame{}, {-1.3f, 0.53f, side * 0.47f}, {-1.26f, 0.6f, side * 0.53f}, 0.008f, rgb(140, 40, 32), Mat::Flat);
  }
  // Ribs across the glacis and the folded trim vane.
  const V3 g0{1.3f, 0.512f, 0.f};
  const V3 g1{0.52f, 0.667f, 0.f};
  for (int i = 0; i < 5; ++i) {
    const V3 q = lerp(g0, g1, 0.12f + 0.1f * static_cast<float>(i));
    m.beam({q.x, q.y, -0.44f}, {q.x, q.y, 0.44f}, 0.012f, 0.007f, c * 1.06f, Mat::Paint);
  }
  bevel_box(m, Frame{{0.72f, 0.638f, -0.02f}}.pitched(-0.196f), {0.1f, 0.009f, 0.34f}, 0.006f, c * 1.03f, Mat::Paint);
  // Driver and the soldier behind, engine cover and louvres.
  hatch(m, {0.42f, 0.67f, -0.27f}, 0.105f, c * 0.97f);
  for (int i = -1; i <= 1; ++i) {
    periscope(m, Frame{{0.55f, 0.682f, -0.27f + 0.075f * static_cast<float>(i)}}.yawed(-0.4f * static_cast<float>(i)), c * 0.9f);
  }
  bevel_box(m, Frame{}, {0.24f, 0.665f, 0.05f}, {0.56f, 0.688f, 0.48f}, 0.01f, c * 0.97f, Mat::Paint);
  for (int i = 0; i < 7; ++i) {
    const float x = 0.275f + 0.042f * static_cast<float>(i);
    bevel_box(m, Frame{{x, 0.691f, 0.265f}}.pitched(0.5f), {0.012f, 0.005f, 0.18f}, 0.002f, c * 0.72f, Mat::Paint);
  }
  bevel_box(m, Frame{}, {0.0f, 0.665f, 0.42f}, {0.2f, 0.69f, 0.53f}, 0.008f, p.steel * 0.7f, Mat::Flat);
  // Two long roof hatches over the troops.
  for (float side : {-1.f, 1.f}) {
    bevel_box(m, Frame{}, {-1.12f, 0.67f, side * 0.05f}, {-0.6f, 0.7f, side * 0.42f}, 0.014f, c * 1.02f, Mat::Paint);
    m.beam({-1.02f, 0.708f, side * 0.4f}, {-0.94f, 0.708f, side * 0.4f}, 0.008f, 0.008f, c * 0.65f, Mat::Flat);
    m.beam({-0.76f, 0.708f, side * 0.4f}, {-0.68f, 0.708f, side * 0.4f}, 0.008f, 0.008f, c * 0.65f, Mat::Flat);
    periscope(m, Frame{{-0.56f, 0.69f, side * 0.45f}}.yawed(-side * k_pi * 0.5f), c * 0.9f);
  }
  if (!p.burnt) {
    // Ditching log across the back, tow cable down the left side, a tarp.
    m.cylinder_axis({-1.4f, 0.56f, -0.5f}, {-1.4f, 0.56f, 0.5f}, 0.042f, 9, rgb(104, 82, 56), Mat::Wood);
    const std::array<V3, 6> tow = {{{0.9f, 0.6f, -0.52f}, {0.55f, 0.655f, -0.545f}, {0.0f, 0.68f, -0.52f},
                                    {-0.5f, 0.685f, -0.5f}, {-1.1f, 0.68f, -0.505f}, {-1.2f, 0.66f, -0.42f}}};
    cable(m, tow, p.steel);
    bedroll(m, {-1.19f, 0.715f, -0.3f}, {-1.19f, 0.715f, 0.22f}, 0.042f, p.canvas);
  }
}

void bmp_turret(Mesh& m, const Paint& p, float recoil) {
  const Col c = p.base * 1.02f;
  const std::array<Turn, 7> shell = {{{0.f, 0.4f}, {0.012f, 0.425f}, {0.05f, 0.42f}, {0.155f, 0.315f}, {0.178f, 0.285f}, {0.188f, 0.25f}, {0.19f, 0.f}}};
  turned(m, {0, 0, 0}, {0, 1, 0}, shell, 24, c, Mat::Paint);
  // Mantlet and the long thin cannon with its muzzle brake.
  bevel_box(m, Frame{{0.355f, 0.1f, 0.f}}, {0.07f, 0.055f, 0.075f}, 0.018f, c * 0.95f, Mat::Paint);
  const Frame g = Frame{{0.4f - recoil * 0.05f, 0.105f, 0.f}}.pitched(0.035f);
  const std::array<Turn, 10> gun = {{{0.f, 0.034f}, {0.12f, 0.03f}, {0.13f, 0.021f}, {0.36f, 0.018f}, {0.37f, 0.0145f}, {0.86f, 0.0135f}, {0.865f, 0.021f}, {0.93f, 0.021f}, {0.935f, 0.014f}, {0.935f, 0.f}}};
  turned(m, g.o, g.x, gun, 10, k_dark * 1.2f, Mat::Flat);
  m.cylinder_axis(g.at(0.f, 0.f, 0.055f), g.at(0.16f, 0.f, 0.055f), 0.009f, 6, k_dark, Mat::Flat);
  // Commander's cupola with searchlight, gunner's hatch, sights.
  const std::array<Turn, 4> cupola = {{{0.f, 0.125f}, {0.04f, 0.12f}, {0.046f, 0.1f}, {0.046f, 0.f}}};
  turned(m, {-0.04f, 0.183f, 0.145f}, {0, 1, 0}, cupola, 14, c * 0.96f, Mat::Paint);
  hatch(m, {-0.055f, 0.228f, 0.145f}, 0.09f, c);
  hatch(m, {-0.02f, 0.187f, -0.145f}, 0.1f, c);
  for (int i = -1; i <= 1; ++i) {
    periscope(m, Frame{{0.085f, 0.215f, 0.145f + 0.065f * static_cast<float>(i)}}.yawed(-0.45f * static_cast<float>(i)), c * 0.9f);
  }
  headlight(m, {0.14f, 0.27f, 0.145f}, 0.036f, c * 0.8f);
  bevel_box(m, Frame{{0.17f, 0.205f, -0.13f}}, {0.045f, 0.03f, 0.04f}, 0.01f, c * 0.92f, Mat::Paint);
  bevel_box(m, Frame{{0.214f, 0.21f, -0.13f}}, {0.004f, 0.018f, 0.028f}, 0.002f, k_glass, Mat::Flat);
  if (!p.burnt) {
    // Missile tube on its roof post.
    m.beam({-0.03f, 0.19f, 0.f}, {-0.03f, 0.27f, 0.f}, 0.018f, 0.018f, c * 0.75f, Mat::Paint);
    const std::array<Turn, 8> tube = {{{0.f, 0.f}, {0.f, 0.036f}, {0.03f, 0.036f}, {0.04f, 0.029f}, {0.36f, 0.029f}, {0.37f, 0.036f}, {0.4f, 0.036f}, {0.4f, 0.f}}};
    turned(m, {-0.22f, 0.295f, 0.f}, {1.f, 0.05f, 0.f}, tube, 10, rgb(92, 96, 62), Mat::Flat);
    antenna(m, {-0.24f, 0.17f, -0.16f}, 0.62f);
    bevel_box(m, Frame{{-0.33f, 0.11f, 0.f}}, {0.055f, 0.045f, 0.17f}, 0.02f, p.canvas, Mat::Cloth);
  }
  for (float side : {-1.f, 1.f}) {
    smoke_tubes(m, Frame{{0.2f, 0.12f, side * 0.33f}}, 3, side, c * 0.85f);
  }
}

// --- BTR-60 ------------------------------------------------------------------

void btr_hull(Mesh& m, const Paint& p) {
  const Col c = p.base;
  // Lower half flares out over the wheels, upper half leans back in.
  const std::array<V3, 5> lower = {{{-1.16f, 0.25f, 0}, {0.8f, 0.25f, 0}, {1.26f, 0.44f, 0}, {1.3f, 0.52f, 0}, {-1.3f, 0.52f, 0}}};
  Block{}.profile(lower, 0.33f, 0.5f, 0.25f, 0.52f).cut({0.55f, 0.f, 1.f}, {1.3f, 0.5f, 0.3f}).cut({0.55f, 0.f, -1.f}, {1.3f, 0.5f, -0.3f}).build(m, 0.014f, c * 0.86f, Mat::Paint);
  const std::array<V3, 6> upper = {{{-1.3f, 0.52f, 0}, {1.3f, 0.52f, 0}, {1.27f, 0.565f, 0}, {0.88f, 0.68f, 0}, {0.68f, 0.81f, 0}, {-1.14f, 0.81f, 0}}};
  Block{}.profile(upper, 0.5f, 0.355f, 0.52f, 0.81f).cut({0.55f, 0.1f, 1.f}, {1.3f, 0.52f, 0.3f}).cut({0.55f, 0.1f, -1.f}, {1.3f, 0.52f, -0.3f}).build(m, 0.018f, c, Mat::Paint);
  // Rubbing strake where the halves meet.
  for (float side : {-1.f, 1.f}) {
    m.beam({-1.28f, 0.52f, side * 0.5f}, {0.98f, 0.52f, side * 0.5f}, 0.011f, 0.011f, c * 0.8f, Mat::Paint);
    for (float x : {-0.88f, -0.4f, 0.2f, 0.68f}) {
      // Dark well, arched lip, then the wheel.
      m.cylinder_axis({x, 0.24f, side * 0.36f}, {x, 0.24f, side * 0.452f}, 0.235f, 16, k_dark * 0.6f, Mat::Flat);
      for (int k = 0; k < 7; ++k) {
        const float a0 = 0.25f + (k_pi - 0.5f) * static_cast<float>(k) / 7.f;
        const float a1 = 0.25f + (k_pi - 0.5f) * static_cast<float>(k + 1) / 7.f;
        m.beam({x + std::cos(a0) * 0.245f, 0.24f + std::sin(a0) * 0.245f, side * 0.488f},
               {x + std::cos(a1) * 0.245f, 0.24f + std::sin(a1) * 0.245f, side * 0.488f}, 0.045f, 0.008f, c * 0.9f, Mat::Paint);
      }
      road_wheel(m, {x, p.burnt ? 0.15f : 0.205f, side * 0.475f}, 0.205f, 0.072f, side, c * 0.82f, !p.burnt);
      if (!p.burnt) {
        // Tread blocks.
        const int lugs = m.coarse ? 12 : 20;
        for (int k = 0; k < lugs; ++k) {
          const float a = 2.f * k_pi * static_cast<float>(k) / static_cast<float>(lugs);
          const V3 d{std::cos(a), std::sin(a), 0.f};
          const Frame f = frame_along(V3{x, 0.205f, side * 0.475f} + d * 0.203f, {-d.y, d.x, 0.f}, d);
          bevel_box(m, f, {0.017f, 0.007f, 0.062f}, 0.003f, k_rubber * 0.85f, Mat::Rubber);
        }
      }
    }
    // Side hatch, firing ports, stowage, exhaust.
    const float slope = 0.5f;  // how far the upper side leans in per unit up
    auto on_side = [&](float x, float y, float off) {
      return V3{x, y, side * (0.5f - slope * (y - 0.52f) + off)};
    };
    const Frame plate = Frame{on_side(-0.1f, 0.655f, 0.003f)}.rolled(-side * 0.46f);
    bevel_box(m, plate, {0.13f, 0.095f, 0.012f}, 0.008f, c * 0.97f, Mat::Paint);
    for (float x : {-0.76f, -0.46f, 0.3f}) {
      const V3 q = on_side(x, 0.655f, 0.f);
      m.cylinder_axis(q, q + V3{0.f, 0.008f, side * 0.02f}, 0.03f, 10, c * 0.8f, Mat::Paint);
      m.cylinder_axis(q + V3{0.f, 0.007f, side * 0.018f}, q + V3{0.f, 0.009f, side * 0.023f}, 0.014f, 8, k_dark, Mat::Flat);
    }
    const V3 ex = on_side(-1.0f, 0.6f, 0.05f);
    m.cylinder_axis({-1.22f, ex.y, ex.z}, {-0.82f, ex.y, ex.z}, 0.042f, 10, p.steel, Mat::Flat);
    m.cylinder_axis({-1.34f, ex.y, ex.z}, {-1.2f, ex.y, ex.z}, 0.018f, 8, k_dark, Mat::Flat);
    // Windscreen openings with their armoured flaps propped up.
    const Frame w = Frame{{0.788f, 0.745f, side * 0.17f}}.pitched(-k_pi * 0.5f + 0.98f);
    bevel_box(m, w.moved(0.f, 0.012f, 0.f), {0.058f, 0.005f, 0.115f}, 0.003f, k_glass, Mat::Flat);
    bevel_box(m, Frame{{0.735f, 0.835f, side * 0.17f}}.pitched(0.25f), {0.075f, 0.008f, 0.125f}, 0.006f, c, Mat::Paint);
    headlight(m, {1.12f, 0.655f, side * 0.3f}, 0.042f, c * 0.92f);
    headlight(m, {1.15f, 0.64f, side * 0.2f}, 0.028f, c * 0.92f);
    m.beam({1.28f, 0.4f, side * 0.2f}, {1.34f, 0.4f, side * 0.2f}, 0.014f, 0.02f, p.steel, Mat::Flat);
    hatch(m, {0.5f, 0.812f, side * 0.18f}, 0.09f, c * 0.97f);
  }
  // Trim vane folded on the nose, roof hatches, engine deck.
  bevel_box(m, Frame{{1.06f, 0.632f, 0.f}}.pitched(-0.287f), {0.11f, 0.009f, 0.18f}, 0.006f, c * 1.04f, Mat::Paint);
  for (float side : {-1.f, 1.f}) {
    bevel_box(m, Frame{}, {-0.44f, 0.812f, side * 0.03f}, {-0.14f, 0.832f, side * 0.29f}, 0.009f, c * 1.02f, Mat::Paint);
    m.beam({-0.36f, 0.838f, side * 0.24f}, {-0.24f, 0.838f, side * 0.24f}, 0.007f, 0.007f, c * 0.65f, Mat::Flat);
  }
  bevel_box(m, Frame{}, {-1.08f, 0.812f, -0.3f}, {-0.56f, 0.828f, 0.3f}, 0.008f, c * 0.96f, Mat::Paint);
  for (int i = 0; i < 9; ++i) {
    const float x = -1.03f + 0.05f * static_cast<float>(i);
    bevel_box(m, Frame{{x, 0.832f, -0.13f}}.pitched(0.5f), {0.014f, 0.005f, 0.12f}, 0.002f, c * 0.72f, Mat::Paint);
    bevel_box(m, Frame{{x, 0.832f, 0.15f}}.pitched(0.5f), {0.014f, 0.005f, 0.12f}, 0.002f, c * 0.72f, Mat::Paint);
  }
  if (!p.burnt) {
    antenna(m, {0.66f, 0.8f, -0.32f}, 0.7f);
    bedroll(m, {-0.5f, 0.87f, -0.3f}, {-0.5f, 0.87f, 0.3f}, 0.044f, p.canvas);
    crate(m, Frame{{-0.86f, 0.872f, 0.02f}}.yawed(0.12f), {0.12f, 0.042f, 0.08f}, rgb(92, 88, 58));
    const std::array<V3, 5> tow = {{{1.0f, 0.56f, 0.44f}, {0.7f, 0.6f, 0.475f}, {0.1f, 0.585f, 0.485f}, {-0.5f, 0.6f, 0.48f}, {-0.72f, 0.57f, 0.49f}}};
    cable(m, tow, p.steel);
  }
}

void btr_turret(Mesh& m, const Paint& p, float recoil) {
  const Col c = p.base * 1.02f;
  const std::array<Turn, 6> shell = {{{0.f, 0.205f}, {0.012f, 0.215f}, {0.035f, 0.212f}, {0.15f, 0.135f}, {0.162f, 0.12f}, {0.164f, 0.f}}};
  turned(m, {0, 0, 0}, {0, 1, 0}, shell, 20, c, Mat::Paint);
  bevel_box(m, Frame{{0.17f, 0.085f, 0.f}}, {0.05f, 0.04f, 0.06f}, 0.014f, c * 0.92f, Mat::Paint);
  const Frame g = Frame{{0.2f - recoil * 0.04f, 0.09f, 0.f}}.pitched(0.04f);
  const std::array<Turn, 8> gun = {{{0.f, 0.028f}, {0.05f, 0.027f}, {0.055f, 0.019f}, {0.34f, 0.018f}, {0.345f, 0.013f}, {0.6f, 0.012f}, {0.66f, 0.019f}, {0.66f, 0.f}}};
  turned(m, g.o, g.x, gun, 9, k_dark * 1.2f, Mat::Flat);
  m.cylinder_axis(g.at(0.f, 0.f, 0.045f), g.at(0.2f, 0.f, 0.045f), 0.0085f, 6, k_dark, Mat::Flat);
  bevel_box(m, Frame{{0.07f, 0.17f, -0.07f}}, {0.03f, 0.022f, 0.025f}, 0.007f, c * 0.9f, Mat::Paint);
  bevel_box(m, Frame{{0.098f, 0.173f, -0.07f}}, {0.004f, 0.013f, 0.017f}, 0.002f, k_glass, Mat::Flat);
  headlight(m, {0.1f, 0.185f, 0.06f}, 0.03f, c * 0.8f);
}

// --- T-72 --------------------------------------------------------------------

void tank_hull(Mesh& m, const Paint& p) {
  const Col c = p.base;
  const std::array<V3, 6> body = {{{-1.2f, 0.15f, 0}, {0.94f, 0.15f, 0}, {1.26f, 0.35f, 0}, {1.24f, 0.375f, 0}, {0.74f, 0.515f, 0}, {-1.3f, 0.51f, 0}}};
  Block{}.profile(body, 0.4f, 0.4f, 0.15f, 0.51f).build(m, 0.014f, c * 0.95f, Mat::Paint);
  // Raised engine deck.
  const std::array<V3, 4> deck = {{{-1.32f, 0.5f, 0}, {-0.38f, 0.5f, 0}, {-0.42f, 0.535f, 0}, {-1.29f, 0.555f, 0}}};
  Block{}.profile(deck, 0.42f, 0.4f, 0.5f, 0.55f).build(m, 0.01f, c, Mat::Paint);
  for (int i = 0; i < 3; ++i) {
    const float x = -1.16f + 0.2f * static_cast<float>(i);
    bevel_box(m, Frame{{x, 0.553f - 0.006f * static_cast<float>(i), 0.f}}, {0.08f, 0.006f, 0.33f}, 0.003f, c * 0.62f, Mat::Flat);
    for (int k = 0; k < 4; ++k) {
      bevel_box(m, Frame{{x - 0.06f + 0.04f * static_cast<float>(k), 0.561f - 0.006f * static_cast<float>(i), 0.f}}, {0.006f, 0.004f, 0.32f}, 0.001f, c * 0.95f, Mat::Paint);
    }
  }
  for (float side : {-1.f, 1.f}) {
    TrackSpec t{1.02f, 0.29f, 0.115f, -1.12f, 0.29f, 0.13f, -0.86f, 0.78f, 0.142f, 6, 0.4f, 0.52f, 0.105f};
    track(m, t, side, p);
    // Fender with stowage bins and fuel cells.
    bevel_box(m, Frame{}, {-1.32f, 0.44f, side * 0.4f}, {1.02f, 0.46f, side * 0.665f}, 0.006f, c, Mat::Paint);
    bevel_box(m, Frame{{1.09f, 0.41f, side * 0.533f}}.pitched(-0.65f), {0.09f, 0.008f, 0.13f}, 0.004f, c * 0.96f, Mat::Paint);
    for (int i = 0; i < 4; ++i) {
      const float x = -1.22f + 0.4f * static_cast<float>(i);
      bevel_box(m, Frame{}, {x, 0.46f, side * 0.445f}, {x + 0.37f, 0.535f, side * 0.65f}, 0.018f, c * (i % 2 == 0 ? 0.97f : 1.02f), Mat::Paint);
      m.beam({x + 0.1f, 0.54f, side * 0.46f}, {x + 0.1f, 0.54f, side * 0.64f}, 0.008f, 0.004f, c * 0.6f, Mat::Flat);
      m.beam({x + 0.27f, 0.54f, side * 0.46f}, {x + 0.27f, 0.54f, side * 0.64f}, 0.008f, 0.004f, c * 0.6f, Mat::Flat);
    }
    // Rubber skirt in panels; armour blocks over the front half.
    for (int i = 0; i < 6; ++i) {
      const float x = -1.24f + 0.37f * static_cast<float>(i);
      if (p.burnt && i % 3 == 1) {
        continue;
      }
      bevel_box(m, Frame{}, {x, 0.215f, side * 0.655f}, {x + 0.355f, 0.445f, side * 0.672f}, 0.007f, i < 3 ? k_rubber * 1.5f : c * 0.9f, i < 3 ? Mat::Rubber : Mat::Paint);
      if (i >= 3) {
        for (int k = 0; k < 2; ++k) {
          bevel_box(m, Frame{}, {x + 0.015f + 0.17f * static_cast<float>(k), 0.25f, side * 0.672f}, {x + 0.165f + 0.17f * static_cast<float>(k), 0.425f, side * 0.7f}, 0.01f, c * 0.98f, Mat::Paint);
        }
      }
    }
    headlight(m, {1.02f, 0.5f, side * 0.31f}, 0.036f, c * 0.9f);
    m.beam({1.06f, 0.5f, side * 0.31f - 0.05f}, {1.0f, 0.555f, side * 0.31f}, 0.005f, 0.005f, c * 0.7f, Mat::Flat);
    m.beam({1.06f, 0.5f, side * 0.31f + 0.05f}, {1.0f, 0.555f, side * 0.31f}, 0.005f, 0.005f, c * 0.7f, Mat::Flat);
    // Fuel drums on the back.
    if (!p.burnt) {
      const V3 a{-1.42f, 0.5f, side * 0.05f};
      const V3 b{-1.42f, 0.5f, side * 0.45f};
      m.cylinder_axis(a, b, 0.095f, 14, c * 0.94f, Mat::Paint);
      for (float k : {0.2f, 0.8f}) {
        const V3 q = lerp(a, b, k);
        m.cylinder_axis(q - V3{0, 0, 0.008f}, q + V3{0, 0, 0.008f}, 0.099f, 14, c * 0.62f, Mat::Flat);
      }
    }
  }
  // Reactive armour bricks on the glacis.
  const V3 g0{1.2f, 0.387f, 0.f};
  const V3 g1{0.78f, 0.505f, 0.f};
  for (int row = 0; row < 3; ++row) {
    const V3 q = lerp(g0, g1, 0.14f + 0.28f * static_cast<float>(row));
    for (int i = 0; i < 6; ++i) {
      const float z = -0.31f + 0.124f * static_cast<float>(i);
      if (p.burnt && (i + row) % 3 == 0) {
        continue;
      }
      bevel_box(m, Frame{{q.x, q.y + 0.018f, z}}.pitched(-0.274f), {0.054f, 0.02f, 0.056f}, 0.009f, c * (0.96f + 0.05f * static_cast<float>((i + row) % 2)), Mat::Paint);
    }
  }
  hatch(m, {0.64f, 0.515f, 0.f}, 0.085f, c);
  periscope(m, Frame{{0.75f, 0.53f, 0.f}}, c * 0.9f);
  if (!p.burnt) {
    m.cylinder_axis({-1.36f, 0.33f, -0.42f}, {-1.36f, 0.33f, 0.42f}, 0.042f, 9, rgb(104, 82, 56), Mat::Wood);
    const std::array<V3, 5> tow = {{{0.7f, 0.53f, -0.4f}, {0.3f, 0.55f, -0.425f}, {-0.2f, 0.55f, -0.43f}, {-0.7f, 0.55f, -0.425f}, {-1.2f, 0.565f, -0.4f}}};
    cable(m, tow, p.steel);
  }
}

void tank_turret(Mesh& m, const Paint& p, float recoil) {
  const Col c = p.base * 1.02f;
  const Frame f;
  // Cast dome: widest just above the ring, flat on top.
  auto ring = [&](float y, float front, float back, float side, float x) {
    return Ring{{x, y, 0.f}, f.x, f.z, front, back, side, 0.94f, c};
  };
  const std::array<Ring, 7> dome = {{ring(-0.004f, 0.4f, 0.4f, 0.4f, 0.f), ring(0.03f, 0.47f, 0.44f, 0.455f, 0.f),
                                     ring(0.09f, 0.47f, 0.44f, 0.445f, 0.f), ring(0.15f, 0.4f, 0.4f, 0.38f, 0.f),
                                     ring(0.195f, 0.28f, 0.31f, 0.28f, 0.f), ring(0.212f, 0.15f, 0.18f, 0.16f, 0.f),
                                     ring(0.215f, 0.02f, 0.02f, 0.02f, 0.f)}};
  loft(m, dome, 24, 2, Mat::Paint);
  // Wedge of armour bricks round the front.
  for (float side : {-1.f, 1.f}) {
    for (int i = 0; i < 5; ++i) {
      if (p.burnt && i % 2 == 1) {
        continue;
      }
      const float a = side * (0.3f + 0.24f * static_cast<float>(i));
      const Frame b = Frame{{std::cos(a) * 0.49f, 0.105f, std::sin(a) * 0.485f}}.yawed(-a).pitched(0.45f);
      bevel_box(m, b, {0.026f, 0.066f, 0.054f}, 0.011f, c * (0.95f + 0.05f * static_cast<float>(i % 2)), Mat::Paint);
      const Frame t = Frame{{std::cos(a) * 0.37f, 0.19f, std::sin(a) * 0.36f}}.yawed(-a).pitched(-0.35f);
      bevel_box(m, t, {0.05f, 0.016f, 0.042f}, 0.008f, c * (1.f - 0.04f * static_cast<float>(i % 2)), Mat::Paint);
    }
    smoke_tubes(m, Frame{{0.05f, 0.12f, side * 0.45f}}, 4, side, c * 0.82f);
  }
  // Mantlet, 125 mm gun with sleeve bands and bore evacuator.
  bevel_box(m, Frame{{0.46f, 0.1f, 0.f}}, {0.07f, 0.065f, 0.085f}, 0.022f, c * 0.92f, Mat::Paint);
  const Frame g = Frame{{0.5f - recoil * 0.09f, 0.105f, 0.f}}.pitched(0.03f);
  const std::array<Turn, 16> gun = {{{0.f, 0.05f}, {0.05f, 0.046f}, {0.06f, 0.034f}, {0.3f, 0.033f}, {0.31f, 0.036f}, {0.33f, 0.036f},
                                     {0.34f, 0.032f}, {0.54f, 0.031f}, {0.555f, 0.045f}, {0.7f, 0.045f}, {0.715f, 0.03f}, {0.9f, 0.029f},
                                     {0.905f, 0.033f}, {0.925f, 0.033f}, {1.16f, 0.027f}, {1.16f, 0.f}}};
  turned(m, g.o, g.x, gun, 14, c * 0.86f, Mat::Paint);
  m.cylinder_axis(g.at(1.158f, 0.f, 0.f), g.at(1.164f, 0.f, 0.f), 0.019f, 10, k_dark * 0.5f, Mat::Flat);
  // Infra-red light beside the gun, cupola with heavy machine gun.
  headlight(m, {0.44f, 0.18f, 0.14f}, 0.05f, c * 0.8f);
  const std::array<Turn, 4> cupola = {{{0.f, 0.13f}, {0.045f, 0.125f}, {0.052f, 0.105f}, {0.052f, 0.f}}};
  turned(m, {-0.06f, 0.2f, 0.16f}, {0, 1, 0}, cupola, 14, c * 0.96f, Mat::Paint);
  hatch(m, {-0.08f, 0.25f, 0.16f}, 0.092f, c);
  hatch(m, {-0.04f, 0.212f, -0.16f}, 0.1f, c);
  for (int i = -1; i <= 1; ++i) {
    periscope(m, Frame{{0.065f, 0.24f, 0.16f + 0.065f * static_cast<float>(i)}}.yawed(-0.45f * static_cast<float>(i)), c * 0.9f);
  }
  bevel_box(m, Frame{{0.2f, 0.215f, -0.15f}}, {0.05f, 0.035f, 0.045f}, 0.01f, c * 0.92f, Mat::Paint);
  bevel_box(m, Frame{{0.25f, 0.22f, -0.15f}}, {0.004f, 0.02f, 0.03f}, 0.002f, k_glass, Mat::Flat);
  if (!p.burnt) {
    const Frame w = Frame{{0.0f, 0.335f, 0.16f}}.pitched(0.06f);
    m.beam({-0.02f, 0.25f, 0.16f}, {-0.02f, 0.33f, 0.16f}, 0.012f, 0.012f, k_dark, Mat::Flat);
    bevel_box(m, w, {0.08f, 0.02f, 0.016f}, 0.006f, k_dark * 1.2f, Mat::Flat);
    m.cylinder_axis(w.at(0.08f, 0.002f, 0.f), w.at(0.34f, 0.002f, 0.f), 0.0085f, 7, k_dark, Mat::Flat);
    bevel_box(m, w.moved(0.f, -0.012f, 0.038f), {0.035f, 0.03f, 0.02f}, 0.005f, rgb(80, 86, 56), Mat::Flat);
    antenna(m, {-0.3f, 0.17f, 0.2f}, 0.68f);
    // Stowage on the turret rear: bins, snorkel tube, rolled tarp.
    bevel_box(m, Frame{{-0.42f, 0.1f, 0.16f}}.yawed(0.35f), {0.06f, 0.06f, 0.13f}, 0.016f, c * 0.96f, Mat::Paint);
    bevel_box(m, Frame{{-0.42f, 0.1f, -0.16f}}.yawed(-0.35f), {0.06f, 0.06f, 0.13f}, 0.016f, c * 0.96f, Mat::Paint);
    m.cylinder_axis({-0.5f, 0.17f, -0.34f}, {-0.5f, 0.17f, 0.34f}, 0.045f, 10, c * 0.9f, Mat::Paint);
    bedroll(m, {-0.4f, 0.2f, -0.24f}, {-0.4f, 0.2f, 0.2f}, 0.038f, p.canvas);
  }
}

// --- pickup ------------------------------------------------------------------

void pickup_body(Mesh& m, const Paint& p, const VehicleLook& look) {
  const Col c = p.base;
  const Col cab = p.burnt ? c : look.insurgent ? mix(c, rgb(206, 196, 176), look.seed % 2 == 0 ? 0.85f : 0.f) : c;
  // Chassis rails.
  for (float z : {-0.2f, 0.2f}) {
    m.beam({-0.98f, 0.2f, z}, {0.95f, 0.2f, z}, 0.03f, 0.03f, k_dark, Mat::Flat);
  }
  // Nose: bonnet falling away to the front, narrower at the top.
  const std::array<V3, 6> nose = {{{0.36f, 0.2f, 0}, {1.02f, 0.2f, 0}, {1.05f, 0.3f, 0}, {1.02f, 0.45f, 0}, {0.94f, 0.485f, 0}, {0.36f, 0.525f, 0}}};
  Block{}.profile(nose, 0.385f, 0.35f, 0.2f, 0.52f).cut({0.8f, 0.f, 1.f}, {1.03f, 0.3f, 0.32f}).cut({0.8f, 0.f, -1.f}, {1.03f, 0.3f, -0.32f}).build(m, 0.04f, c, Mat::Paint);
  // Doors and cab floor, then the glasshouse.
  const std::array<V3, 4> doors = {{{-0.24f, 0.2f, 0}, {0.42f, 0.2f, 0}, {0.42f, 0.525f, 0}, {-0.24f, 0.525f, 0}}};
  Block{}.profile(doors, 0.388f, 0.372f, 0.2f, 0.52f).build(m, 0.02f, c, Mat::Paint);
  const std::array<V3, 4> glass = {{{-0.225f, 0.515f, 0}, {0.43f, 0.515f, 0}, {0.185f, 0.765f, 0}, {-0.19f, 0.775f, 0}}};
  Block{}.profile(glass, 0.368f, 0.305f, 0.515f, 0.77f).build(m, 0.045f, cab, Mat::Paint);
  bevel_box(m, Frame{}, {-0.17f, 0.768f, -0.27f}, {0.16f, 0.782f, 0.27f}, 0.007f, cab * 1.02f, Mat::Paint);
  const Col pane = p.burnt ? rgb(18, 17, 17) : k_glass;
  {
    const V3 n = normalize(V3{0.25f, 0.245f, 0.f});
    m.face({0.392f, 0.562f, -0.315f}, {0.392f, 0.562f, 0.315f}, {0.232f, 0.725f, 0.272f}, {0.232f, 0.725f, -0.272f}, n, pane, Mat::Flat);
    for (auto it = m.tris.end() - 2; it != m.tris.end(); ++it) {
      for (auto& v : it->v) {
        v.p = v.p + n * 0.006f;
      }
    }
    m.face({-0.223f, 0.57f, -0.28f}, {-0.223f, 0.57f, 0.28f}, {-0.201f, 0.73f, 0.24f}, {-0.201f, 0.73f, -0.24f}, {-1.f, 0.1f, 0.f}, pane, Mat::Flat);
  }
  for (float side : {-1.f, 1.f}) {
    auto lean = [&](float x, float y) { return V3{x, y, side * (0.368f - 0.247f * (y - 0.515f) + 0.004f)}; };
    const V3 n = normalize(V3{0.f, 0.247f, side});
    m.face(lean(0.09f, 0.55f), lean(0.35f, 0.55f), lean(0.185f, 0.725f), lean(0.09f, 0.725f), n, pane, Mat::Flat);
    m.face(lean(-0.17f, 0.55f), lean(0.06f, 0.55f), lean(0.06f, 0.725f), lean(-0.155f, 0.725f), n, pane, Mat::Flat);
    // Door gaps, handle, mirror, step.
    seam(m, {0.415f, 0.24f, side * 0.386f}, {0.4f, 0.52f, side * 0.373f}, c);
    seam(m, {0.075f, 0.24f, side * 0.386f}, {0.075f, 0.52f, side * 0.373f}, c);
    seam(m, {-0.2f, 0.24f, side * 0.386f}, {-0.2f, 0.52f, side * 0.373f}, c);
    m.beam({0.1f, 0.44f, side * 0.382f}, {0.15f, 0.44f, side * 0.382f}, 0.006f, 0.008f, k_dark, Mat::Flat);
    if (!p.burnt) {
      m.beam({0.35f, 0.545f, side * 0.36f}, {0.36f, 0.57f, side * 0.42f}, 0.006f, 0.006f, k_dark, Mat::Flat);
      bevel_box(m, Frame{{0.36f, 0.585f, side * 0.435f}}, {0.012f, 0.035f, 0.024f}, 0.006f, k_dark, Mat::Flat);
    }
    m.beam({-0.18f, 0.19f, side * 0.39f}, {0.36f, 0.19f, side * 0.39f}, 0.02f, 0.012f, k_dark, Mat::Flat);
    // Wheels under flared arches.
    for (float x : {-0.62f, 0.68f}) {
      m.cylinder_axis({x, 0.185f, side * 0.26f}, {x, 0.2f, side * 0.392f}, 0.2f, 18, k_dark * 0.5f, Mat::Flat);
      for (int k = 0; k < 8; ++k) {
        const float a0 = -0.05f + (k_pi + 0.1f) * static_cast<float>(k) / 8.f;
        const float a1 = -0.05f + (k_pi + 0.1f) * static_cast<float>(k + 1) / 8.f;
        m.beam({x + std::cos(a0) * 0.205f, 0.2f + std::sin(a0) * 0.205f, side * 0.39f},
               {x + std::cos(a1) * 0.205f, 0.2f + std::sin(a1) * 0.205f, side * 0.39f}, 0.024f, 0.011f, c * 0.8f, Mat::Paint);
      }
      road_wheel(m, {x, p.burnt ? 0.115f : 0.162f, side * 0.35f}, 0.162f, 0.055f, side, p.burnt ? p.steel : rgb(150, 148, 140), !p.burnt);
    }
    // Bed side with ribs and a top rail.
    bevel_box(m, Frame{}, {-1.03f, 0.27f, side * 0.355f}, {-0.255f, 0.51f, side * 0.39f}, 0.012f, c, Mat::Paint);
    m.beam({-1.03f, 0.515f, side * 0.373f}, {-0.255f, 0.515f, side * 0.373f}, 0.022f, 0.01f, c * 0.92f, Mat::Paint);
    for (int k = 0; k < 4; ++k) {
      const float x = -0.95f + 0.2f * static_cast<float>(k);
      m.beam({x, 0.3f, side * 0.352f}, {x, 0.5f, side * 0.352f}, 0.008f, 0.012f, c * 0.8f, Mat::Paint);
    }
    // Lamps.
    bevel_box(m, Frame{{1.005f, 0.4f, side * 0.265f}}.yawed(-side * 0.25f), {0.028f, 0.032f, 0.055f}, 0.008f, p.burnt ? k_dark : k_lamp, Mat::Flat);
    bevel_box(m, Frame{{-1.035f, 0.4f, side * 0.35f}}, {0.012f, 0.05f, 0.022f}, 0.004f, p.burnt ? k_dark : rgb(160, 36, 28), Mat::Flat);
  }
  // Bed floor, headboard, tailgate.
  bevel_box(m, Frame{}, {-1.02f, 0.25f, -0.37f}, {-0.24f, 0.29f, 0.37f}, 0.008f, c * 0.62f, Mat::Paint);
  bevel_box(m, Frame{}, {-0.28f, 0.28f, -0.37f}, {-0.25f, 0.53f, 0.37f}, 0.008f, c * 0.95f, Mat::Paint);
  bevel_box(m, Frame{}, {-1.045f, 0.27f, -0.36f}, {-1.015f, 0.5f, 0.36f}, 0.01f, c, Mat::Paint);
  // Grille, bumpers with bull bar.
  bevel_box(m, Frame{}, {1.0f, 0.345f, -0.2f}, {1.042f, 0.44f, 0.2f}, 0.008f, k_dark, Mat::Flat);
  for (int k = 0; k < 3; ++k) {
    m.beam({1.044f, 0.365f + 0.028f * static_cast<float>(k), -0.19f}, {1.044f, 0.365f + 0.028f * static_cast<float>(k), 0.19f}, 0.004f, 0.005f, rgb(120, 118, 112), Mat::Flat);
  }
  bevel_box(m, Frame{}, {1.02f, 0.2f, -0.37f}, {1.09f, 0.285f, 0.37f}, 0.018f, k_dark * 1.25f, Mat::Flat);
  bevel_box(m, Frame{}, {-1.1f, 0.21f, -0.34f}, {-1.04f, 0.265f, 0.34f}, 0.012f, k_dark * 1.25f, Mat::Flat);
  if (!p.burnt) {
    for (float z : {-0.16f, 0.16f}) {
      m.beam({1.095f, 0.22f, z}, {1.085f, 0.46f, z}, 0.012f, 0.012f, k_dark, Mat::Flat);
    }
    m.beam({1.085f, 0.45f, -0.2f}, {1.085f, 0.45f, 0.2f}, 0.012f, 0.012f, k_dark, Mat::Flat);
    // Load: ammunition boxes, jerrycan, kit on the roof.
    crate(m, Frame{{-0.38f, 0.335f, 0.24f}}, {0.085f, 0.045f, 0.1f}, rgb(88, 86, 56));
    crate(m, Frame{{-0.9f, 0.33f, -0.24f}}.yawed(0.2f), {0.08f, 0.04f, 0.09f}, rgb(104, 82, 52));
    bevel_box(m, Frame{{-0.37f, 0.37f, -0.28f}}, {0.035f, 0.08f, 0.055f}, 0.014f, rgb(92, 96, 60), Mat::Paint);
    bedroll(m, {-0.1f, 0.815f, -0.22f}, {-0.1f, 0.815f, 0.16f}, 0.036f, p.canvas);
    bevel_box(m, Frame{{0.06f, 0.805f, 0.06f}}.yawed(0.3f), {0.09f, 0.026f, 0.11f}, 0.02f, p.canvas * 0.85f, Mat::Cloth);
  }
}

void pickup_gun(Mesh& m, const Paint& p, const VehicleLook& look) {
  // Pedestal, heavy machine gun with shield, and the man behind it.
  const Mat fm = Mat::Flat;
  m.cylinder({0.f, 0.f, 0.f}, 0.09f, 0.075f, 0.02f, 10, k_dark, fm);
  m.cylinder({0.f, 0.02f, 0.f}, 0.024f, 0.02f, 0.44f, 8, k_dark * 1.2f, fm);
  for (int i = 0; i < 3; ++i) {
    const float a = 0.5f + 2.f * k_pi * static_cast<float>(i) / 3.f;
    m.beam({0.f, 0.2f, 0.f}, {std::cos(a) * 0.13f, 0.f, std::sin(a) * 0.13f}, 0.01f, 0.01f, k_dark, fm);
  }
  const Frame g = Frame{{0.f, 0.53f, 0.f}}.pitched(p.burnt ? -0.5f : 0.05f);
  bevel_box(m, g.moved(-0.02f, -0.05f, 0.f), {0.04f, 0.03f, 0.035f}, 0.008f, k_dark, fm);
  bevel_box(m, g, {0.15f, 0.032f, 0.026f}, 0.01f, k_dark * 1.35f, fm);
  const float back = std::clamp(look.recoil, 0.f, 1.f) * 0.03f;
  const std::array<Turn, 9> tube = {{{0.f, 0.021f}, {0.1f, 0.021f}, {0.12f, 0.014f}, {0.45f, 0.0125f}, {0.46f, 0.023f}, {0.51f, 0.025f}, {0.515f, 0.016f}, {0.53f, 0.016f}, {0.53f, 0.f}}};
  turned(m, g.at(0.14f - back, 0.004f, 0.f), g.x, tube, 9, k_dark, fm);
  for (int i = 0; i < 6; ++i) {
    const float x = 0.17f + 0.035f * static_cast<float>(i);
    m.cylinder_axis(g.at(x - back, 0.004f, 0.f), g.at(x + 0.012f - back, 0.004f, 0.f), 0.024f, 9, k_dark, fm);
  }
  for (float z : {-0.028f, 0.028f}) {
    m.beam(g.at(-0.15f, -0.01f, z), g.at(-0.2f, -0.005f, z * 1.5f), 0.007f, 0.007f, k_dark, fm);
    m.beam(g.at(-0.2f, -0.04f, z * 1.5f), g.at(-0.2f, 0.03f, z * 1.5f), 0.01f, 0.01f, k_dark, fm);
  }
  if (p.burnt) {
    return;
  }
  bevel_box(m, g.moved(0.02f, -0.02f, 0.075f), {0.055f, 0.055f, 0.04f}, 0.008f, rgb(82, 88, 56), fm);
  m.beam(g.at(0.02f, 0.03f, 0.06f), g.at(0.02f, 0.02f, 0.02f), 0.028f, 0.006f, rgb(176, 136, 62), fm);
  // Two shield plates with a gap for the barrel.
  for (float side : {-1.f, 1.f}) {
    const Frame s = g.moved(0.13f, 0.03f, side * 0.125f).yawed(-side * 0.3f).pitched(-0.12f);
    bevel_box(m, s, {0.0075f, 0.13f, 0.09f}, 0.004f, look.insurgent ? rgb(112, 92, 70) : p.base * 0.92f, Mat::Paint);
  }
  SoldierLook man;
  man.militia = true;
  man.seed = look.seed * 7u + 3u;
  man.role = UnitRole::Rifleman;
  man.close_up = look.close_up;
  if (!look.insurgent) {
    man.militia = false;
    man.camo = look.camo;
  }
  SoldierPose pose;
  pose.mounted = true;
  Mesh gunner;
  build_soldier(gunner, man, pose);
  append_framed(m, gunner, Frame{{-0.34f, 0.f, 0.f}});
}

struct RingMount {
  V3 at;
  float muzzle_x = 0.f;
  float muzzle_y = 0.f;
};

RingMount ring_of(VehicleKind kind) {
  switch (kind) {
    case VehicleKind::Bmp: return {{-0.12f, 0.672f, 0.f}, 1.36f, 0.14f};
    case VehicleKind::Btr: return {{0.18f, 0.81f, 0.f}, 0.88f, 0.12f};
    case VehicleKind::Tank: return {{-0.02f, 0.512f, 0.f}, 1.68f, 0.14f};
    case VehicleKind::Pickup: return {{-0.6f, 0.29f, 0.f}, 0.68f, 0.56f};
  }
  return {};
}

}  // namespace

V3 vehicle_muzzle(VehicleKind kind, float turret) {
  const RingMount r = ring_of(kind);
  return r.at + V3{std::cos(turret) * r.muzzle_x, r.muzzle_y, -std::sin(turret) * r.muzzle_x};
}

void build_vehicle(Mesh& out, const VehicleLook& look) {
  const Paint p = paint_for(look);
  const float recoil = std::clamp(look.recoil, 0.f, 1.f);
  Mesh hull;
  Mesh top;
  hull.coarse = top.coarse = !look.close_up;
  hull.tris.reserve(9000);
  switch (look.kind) {
    case VehicleKind::Bmp:
      bmp_hull(hull, p);
      bmp_turret(top, p, recoil);
      break;
    case VehicleKind::Btr:
      btr_hull(hull, p);
      btr_turret(top, p, recoil);
      break;
    case VehicleKind::Tank:
      tank_hull(hull, p);
      tank_turret(top, p, recoil);
      break;
    case VehicleKind::Pickup:
      pickup_body(hull, p, look);
      pickup_gun(top, p, look);
      break;
  }
  Frame mount{ring_of(look.kind).at};
  mount = mount.yawed(look.turret);
  if (look.destroyed && look.kind != VehicleKind::Pickup) {
    // Blown off its ring.
    mount.o = mount.o + V3{-0.08f, 0.03f, 0.1f};
    mount = mount.yawed(0.7f).rolled(0.13f).pitched(-0.09f);
  }
  append_framed(hull, top, mount);
  if (look.destroyed) {
    // Soot, thickest near the top, with rust breaking through.
    for (auto& t : hull.tris) {
      for (auto& v : t.v) {
        const float rust = fbm2(v.p.x * 5.f + 3.f, v.p.z * 5.f + v.p.y * 4.f, 2);
        v.c = mix(v.c, rgb(108, 66, 42), std::clamp((rust - 0.52f) * 2.2f, 0.f, 0.5f));
        v.c = v.c * (1.f - 0.35f * std::clamp(v.p.y, 0.f, 1.f));
      }
    }
  }
  hull.set_origin({0, 0, 0});
  out.append(hull);
}

}  // namespace gsg::tactical::gfx
