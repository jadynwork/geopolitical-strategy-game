#include "gsg/tacmap/icons.hpp"

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>
#include <cmath>

namespace gsg::tacmap {

namespace {

constexpr float k_pi = 3.14159265358979f;

// Map a shape authored in a unit box [-0.5, 0.5]^2 to the target square.
struct Xf {
  Pt c;
  float s;
  [[nodiscard]] Pt operator()(float x, float y) const noexcept { return {c.x + x * s, c.y + y * s}; }
  [[nodiscard]] Polygon poly(std::initializer_list<std::pair<float, float>> pts) const {
    Polygon p;
    for (const auto& [x, y] : pts) p.push_back((*this)(x, y));
    return p;
  }
  [[nodiscard]] std::vector<Pt> line(std::initializer_list<std::pair<float, float>> pts) const {
    std::vector<Pt> p;
    for (const auto& [x, y] : pts) p.push_back((*this)(x, y));
    return p;
  }
};

Rgba shade(Rgba c, float f) {
  auto ch = [f](std::uint8_t v) {
    return static_cast<std::uint8_t>(std::clamp(std::lround(v * f), 0L, 255L));
  };
  return {ch(c.r), ch(c.g), ch(c.b), c.a};
}

} // namespace

Polygon shield_shape(float x, float y, float w, float h) {
  const float ch = w * 0.16f; // chamfer
  return Polygon{{x + ch, y},
                 {x + w - ch, y},
                 {x + w, y + ch},
                 {x + w, y + h * 0.58f},
                 {x + w * 0.5f, y + h},
                 {x, y + h * 0.58f},
                 {x, y + ch}};
}

void draw_glyph(Canvas& cv, Glyph g, Pt c, float size, Rgba col) {
  const Xf t{c, size};
  const float lw = std::max(1.4f, size * 0.085f);
  switch (g) {
  case Glyph::Infantry: {
    const auto box = t.line({{-0.42f, -0.28f}, {0.42f, -0.28f}, {0.42f, 0.28f}, {-0.42f, 0.28f}});
    cv.stroke(box, lw, col, true);
    cv.stroke(t.line({{-0.42f, -0.28f}, {0.42f, 0.28f}}), lw, col);
    cv.stroke(t.line({{0.42f, -0.28f}, {-0.42f, 0.28f}}), lw, col);
    break;
  }
  case Glyph::AntiTank: {
    const auto box = t.line({{-0.42f, -0.28f}, {0.42f, -0.28f}, {0.42f, 0.28f}, {-0.42f, 0.28f}});
    cv.stroke(box, lw, col, true);
    cv.stroke(t.line({{-0.42f, 0.28f}, {0.f, -0.28f}, {0.42f, 0.28f}}), lw, col);
    break;
  }
  case Glyph::Mechanized: {
    const Polygon outer = shield_shape(c.x - size * 0.34f, c.y - size * 0.40f, size * 0.68f, size * 0.80f);
    cv.stroke(outer, lw, col, true);
    const Polygon inner = shield_shape(c.x - size * 0.2f, c.y - size * 0.24f, size * 0.40f, size * 0.48f);
    cv.fill(inner, with_alpha(col, 0.9f));
    break;
  }
  case Glyph::Armored: {
    // Hull, turret, barrel, tracks.
    cv.fill(t.poly({{-0.46f, 0.02f}, {0.40f, 0.02f}, {0.46f, 0.12f}, {0.36f, 0.26f}, {-0.38f, 0.26f}, {-0.48f, 0.12f}}), col);
    cv.fill(t.poly({{-0.24f, -0.16f}, {0.14f, -0.16f}, {0.22f, -0.02f}, {0.22f, 0.04f}, {-0.30f, 0.04f}, {-0.30f, -0.06f}}), col);
    cv.stroke(t.line({{0.18f, -0.09f}, {0.50f, -0.12f}}), lw * 0.9f, col);
    for (int i = 0; i < 5; ++i) {
      const float x = -0.32f + i * 0.16f;
      cv.circle(t(x, 0.20f), size * 0.045f, shade(col, 0.35f));
    }
    break;
  }
  case Glyph::Recon: {
    std::vector<Pt> eye;
    for (int i = 0; i <= 20; ++i) {
      const float a = k_pi * i / 20.f;
      eye.push_back(t(-0.44f + 0.88f * i / 20.f, -0.22f * std::sin(a)));
    }
    for (int i = 20; i >= 0; --i) {
      const float a = k_pi * i / 20.f;
      eye.push_back(t(-0.44f + 0.88f * i / 20.f, 0.22f * std::sin(a)));
    }
    cv.stroke(eye, lw, col, true);
    cv.circle(t(0.f, 0.f), size * 0.11f, col);
    cv.stroke(t.line({{-0.36f, 0.34f}, {0.36f, -0.34f}}), lw, col);
    break;
  }
  case Glyph::Artillery: {
    cv.stroke(t.line({{-0.40f, 0.22f}, {0.40f, -0.30f}}), lw * 1.3f, col);
    cv.fill(t.poly({{-0.30f, 0.05f}, {0.05f, 0.05f}, {0.10f, 0.20f}, {-0.36f, 0.20f}}), col);
    cv.ring(t(-0.22f, 0.28f), size * 0.12f, lw * 0.8f, col);
    cv.ring(t(0.08f, 0.28f), size * 0.12f, lw * 0.8f, col);
    break;
  }
  case Glyph::Headquarters: {
    cv.fill(t.poly({{-0.44f, -0.12f}, {0.f, -0.40f}, {0.44f, -0.12f}}), col);
    cv.fill(t.poly({{-0.40f, -0.10f}, {0.40f, -0.10f}, {0.40f, -0.04f}, {-0.40f, -0.04f}}), col);
    for (int i = 0; i < 4; ++i) {
      const float x = -0.30f + i * 0.2f;
      cv.fill(t.poly({{x - 0.05f, -0.02f}, {x + 0.05f, -0.02f}, {x + 0.05f, 0.26f}, {x - 0.05f, 0.26f}}), col);
    }
    cv.fill(t.poly({{-0.44f, 0.28f}, {0.44f, 0.28f}, {0.44f, 0.38f}, {-0.44f, 0.38f}}), col);
    break;
  }
  case Glyph::Militia: {
    // Rifle on a diagonal: stock, receiver, curved magazine, barrel.
    const float a = -0.62f;
    const float ca = std::cos(a), sa = std::sin(a);
    auto r = [&](float x, float y) { return t(x * ca - y * sa, x * sa + y * ca); };
    Polygon body{r(-0.48f, -0.02f), r(-0.20f, -0.06f), r(0.30f, -0.06f), r(0.30f, 0.02f),
                 r(-0.12f, 0.04f), r(-0.20f, 0.12f), r(-0.46f, 0.10f)};
    cv.fill(body, col);
    cv.stroke({r(0.28f, -0.03f), r(0.52f, -0.03f)}, lw * 0.8f, col);
    Polygon mag{r(-0.02f, 0.02f), r(0.06f, 0.02f), r(0.10f, 0.22f), r(0.02f, 0.24f)};
    cv.fill(mag, col);
    break;
  }
  case Glyph::Swords: {
    auto sword = [&](float dir) {
      const auto blade = t.line({{-0.40f * dir, -0.40f}, {0.30f * dir, 0.30f}});
      cv.stroke(blade, lw * 1.4f, col);
      cv.stroke(t.line({{0.16f * dir, 0.40f}, {0.42f * dir, 0.14f}}), lw * 1.2f, col);
      cv.stroke(t.line({{0.32f * dir, 0.32f}, {0.46f * dir, 0.46f}}), lw * 1.3f, col);
    };
    sword(1.f);
    sword(-1.f);
    break;
  }
  case Glyph::Grid: {
    const float cell = 0.26f;
    for (int i = 0; i < 3; ++i) {
      for (int j = 0; j < 3; ++j) {
        const float x = -0.42f + i * (cell + 0.04f);
        const float y = -0.42f + j * (cell + 0.04f);
        const bool solid = (i + j) % 2 == 0 || (i == 2 && j == 1);
        const auto sq = t.poly({{x, y}, {x + cell, y}, {x + cell, y + cell}, {x, y + cell}});
        if (solid) {
          cv.fill(sq, col);
        } else {
          cv.stroke(sq, lw * 0.6f, col, true);
        }
      }
    }
    break;
  }
  case Glyph::Oil: {
    cv.stroke(t.line({{-0.30f, 0.42f}, {0.f, -0.42f}, {0.30f, 0.42f}}), lw, col);
    cv.stroke(t.line({{-0.20f, 0.12f}, {0.20f, 0.12f}}), lw * 0.8f, col);
    cv.stroke(t.line({{-0.12f, -0.14f}, {0.12f, -0.14f}}), lw * 0.8f, col);
    cv.stroke(t.line({{-0.40f, 0.42f}, {0.40f, 0.42f}}), lw, col);
    break;
  }
  case Glyph::Gas: {
    Polygon flame;
    for (int i = 0; i <= 24; ++i) {
      const float a = k_pi * 2.f * i / 24.f;
      const float r = 0.30f;
      const float y = std::sin(a) * r + 0.10f;
      float x = std::cos(a) * r;
      if (y < 0.10f) x *= (y + 0.40f) / 0.5f;
      flame.push_back(t(x, y));
    }
    flame.insert(flame.begin() + 18, t(0.f, -0.46f));
    cv.fill(flame, col);
    break;
  }
  case Glyph::Minerals: {
    cv.fill(t.poly({{-0.36f, 0.40f}, {-0.10f, 0.02f}, {0.18f, 0.10f}, {0.40f, 0.40f}}), col);
    cv.stroke(t.line({{-0.30f, -0.36f}, {0.10f, -0.04f}}), lw, col);
    cv.stroke(t.line({{-0.40f, -0.20f}, {-0.20f, -0.46f}}), lw * 1.2f, col);
    break;
  }
  case Glyph::Farmland: {
    cv.stroke(t.line({{0.f, 0.46f}, {0.f, -0.30f}}), lw, col);
    for (int i = 0; i < 3; ++i) {
      const float y = -0.24f + i * 0.2f;
      cv.fill(Polygon{t(0.f, y + 0.1f), t(-0.22f, y - 0.02f), t(-0.04f, y - 0.08f)}, col);
      cv.fill(Polygon{t(0.f, y + 0.1f), t(0.22f, y - 0.02f), t(0.04f, y - 0.08f)}, col);
    }
    break;
  }
  case Glyph::Timber: {
    cv.fill(t.poly({{0.f, -0.46f}, {0.30f, 0.04f}, {0.14f, 0.04f}, {0.36f, 0.30f}, {-0.36f, 0.30f}, {-0.14f, 0.04f}, {-0.30f, 0.04f}}), col);
    cv.stroke(t.line({{0.f, 0.30f}, {0.f, 0.46f}}), lw * 1.3f, col);
    break;
  }
  case Glyph::Tourism: {
    std::vector<Pt> shade;
    for (int i = 0; i <= 12; ++i) {
      const float a = k_pi + k_pi * i / 12.f;
      shade.push_back(t(0.42f * std::cos(a), 0.02f + 0.42f * std::sin(a)));
    }
    cv.fill(shade, col);
    cv.stroke(t.line({{0.f, 0.f}, {0.f, 0.44f}}), lw * 1.3f, col);
    cv.stroke(t.line({{-0.30f, 0.44f}, {0.30f, 0.44f}}), lw, col);
    break;
  }
  case Glyph::Move: {
    cv.stroke(t.line({{-0.40f, 0.f}, {0.10f, 0.f}}), lw * 2.f, col);
    cv.fill(t.poly({{0.06f, -0.30f}, {0.44f, 0.f}, {0.06f, 0.30f}}), col);
    break;
  }
  case Glyph::Defend: {
    cv.fill(shield_shape(c.x - size * 0.34f, c.y - size * 0.42f, size * 0.68f, size * 0.84f), col);
    break;
  }
  case Glyph::Retreat: {
    std::vector<Pt> bend{t(-0.10f, -0.20f)};
    for (int i = 0; i <= 12; ++i) {
      const float a = -k_pi * 0.5f + k_pi * i / 12.f;
      bend.push_back(t(0.14f + 0.26f * std::cos(a), 0.06f + 0.26f * std::sin(a)));
    }
    bend.push_back(t(-0.22f, 0.32f));
    cv.stroke(bend, lw * 1.7f, col);
    cv.fill(t.poly({{-0.08f, -0.44f}, {-0.44f, -0.20f}, {-0.08f, 0.04f}}), col);
    break;
  }
  case Glyph::Reinforce: {
    cv.stroke(t.line({{-0.34f, 0.f}, {0.34f, 0.f}}), lw * 2.f, col);
    cv.stroke(t.line({{0.f, -0.34f}, {0.f, 0.34f}}), lw * 2.f, col);
    break;
  }
  case Glyph::Waypoint: {
    cv.fill(t.poly({{-0.26f, -0.06f}, {0.26f, -0.06f}, {0.f, 0.46f}}), col);
    cv.circle(t(0.f, -0.16f), size * 0.28f, col);
    cv.circle(t(0.f, -0.16f), size * 0.11f, shade(col, 0.25f));
    break;
  }
  case Glyph::Recruit: {
    cv.stroke(t.line({{-0.30f, -0.44f}, {-0.30f, 0.46f}}), lw * 1.2f, col);
    cv.fill(t.poly({{-0.26f, -0.42f}, {0.42f, -0.22f}, {-0.26f, 0.04f}}), col);
    break;
  }
  case Glyph::Design:
    cv.fill(t.poly({{-0.34f, 0.14f}, {0.18f, -0.38f}, {0.36f, -0.20f}, {-0.16f, 0.32f}, {-0.42f, 0.40f}}), col);
    cv.stroke(t.line({{0.00f, 0.42f}, {0.42f, 0.42f}}), lw, col);
    break;
  case Glyph::Speed:
    cv.stroke(t.line({{-0.34f, -0.30f}, {-0.04f, 0.f}, {-0.34f, 0.30f}}), lw * 1.4f, col);
    cv.stroke(t.line({{0.04f, -0.30f}, {0.34f, 0.f}, {0.04f, 0.30f}}), lw * 1.4f, col);
    break;
  case Glyph::Transport:
    cv.fill(t.poly({{-0.48f, 0.08f}, {0.50f, 0.08f}, {0.36f, 0.32f}, {-0.36f, 0.32f}}), col);
    cv.fill(t.poly({{-0.42f, -0.28f}, {-0.18f, -0.28f}, {-0.18f, 0.03f}, {-0.42f, 0.03f}}), col);
    cv.fill(t.poly({{-0.12f, -0.12f}, {0.12f, -0.12f}, {0.12f, 0.03f}, {-0.12f, 0.03f}}), col);
    cv.fill(t.poly({{0.17f, -0.12f}, {0.41f, -0.12f}, {0.41f, 0.03f}, {0.17f, 0.03f}}), col);
    break;
  case Glyph::Warship:
    cv.fill(t.poly({{-0.48f, 0.08f}, {0.50f, 0.02f}, {0.34f, 0.32f}, {-0.40f, 0.32f}}), col);
    cv.fill(t.poly({{-0.26f, 0.04f}, {-0.20f, -0.16f}, {0.06f, -0.16f}, {0.10f, 0.04f}}), col);
    cv.stroke(t.line({{-0.07f, -0.16f}, {-0.07f, -0.44f}}), lw * 0.9f, col);
    cv.stroke(t.line({{-0.20f, -0.32f}, {0.06f, -0.32f}}), lw * 0.7f, col);
    cv.fill(t.poly({{0.16f, 0.01f}, {0.16f, -0.08f}, {0.28f, -0.08f}, {0.28f, 0.01f}}), col);
    cv.stroke(t.line({{0.26f, -0.06f}, {0.46f, -0.14f}}), lw * 0.7f, col);
    break;
  case Glyph::Star: {
    Polygon p;
    for (int i = 0; i < 10; ++i) {
      const float a = -k_pi * 0.5f + k_pi * 0.2f * static_cast<float>(i);
      const float r = i % 2 == 0 ? 0.48f : 0.20f;
      p.push_back(t(r * std::cos(a), r * std::sin(a) + 0.03f));
    }
    cv.fill(p, col);
    break;
  }
  case Glyph::Company:
    for (int i = 0; i < 3; ++i) {
      const float y = -0.40f + 0.24f * static_cast<float>(i);
      cv.fill(t.poly({{-0.38f, y + 0.20f}, {0.f, y}, {0.38f, y + 0.20f}, {0.38f, y + 0.34f}, {0.f, y + 0.14f},
                      {-0.38f, y + 0.34f}}), col);
    }
    break;
  }
}

void draw_shield_badge(Canvas& cv, Pt center, float height, Glyph glyph, Rgba accent,
                       bool highlighted) {
  const float w = height * 0.86f;
  const float x = center.x - w * 0.5f;
  const float y = center.y - height * 0.5f;
  const Polygon outer = shield_shape(x, y, w, height);
  // Glow.
  cv.glow_stroke(outer, 2.f, accent, highlighted ? 9.f : 5.f, true);
  // Body: dark steel with a lighter top half.
  cv.fill(outer, Rgba{16, 28, 40, 238});
  cv.fill(shield_shape(x + 2.f, y + 2.f, w - 4.f, height * 0.5f), Rgba{34, 54, 72, 120});
  cv.stroke(outer, highlighted ? 2.6f : 2.0f, accent, true);
  const float inset = height * 0.09f;
  cv.stroke(shield_shape(x + inset, y + inset, w - inset * 2.f, height - inset * 2.3f), 1.0f,
            with_alpha(accent, 0.55f), true);
  draw_glyph(cv, glyph, {center.x, center.y - height * 0.04f}, height * 0.52f,
             highlighted ? Rgba{235, 250, 255, 255} : mix(accent, Rgba{255, 255, 255, 255}, 0.55f));
}

void draw_flag_badge(Canvas& cv, Pt top, float height, Glyph glyph, Rgba accent, bool highlighted) {
  const float w = height * 1.3f;
  // A slight wave: the fly end dips a little.
  const Polygon field{{top.x, top.y}, {top.x + w * 0.5f, top.y + height * 0.04f},
                      {top.x + w, top.y - height * 0.02f}, {top.x + w, top.y + height * 0.98f},
                      {top.x + w * 0.5f, top.y + height * 1.04f}, {top.x, top.y + height}};
  cv.glow_stroke(field, 2.f, accent, highlighted ? 9.f : 5.f, true);
  cv.fill(field, mix(Rgba{14, 26, 36, 232}, accent, 0.16f));
  cv.stroke(field, highlighted ? 2.6f : 2.0f, accent, true);
  draw_glyph(cv, glyph, {top.x + w * 0.5f, top.y + height * 0.5f}, height * 0.74f,
             highlighted ? Rgba{235, 250, 255, 255} : mix(accent, Rgba{255, 255, 255, 255}, 0.45f));
}

namespace {

// Tiny low-poly 3D renderer for the map miniatures: boxes and prisms seen
// from above at an angle, flat-shaded, painter-sorted.
struct V3 {
  float x, y, z; // x forward, y right, z up (model units ~ 1 = miniature size)
};

struct Face3 {
  std::vector<V3> v;
  Rgba color;
};

struct MiniCam {
  float yaw;   // radians
  float pitch; // radians from horizontal
  Pt ground;
  float scale;
  [[nodiscard]] Pt project(V3 p) const noexcept {
    const float cy = std::cos(yaw), sy = std::sin(yaw);
    const float sx = p.x * cy - p.y * sy;
    const float depth = p.x * sy + p.y * cy;
    const float py = depth * std::sin(pitch) - p.z * std::cos(pitch);
    return {ground.x + sx * scale, ground.y + py * scale};
  }
  [[nodiscard]] float depth(V3 p) const noexcept {
    const float cy = std::cos(yaw), sy = std::sin(yaw);
    // Larger = nearer the viewer (lower on screen, higher up).
    return (p.x * sy + p.y * cy) * std::sin(pitch) + p.z * std::cos(pitch) * 0.5f;
  }
};

V3 sub(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 norm(V3 a) {
  const float l = std::sqrt(dot(a, a));
  return l > 0.f ? V3{a.x / l, a.y / l, a.z / l} : V3{0, 0, 1};
}

/// Box from (x0,y0,z0) to (x1,y1,z1); `top_inset` narrows the top face
/// toward the centre (sloped sides), `front_slope` pulls the top front edge back.
void add_box(std::vector<Face3>& out, V3 a, V3 b, Rgba c, float top_inset = 0.f,
             float front_slope = 0.f) {
  const V3 p000{a.x, a.y, a.z}, p100{b.x, a.y, a.z}, p110{b.x, b.y, a.z}, p010{a.x, b.y, a.z};
  const V3 p001{a.x + top_inset, a.y + top_inset, b.z},
      p101{b.x - top_inset - front_slope, a.y + top_inset, b.z},
      p111{b.x - top_inset - front_slope, b.y - top_inset, b.z},
      p011{a.x + top_inset, b.y - top_inset, b.z};
  out.push_back({{p001, p101, p111, p011}, c});         // top
  out.push_back({{p000, p010, p011, p001}, c});         // back (-x)
  out.push_back({{p100, p101, p111, p110}, c});         // front (+x)
  out.push_back({{p000, p001, p101, p100}, c});         // left (-y)
  out.push_back({{p010, p110, p111, p011}, c});         // right (+y)
}

void add_cyl_x(std::vector<Face3>& out, float x0, float x1, float y, float z, float r, Rgba c) {
  const int n = 6;
  for (int i = 0; i < n; ++i) {
    const float a0 = 6.2831853f * i / n, a1 = 6.2831853f * (i + 1) / n;
    const V3 q0{x0, y + r * std::cos(a0), z + r * std::sin(a0)};
    const V3 q1{x0, y + r * std::cos(a1), z + r * std::sin(a1)};
    const V3 q2{x1, y + r * std::cos(a1), z + r * std::sin(a1)};
    const V3 q3{x1, y + r * std::cos(a0), z + r * std::sin(a0)};
    out.push_back({{q0, q3, q2, q1}, c});
  }
}

void render_faces(Canvas& cv, const MiniCam& cam, std::vector<Face3>& faces, Rgba rim) {
  const V3 light = norm({-0.4f, -0.7f, 0.9f});
  struct Item {
    float depth;
    Polygon poly;
    Rgba color;
  };
  std::vector<Item> items;
  for (auto& f : faces) {
    if (f.v.size() < 3) continue;
    // Outward normal from winding (model space), then cull faces turned away.
    V3 n = norm(cross(sub(f.v[1], f.v[0]), sub(f.v[2], f.v[0])));
    Polygon poly;
    float d = 0.f;
    V3 centre{0, 0, 0};
    for (const auto& v : f.v) {
      poly.push_back(cam.project(v));
      d += cam.depth(v);
      centre.x += v.x;
      centre.y += v.y;
      centre.z += v.z;
    }
    // Screen-space winding decides visibility (robust for any box).
    float area = 0.f;
    for (std::size_t i = 0; i < poly.size(); ++i) {
      const Pt a = poly[i], b = poly[(i + 1) % poly.size()];
      area += a.x * b.y - b.x * a.y;
    }
    if (area > 0.f) {
      std::reverse(poly.begin(), poly.end());
      n = {-n.x, -n.y, -n.z};
    }
    (void)centre;
    const float lambert = std::clamp(dot(n, light), -1.f, 1.f);
    const float k = 0.55f + 0.55f * std::max(0.f, lambert) + (n.z > 0.5f ? 0.12f : 0.f);
    items.push_back({d / f.v.size(), std::move(poly), shade(f.color, k)});
  }
  std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.depth < b.depth; });
  for (const auto& it : items) cv.fill(it.poly, it.color);
  for (const auto& it : items) cv.stroke(it.poly, 0.7f, with_alpha(rim, 0.14f), true);
}

} // namespace

void draw_miniature(Canvas& cv, Miniature kind, Pt g, float s, Rgba tint, bool left) {
  MiniCam cam{left ? 2.55f : 0.6f, 0.62f, g, s};
  // Holographic look: every part is pulled strongly toward the side colour.
  const Rgba holo = mix(tint, Rgba{200, 230, 240, 255}, 0.25f);
  const Rgba olive = mix(Rgba{92, 110, 118, 255}, holo, 0.55f);
  const Rgba steel = mix(Rgba{70, 84, 92, 255}, holo, 0.45f);
  const Rgba track = mix(Rgba{30, 36, 40, 255}, holo, 0.25f);
  const Rgba sand = mix(Rgba{150, 128, 92, 255}, holo, 0.45f);
  std::vector<Face3> f;
  // Contact shadow.
  cv.ellipse({g.x, g.y + s * 0.03f}, s * 0.62f, s * 0.22f, Rgba{0, 0, 0, 80});
  switch (kind) {
  case Miniature::Tank:
    add_box(f, {-0.50f, -0.30f, 0.00f}, {0.50f, -0.17f, 0.13f}, track);
    add_box(f, {-0.50f, 0.17f, 0.00f}, {0.50f, 0.30f, 0.13f}, track);
    add_box(f, {-0.48f, -0.27f, 0.10f}, {0.52f, 0.27f, 0.24f}, olive, 0.02f, 0.10f);
    add_box(f, {-0.24f, -0.17f, 0.24f}, {0.18f, 0.17f, 0.36f}, olive, 0.03f, 0.05f);
    add_cyl_x(f, 0.16f, 0.78f, 0.f, 0.30f, 0.03f, steel);
    break;
  case Miniature::Apc:
    add_box(f, {-0.50f, -0.25f, 0.06f}, {0.50f, 0.25f, 0.30f}, olive, 0.04f, 0.16f);
    add_box(f, {-0.10f, -0.08f, 0.30f}, {0.10f, 0.08f, 0.38f}, steel);
    add_cyl_x(f, 0.08f, 0.40f, 0.f, 0.34f, 0.02f, steel);
    for (int i = 0; i < 4; ++i) {
      const float x = -0.36f + i * 0.24f;
      add_box(f, {x - 0.07f, -0.28f, 0.f}, {x + 0.07f, -0.22f, 0.12f}, track);
      add_box(f, {x - 0.07f, 0.22f, 0.f}, {x + 0.07f, 0.28f, 0.12f}, track);
    }
    break;
  case Miniature::Technical:
    add_box(f, {-0.46f, -0.20f, 0.08f}, {0.46f, 0.20f, 0.16f}, sand);
    add_box(f, {0.04f, -0.19f, 0.16f}, {0.40f, 0.19f, 0.34f}, sand, 0.02f, 0.08f);
    add_box(f, {-0.44f, -0.19f, 0.16f}, {0.02f, -0.15f, 0.26f}, sand);
    add_box(f, {-0.44f, 0.15f, 0.16f}, {0.02f, 0.19f, 0.26f}, sand);
    add_box(f, {-0.22f, -0.02f, 0.16f}, {-0.18f, 0.02f, 0.40f}, steel);
    add_cyl_x(f, -0.22f, 0.12f, 0.f, 0.42f, 0.02f, steel);
    break;
  case Miniature::Ship:
    add_box(f, {-0.62f, -0.15f, 0.00f}, {0.40f, 0.15f, 0.14f}, steel, 0.f);
    add_box(f, {0.40f, -0.10f, 0.00f}, {0.66f, 0.10f, 0.15f}, steel, 0.02f, 0.f);
    add_box(f, {-0.34f, -0.10f, 0.14f}, {0.02f, 0.10f, 0.28f}, olive, 0.02f, 0.05f);
    add_box(f, {-0.24f, -0.06f, 0.28f}, {-0.08f, 0.06f, 0.38f}, olive, 0.01f);
    add_box(f, {-0.18f, -0.015f, 0.38f}, {-0.15f, 0.015f, 0.58f}, track);
    add_box(f, {0.18f, -0.06f, 0.14f}, {0.32f, 0.06f, 0.21f}, olive, 0.01f);
    add_cyl_x(f, 0.30f, 0.54f, 0.f, 0.19f, 0.02f, track);
    break;
  case Miniature::Gun:
    add_box(f, {-0.40f, -0.24f, 0.0f}, {0.10f, 0.24f, 0.10f}, olive);
    add_box(f, {-0.10f, -0.10f, 0.10f}, {0.16f, 0.10f, 0.22f}, olive);
    for (int i = 0; i < 6; ++i) {
      const float t = i / 6.f;
      const float t2 = (i + 1) / 6.f;
      add_box(f, {0.10f + 0.6f * t, -0.025f, 0.18f + 0.36f * t},
              {0.10f + 0.6f * t2, 0.025f, 0.22f + 0.36f * t2}, steel);
    }
    break;
  case Miniature::Soldier: {
    // Kneeling rifleman, low-poly.
    const Rgba uniform = mix(Rgba{96, 110, 112, 255}, holo, 0.55f);
    add_box(f, {-0.20f, -0.10f, 0.00f}, {0.12f, -0.01f, 0.10f}, uniform);   // shin back leg
    add_box(f, {0.02f, 0.01f, 0.00f}, {0.12f, 0.10f, 0.30f}, uniform);      // front leg
    add_box(f, {-0.12f, -0.12f, 0.24f}, {0.10f, 0.12f, 0.62f}, uniform, 0.01f); // torso
    add_box(f, {-0.13f, -0.13f, 0.38f}, {0.11f, 0.13f, 0.56f}, steel);      // vest
    add_box(f, {-0.08f, -0.07f, 0.64f}, {0.08f, 0.07f, 0.78f}, mix(Rgba{186, 150, 120, 255}, holo, 0.5f)); // head
    add_box(f, {-0.10f, -0.09f, 0.74f}, {0.10f, 0.09f, 0.84f}, uniform, 0.02f); // helmet
    add_box(f, {0.04f, 0.08f, 0.50f}, {0.56f, 0.11f, 0.55f}, track); // rifle
    add_box(f, {0.0f, 0.10f, 0.44f}, {0.20f, 0.16f, 0.54f}, uniform);       // arm
    break;
  }
  }
  render_faces(cv, cam, f, mix(holo, Rgba{255, 255, 255, 255}, 0.4f));
}

} // namespace gsg::tacmap
