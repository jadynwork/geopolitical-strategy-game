// Soldiers and irregular fighters. A small skeleton is posed first (feet on
// the ground, weapon at the shoulder, elbows and knees bent to suit), then
// skinned with smooth bodies and dressed with gear. About 1 unit tall.

#include "models.hpp"
#include "shape.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace gsg::tactical::gfx {
namespace {

constexpr float k_pi = 3.14159265f;

float frand(std::uint32_t& s) {
  s = s * 1664525u + 1013904223u;
  return static_cast<float>((s >> 8) & 0xFFFFu) / 65535.f;
}

Col jitter(Col c, std::uint32_t& s, float amount) {
  return c * (1.f + (frand(s) - 0.5f) * 2.f * amount);
}

struct Palette {
  Col skin, hair, uniform, pants, vest, helmet, boots, glove, pack;
  Mat cloth = Mat::Camo;
};

enum class Headgear : std::uint8_t { Helmet, Shemagh, Cap, Beanie, Turban };

const Col k_gunmetal = rgb(44, 45, 48);
const Col k_black = rgb(28, 28, 30);
const Col k_wood = rgb(104, 64, 36);
const Col k_olive_metal = rgb(74, 82, 54);

Palette palette_for(const SoldierLook& look, std::uint32_t& s) {
  static const Col skins[] = {rgb(84, 56, 40), rgb(112, 76, 54), rgb(142, 102, 74),
                              rgb(172, 130, 98), rgb(196, 152, 120)};
  Palette p;
  p.skin = skins[look.seed % 5];
  p.hair = look.seed % 4 == 1 ? rgb(66, 48, 34) : rgb(36, 30, 26);
  if (look.militia) {
    static const Col shirts[] = {rgb(150, 130, 96), rgb(112, 108, 100), rgb(118, 82, 58),
                                 rgb(88, 98, 74), rgb(92, 96, 108), rgb(164, 152, 128)};
    static const Col trousers[] = {rgb(74, 68, 58), rgb(98, 88, 68), rgb(58, 62, 70),
                                   rgb(86, 92, 66)};
    static const Col wraps[] = {rgb(46, 44, 42), rgb(140, 44, 38), rgb(178, 164, 134),
                                rgb(66, 78, 60)};
    p.uniform = jitter(shirts[(look.seed / 3) % 6], s, 0.08f);
    p.pants = jitter(trousers[(look.seed / 5) % 4], s, 0.08f);
    p.vest = jitter(look.seed % 3 == 0 ? rgb(70, 72, 50) : rgb(96, 82, 56), s, 0.08f);
    p.helmet = wraps[(look.seed / 7) % 4];
    p.boots = look.seed % 2 == 0 ? rgb(60, 48, 38) : rgb(42, 40, 40);
    p.glove = p.skin;
    p.pack = p.vest * 0.9f;
    p.cloth = Mat::Cloth;
    return p;
  }
  switch (look.camo) {
    case Camo::Desert:
      p.uniform = rgb(194, 173, 131);
      p.vest = rgb(146, 126, 89);
      p.helmet = rgb(174, 153, 113);
      p.boots = rgb(112, 86, 58);
      break;
    case Camo::Woodland:
      p.uniform = rgb(138, 141, 97);
      p.vest = rgb(120, 108, 76);
      p.helmet = rgb(112, 119, 82);
      p.boots = rgb(60, 48, 36);
      break;
    case Camo::Jungle:
      p.uniform = rgb(108, 126, 78);
      p.vest = rgb(100, 100, 66);
      p.helmet = rgb(94, 110, 68);
      p.boots = rgb(52, 44, 36);
      break;
    case Camo::Snow:
      p.uniform = rgb(214, 217, 216);
      p.vest = rgb(142, 148, 138);
      p.helmet = rgb(208, 211, 211);
      p.boots = rgb(70, 66, 62);
      break;
  }
  if (look.opfor) {
    // Opposing regulars: cooler, darker cloth and black webbing.
    p.uniform = mix(p.uniform, p.uniform * Col{0.74f, 0.82f, 0.84f}, 0.85f);
    p.vest = mix(p.vest, rgb(58, 60, 52), 0.7f);
    p.helmet = mix(p.helmet, p.helmet * Col{0.7f, 0.78f, 0.76f}, 0.85f);
  }
  p.uniform = jitter(p.uniform, s, 0.05f);
  p.pants = p.uniform * 0.94f;
  p.vest = jitter(p.vest, s, 0.06f);
  p.helmet = jitter(p.helmet, s, 0.04f);
  p.glove = look.camo == Camo::Desert ? rgb(104, 88, 62) : rgb(56, 56, 48);
  p.pack = p.vest * 0.92f;
  return p;
}

/// Weapon space: butt (or the shoulder rest of a launcher) at the origin,
/// barrel along +x.
struct Weapon {
  V3 grip;  ///< right hand
  V3 fore;  ///< left hand
};

void barrel(Mesh& m, const Frame& w, float from, float to, float y, float r, Col col) {
  m.cylinder_axis(w.at(from, y, 0.f), w.at(to, y, 0.f), r, 7, col, Mat::Flat);
}

void curved_magazine(Mesh& m, const Frame& w, float x, Col col, float reach = 1.f) {
  bevel_box(m, w.moved(x, -0.042f, 0.f).pitched(0.12f), {0.014f, 0.024f, 0.0085f}, 0.003f, col,
            Mat::Flat);
  bevel_box(m, w.moved(x + 0.008f * reach, -0.078f, 0.f).pitched(0.38f), {0.0135f, 0.021f, 0.0085f},
            0.003f, col, Mat::Flat);
}

Weapon build_rifle(Mesh& m, const Frame& w, bool wood, bool carbine, bool launcher) {
  const Col furniture = wood ? k_wood : k_black;
  const Mat fm = Mat::Flat;
  const float tip = carbine ? 0.45f : 0.52f;
  if (carbine) {
    // Skeleton stock.
    m.beam(w.at(0.f, 0.004f, 0.f), w.at(0.15f, 0.008f, 0.f), 0.006f, 0.005f, k_gunmetal, fm);
    m.beam(w.at(0.f, -0.03f, 0.f), w.at(0.15f, -0.006f, 0.f), 0.006f, 0.005f, k_gunmetal, fm);
    bevel_box(m, w, {-0.004f, -0.042f, -0.009f}, {0.012f, 0.016f, 0.009f}, 0.003f, k_black, fm);
  } else {
    m.beam(w.at(0.002f, -0.017f, 0.f), w.at(0.155f, 0.f, 0.f), 0.0085f, 0.017f, furniture, fm);
    bevel_box(m, w, {-0.005f, -0.044f, -0.01f}, {0.012f, 0.016f, 0.01f}, 0.004f, furniture * 0.8f, fm);
  }
  // Receiver with its rounded top cover, handguard, gas tube, barrel, brake.
  bevel_box(m, w, {0.145f, -0.02f, -0.0125f}, {0.29f, 0.02f, 0.0125f}, 0.007f, k_gunmetal, fm);
  bevel_box(m, w, {0.29f, -0.014f, -0.0125f}, {carbine ? 0.375f : 0.4f, 0.013f, 0.0125f}, 0.005f,
            furniture, fm);
  barrel(m, w, 0.29f, 0.41f, 0.016f, 0.0065f, wood ? k_wood * 0.9f : k_gunmetal);
  barrel(m, w, 0.36f, tip, 0.f, 0.0062f, k_gunmetal);
  barrel(m, w, tip - 0.012f, tip + 0.03f, 0.f, 0.0095f, k_black);
  // Sights, trigger guard, pistol grip.
  m.beam(w.at(0.44f, 0.f, 0.f), w.at(0.44f, 0.033f, 0.f), 0.0035f, 0.0055f, k_gunmetal, fm);
  m.beam(w.at(0.175f, -0.018f, 0.f), w.at(0.155f, -0.062f, 0.f), 0.0085f, 0.011f, furniture, fm);
  curved_magazine(m, w, 0.232f, wood ? rgb(96, 52, 30) : rgb(52, 46, 40));
  if (!wood) {
    // Optic on a rail.
    bevel_box(m, w, {0.185f, 0.019f, -0.007f}, {0.255f, 0.027f, 0.007f}, 0.002f, k_black, fm);
    m.cylinder_axis(w.at(0.19f, 0.04f, 0.f), w.at(0.25f, 0.04f, 0.f), 0.0135f, 8, k_black, fm);
  }
  if (launcher) {
    m.cylinder_axis(w.at(0.3f, -0.03f, 0.f), w.at(0.42f, -0.028f, 0.f), 0.0145f, 8, k_olive_metal, fm);
  }
  return {{0.163f, -0.045f, 0.f}, {0.33f, -0.022f, 0.f}};
}

Weapon build_machine_gun(Mesh& m, const Frame& w, bool wood) {
  const Col furniture = wood ? k_wood : k_black;
  const Mat fm = Mat::Flat;
  // Open stock.
  m.beam(w.at(0.f, 0.006f, 0.f), w.at(0.15f, 0.006f, 0.f), 0.009f, 0.01f, furniture, fm);
  m.beam(w.at(0.f, -0.036f, 0.f), w.at(0.14f, -0.016f, 0.f), 0.009f, 0.0075f, furniture, fm);
  bevel_box(m, w, {-0.006f, -0.048f, -0.011f}, {0.014f, 0.018f, 0.011f}, 0.004f, furniture * 0.85f, fm);
  bevel_box(m, w, {0.14f, -0.024f, -0.016f}, {0.33f, 0.022f, 0.016f}, 0.007f, k_gunmetal, fm);
  // Heavy barrel with carrying handle and flash hider.
  barrel(m, w, 0.33f, 0.64f, 0.004f, 0.0095f, k_gunmetal);
  barrel(m, w, 0.33f, 0.52f, -0.016f, 0.0065f, k_gunmetal * 0.9f);
  barrel(m, w, 0.61f, 0.67f, 0.004f, 0.0125f, k_black);
  m.beam(w.at(0.37f, 0.012f, 0.012f), w.at(0.31f, 0.045f, 0.012f), 0.005f, 0.005f, k_black, fm);
  m.beam(w.at(0.55f, 0.004f, 0.f), w.at(0.55f, 0.04f, 0.f), 0.004f, 0.006f, k_gunmetal, fm);
  m.beam(w.at(0.165f, -0.02f, 0.f), w.at(0.145f, -0.066f, 0.f), 0.009f, 0.012f, furniture, fm);
  // Folded bipod.
  for (float z : {-0.012f, 0.012f}) {
    m.beam(w.at(0.53f, -0.014f, z), w.at(0.38f, -0.03f, z), 0.004f, 0.004f, k_gunmetal, fm);
  }
  // Ammunition box and the belt feeding from it.
  bevel_box(m, w, {0.19f, -0.105f, -0.03f}, {0.285f, -0.026f, 0.026f}, 0.006f, k_olive_metal, fm);
  m.beam(w.at(0.24f, -0.03f, 0.02f), w.at(0.24f, 0.012f, 0.02f), 0.018f, 0.004f, rgb(176, 136, 62), fm);
  return {{0.153f, -0.045f, 0.f}, {0.335f, -0.03f, 0.f}};
}

Weapon build_marksman_rifle(Mesh& m, const Frame& w, bool wood) {
  const Col furniture = wood ? k_wood : rgb(58, 54, 44);
  const Mat fm = Mat::Flat;
  // Thumbhole stock.
  m.beam(w.at(0.f, 0.004f, 0.f), w.at(0.16f, 0.002f, 0.f), 0.009f, 0.01f, furniture, fm);
  m.beam(w.at(0.f, -0.036f, 0.f), w.at(0.15f, -0.04f, 0.f), 0.009f, 0.007f, furniture, fm);
  bevel_box(m, w, {-0.006f, -0.046f, -0.011f}, {0.02f, 0.016f, 0.011f}, 0.004f, furniture * 0.9f, fm);
  bevel_box(m, w, {0.15f, -0.018f, -0.0125f}, {0.31f, 0.019f, 0.0125f}, 0.006f, k_gunmetal, fm);
  bevel_box(m, w, {0.31f, -0.014f, -0.013f}, {0.44f, 0.016f, 0.013f}, 0.006f, furniture, fm);
  barrel(m, w, 0.44f, 0.68f, 0.f, 0.006f, k_gunmetal);
  barrel(m, w, 0.65f, 0.7f, 0.f, 0.009f, k_black);
  bevel_box(m, w, {0.235f, -0.062f, -0.009f}, {0.275f, -0.016f, 0.009f}, 0.003f, k_gunmetal, fm);
  // Telescopic sight with its two bells.
  const std::array<Turn, 6> scope = {{{0.f, 0.f}, {0.f, 0.0135f}, {0.03f, 0.0095f}, {0.09f, 0.0095f},
                                      {0.12f, 0.016f}, {0.15f, 0.016f}}};
  turned(m, w.at(0.15f, 0.046f, 0.f), w.x, scope, 8, k_black, fm);
  bevel_box(m, w, {0.2f, 0.016f, -0.006f}, {0.225f, 0.04f, 0.006f}, 0.002f, k_black, fm);
  return {{0.168f, -0.038f, 0.f}, {0.35f, -0.022f, 0.f}};
}

Weapon build_launcher(Mesh& m, const Frame& w) {
  const Mat fm = Mat::Flat;
  // Tube with the flared rear, wooden heat guard and a loaded rocket.
  const std::array<Turn, 9> tube = {{{-0.27f, 0.f}, {-0.27f, 0.036f}, {-0.2f, 0.018f}, {-0.12f, 0.0165f},
                                     {-0.12f, 0.022f}, {0.09f, 0.022f}, {0.09f, 0.0165f},
                                     {0.26f, 0.0165f}, {0.26f, 0.f}}};
  turned(m, w.o, w.x, tube, 9, k_olive_metal, fm);
  const std::array<Turn, 4> guard = {{{-0.115f, 0.0225f}, {-0.1f, 0.0245f}, {0.07f, 0.0245f}, {0.085f, 0.0225f}}};
  turned(m, w.o, w.x, guard, 9, k_wood, fm);
  const std::array<Turn, 7> rocket = {{{0.26f, 0.012f}, {0.31f, 0.012f}, {0.335f, 0.034f}, {0.375f, 0.036f},
                                       {0.45f, 0.012f}, {0.485f, 0.009f}, {0.49f, 0.f}}};
  turned(m, w.o, w.x, rocket, 9, rgb(88, 94, 58), fm);
  // Grips and the optical sight on the left side.
  m.beam(w.at(0.105f, -0.014f, 0.f), w.at(0.095f, -0.066f, 0.f), 0.0085f, 0.011f, k_black, fm);
  m.beam(w.at(0.175f, -0.014f, 0.f), w.at(0.17f, -0.058f, 0.f), 0.0075f, 0.009f, k_black, fm);
  bevel_box(m, w, {0.09f, 0.012f, -0.04f}, {0.15f, 0.052f, -0.018f}, 0.005f, k_black, fm);
  return {{0.1f, -0.046f, 0.f}, {0.172f, -0.042f, 0.f}};
}

/// The skeleton once posed.
struct Rig {
  Frame pelvis, chest, head;
  V3 hip[2], knee[2], ankle[2];     // 0 = left (-z), 1 = right (+z)
  V3 toe[2];                        // direction the boot points
  V3 shoulder[2], elbow[2], hand[2];
  Frame weapon;
};

Frame spine_at(const Rig& r, float y) {
  // Bends between the pelvis and the chest.
  constexpr float bend = 0.15f;
  const float t = std::clamp(y / (2.f * bend), 0.f, 1.f);
  const float k = t * t * (3.f - 2.f * t);
  Frame f = blend(r.pelvis, r.chest, k);
  f.o = y < bend ? r.pelvis.at(0.f, y, 0.f) : r.chest.at(0.f, y, 0.f);
  if (y > bend * 0.4f && y < bend * 1.6f) {
    const V3 a = r.pelvis.at(0.f, bend * 0.4f, 0.f);
    const V3 b = r.pelvis.at(0.f, bend, 0.f);
    const V3 c = r.chest.at(0.f, bend * 1.6f, 0.f);
    const float s = (y - bend * 0.4f) / (bend * 1.2f);
    f.o = lerp(lerp(a, b, s), lerp(b, c, s), s);
  }
  return f;
}

void add_leg(Mesh& m, const Rig& r, int i, const Palette& p, bool militia, bool pads) {
  const V3 thigh = normalize(r.knee[i] - r.hip[i]);
  const V3 shin = normalize(r.ankle[i] - r.knee[i]);
  // Forward side of the limb: the way the knee points.
  V3 front = (r.knee[i] - (r.hip[i] + r.ankle[i]) * 0.5f);
  front = front + r.toe[i] * 0.05f;
  const V3 hinge = normalize(cross(normalize(front), normalize(thigh + shin)));
  auto ring = [&](V3 c, V3 along, float f, float b, float s, Col col) {
    const V3 u = normalize(cross(along, hinge));
    return Ring{c, dot(u, front) < 0.f ? u * -1.f : u, hinge, f, b, s, 0.95f, col};
  };
  const V3 mid = normalize(thigh + shin);
  const float loose = militia ? 1.1f : 1.f;
  const Col c = p.pants;
  const std::array<Ring, 9> leg = {{
      ring(r.hip[i] - thigh * 0.03f, thigh, 0.05f, 0.052f, 0.05f, c * 0.8f),
      ring(r.hip[i] + thigh * 0.04f, thigh, 0.057f * loose, 0.06f * loose, 0.054f * loose, c * 0.92f),
      ring(lerp(r.hip[i], r.knee[i], 0.55f), thigh, 0.053f * loose, 0.05f * loose, 0.049f * loose, c),
      ring(lerp(r.hip[i], r.knee[i], 0.86f), thigh, 0.045f * loose, 0.041f * loose, 0.042f * loose, c * 0.95f),
      ring(r.knee[i], mid, 0.042f * loose, 0.037f * loose, 0.04f * loose, c),
      ring(lerp(r.knee[i], r.ankle[i], 0.22f), shin, 0.038f * loose, 0.041f * loose, 0.039f * loose, c),
      ring(lerp(r.knee[i], r.ankle[i], 0.5f), shin, 0.034f * loose, 0.043f * loose, 0.037f * loose, c),
      ring(lerp(r.knee[i], r.ankle[i], 0.74f), shin, 0.035f * loose, 0.037f * loose, 0.036f * loose, c * 0.95f),
      ring(lerp(r.knee[i], r.ankle[i], 0.84f), shin, 0.026f, 0.027f, 0.026f, c * 0.7f),
  }};
  loft(m, leg, 9, 2, p.cloth);
  // Cargo pocket on the outside of the thigh.
  const float out = i == 0 ? -1.f : 1.f;
  Frame t = frame_along(lerp(r.hip[i], r.knee[i], 0.6f), front - thigh * dot(front, thigh), thigh * -1.f);
  const float zs = dot(t.z, r.pelvis.z) * out > 0.f ? 1.f : -1.f;
  if (!militia) {
    bevel_box(m, t.moved(-0.004f, 0.f, zs * 0.05f), {0.028f, 0.034f, 0.01f}, 0.007f, c * 0.9f, p.cloth);
  }
  if (pads) {
    // Knee pad: a shell strapped round the front of the joint.
    Frame k = frame_along(r.knee[i], front, mid * -1.f);
    bevel_box(m, k.moved(0.036f, 0.002f, 0.f), {0.013f, 0.034f, 0.031f}, 0.012f, p.vest * 0.72f, Mat::Cloth);
    bevel_box(m, k.moved(0.f, 0.006f, 0.f), {0.043f, 0.0055f, 0.0425f}, 0.005f, p.vest * 0.55f, Mat::Flat);
  }
  // Boot: a shaft up the shin, then heel to toe.
  const Col b = p.boots;
  const V3 up = normalize(shin * -1.f);
  const V3 side = normalize(cross(r.toe[i], up));
  auto shaft = [&](V3 c0, float rad) {
    return Ring{c0, normalize(cross(up, side)) * -1.f, side, rad, rad * 1.05f, rad * 0.95f, 1.f, b};
  };
  const std::array<Ring, 3> shaft_rings = {{shaft(lerp(r.knee[i], r.ankle[i], 0.79f), 0.031f),
                                            shaft(lerp(r.knee[i], r.ankle[i], 0.9f), 0.029f),
                                            shaft(r.ankle[i] + shin * 0.012f, 0.031f)}};
  loft(m, shaft_rings, 8, 1, Mat::Flat);
  const V3 sole_up = normalize(cross(side, r.toe[i]) * -1.f);
  const V3 su = dot(sole_up, up) < 0.f ? sole_up * -1.f : sole_up;
  auto foot = [&](float x, float y, float h_up, float h_dn, float w) {
    return Ring{r.ankle[i] + r.toe[i] * x + su * y, su, side, h_up, h_dn, w, 0.72f, b};
  };
  const std::array<Ring, 6> foot_rings = {{foot(-0.042f, -0.02f, 0.012f, 0.01f, 0.014f),
                                           foot(-0.032f, -0.018f, 0.03f, 0.022f, 0.029f),
                                           foot(0.f, -0.017f, 0.034f, 0.023f, 0.03f),
                                           foot(0.045f, -0.022f, 0.022f, 0.018f, 0.034f),
                                           foot(0.085f, -0.026f, 0.014f, 0.014f, 0.031f),
                                           foot(0.103f, -0.028f, 0.006f, 0.006f, 0.014f)}};
  loft(m, foot_rings, 8, 1, Mat::Flat, true, true);
  // Sole.
  Frame s = frame_along(r.ankle[i] + su * -0.041f + r.toe[i] * 0.03f, r.toe[i], su);
  bevel_box(m, s, {0.07f, 0.0045f, 0.032f}, 0.004f, b * 0.5f, Mat::Flat);
}

void add_arm(Mesh& m, const Rig& r, int i, const Palette& p, bool rolled_sleeve, V3 grip_dir) {
  const V3 upper = normalize(r.elbow[i] - r.shoulder[i]);
  const V3 lower = normalize(r.hand[i] - r.elbow[i]);
  V3 hinge = cross(upper, lower);
  hinge = length(hinge) < 1e-3f ? r.chest.z : normalize(hinge);
  auto ring = [&](V3 c, V3 along, float a, float b, Col col) {
    return Ring{c, normalize(cross(along, hinge)), hinge, a, a, b, 1.f, col};
  };
  const V3 mid = normalize(upper + lower);
  const V3 wrist = r.hand[i] - lower * 0.026f;
  const Col c = p.uniform;
  const std::array<Ring, 8> arm = {{
      ring(r.shoulder[i] - upper * 0.044f, upper, 0.012f, 0.012f, c),
      ring(r.shoulder[i] - upper * 0.028f, upper, 0.034f, 0.033f, c),
      ring(r.shoulder[i] - upper * 0.002f, upper, 0.042f, 0.04f, c),
      ring(lerp(r.shoulder[i], r.elbow[i], 0.35f), upper, 0.041f, 0.038f, c),
      ring(lerp(r.shoulder[i], r.elbow[i], 0.8f), upper, 0.034f, 0.033f, c * 0.94f),
      ring(r.elbow[i], mid, 0.033f, 0.032f, c),
      ring(lerp(r.elbow[i], wrist, 0.4f), lower, 0.032f, 0.03f, c),
      ring(lerp(r.elbow[i], wrist, rolled_sleeve ? 0.5f : 0.95f), lower, 0.026f, 0.025f, c * 0.9f),
  }};
  loft(m, arm, 8, 2, p.cloth, true, rolled_sleeve);
  if (rolled_sleeve) {
    const std::array<Ring, 3> bare = {{ring(lerp(r.elbow[i], wrist, 0.45f), lower, 0.021f, 0.021f, p.skin),
                                       ring(lerp(r.elbow[i], wrist, 0.7f), lower, 0.02f, 0.019f, p.skin),
                                       ring(wrist, lower, 0.0155f, 0.017f, p.skin)}};
    loft(m, bare, 7, 1, Mat::Skin);
  }
  // Hand closed round what it holds: palm plus curled fingers.
  Frame h = frame_along(r.hand[i], lower, grip_dir);
  bevel_box(m, h.moved(-0.006f, 0.f, 0.f), {0.024f, 0.019f, 0.017f}, 0.009f, p.glove, Mat::Skin);
  bevel_box(m, h.moved(0.014f, 0.004f, 0.f), {0.013f, 0.017f, 0.0205f}, 0.007f, p.glove * 0.9f, Mat::Skin);
}

void add_head(Mesh& m, const Frame& h, const Palette& p, const SoldierLook& look, Headgear gear) {
  auto ring = [&](float y, float x, float f, float b, float s, Col c, float sq = 1.f) {
    return Ring{h.at(x, y, 0.f), h.x, h.z, f, b, s, sq, c};
  };
  const Col skin = p.skin;
  const bool beard = look.militia && look.seed % 3 != 0;
  const Col jaw = beard ? mix(p.hair, skin, 0.2f) : skin * 0.96f;
  const std::array<Ring, 8> skull = {{ring(-0.07f, 0.02f, 0.016f, 0.014f, 0.016f, jaw * 0.85f),
                                      ring(-0.06f, 0.014f, 0.031f, 0.03f, 0.028f, jaw),
                                      ring(-0.036f, 0.004f, 0.045f, 0.042f, 0.038f, jaw, 0.92f),
                                      ring(-0.012f, 0.f, 0.048f, 0.052f, 0.0435f, skin),
                                      ring(0.012f, 0.f, 0.0465f, 0.056f, 0.0445f, skin),
                                      ring(0.036f, 0.f, 0.046f, 0.054f, 0.043f, skin),
                                      ring(0.056f, -0.004f, 0.034f, 0.042f, 0.034f, p.hair),
                                      ring(0.068f, -0.006f, 0.01f, 0.012f, 0.01f, p.hair)}};
  loft(m, skull, 12, 2, Mat::Skin, true, true);
  // Nose, eyes under the brow, mouth.
  bevel_box(m, h.moved(0.0495f, -0.014f, 0.f).pitched(0.28f), {0.0085f, 0.013f, 0.0065f}, 0.005f,
            skin * 1.03f, Mat::Skin, 0.6f);
  bevel_box(m, h.moved(0.0445f, 0.012f, 0.f), {0.006f, 0.0045f, 0.03f}, 0.004f, skin * 0.86f, Mat::Skin);
  for (float z : {-0.0165f, 0.0165f}) {
    bevel_box(m, h.moved(0.0445f, 0.0025f, z), {0.0035f, 0.004f, 0.0075f}, 0.0025f, rgb(34, 28, 26), Mat::Flat);
  }
  bevel_box(m, h.moved(0.0455f, -0.037f, 0.f), {0.003f, 0.0025f, 0.012f}, 0.002f, jaw * 0.62f, Mat::Flat);

  const Col g = p.helmet;
  if (gear == Headgear::Helmet) {
    // Shell with a high brow, ear cut-outs and a lower nape.
    const Frame hf = h.moved(-0.006f, 0.f, 0.f);
    constexpr int segs = 16;
    auto rim_y = [](float ang) {
      const float c = std::cos(ang);
      const float front = std::max(0.f, c);
      const float rear = std::max(0.f, -c);
      return 0.004f + 0.018f * front * front - 0.03f * rear;
    };
    const std::array<float, 8> up = {-0.02f, 0.f, 0.f, 0.24f, 0.5f, 0.74f, 0.92f, 1.f};
    const std::array<float, 8> out = {0.9f, 0.97f, 1.045f, 1.03f, 0.95f, 0.76f, 0.44f, 0.03f};
    skin_grid(
        m, 8, segs,
        [&](int r, int s) {
          const float ang = 2.f * k_pi * static_cast<float>(s) / segs;
          const float y0 = rim_y(ang);
          const float y = y0 + (0.09f - y0) * up[static_cast<std::size_t>(r)];
          const float k = out[static_cast<std::size_t>(r)];
          return hf.at(std::cos(ang) * 0.07f * k, y, std::sin(ang) * 0.0605f * k);
        },
        [&](int r) { return hf.at(0.f, r < 2 ? 0.05f : 0.02f, 0.f); },
        [&](int r, int) { return r < 2 ? g * 0.45f : r == 2 ? g * 0.8f : g; }, Mat::Camo);
    // Goggles pushed up on the front, strap round the shell.
    const Frame gg = hf.moved(0.066f, 0.05f, 0.f).pitched(0.3f);
    bevel_box(m, gg, {0.0095f, 0.0145f, 0.037f}, 0.008f, k_black, Mat::Flat);
    bevel_box(m, gg.moved(0.0065f, 0.001f, 0.f), {0.0055f, 0.0095f, 0.031f}, 0.005f,
              look.seed % 3 == 0 ? rgb(176, 122, 58) : rgb(74, 92, 104), Mat::Flat);
    const std::array<Ring, 2> strap = {{Ring{hf.at(0.f, 0.041f, 0.f), hf.x, hf.z, 0.0705f, 0.0715f, 0.0625f, 1.f, k_black},
                                        Ring{hf.at(0.f, 0.053f, 0.f), hf.x, hf.z, 0.0675f, 0.0685f, 0.06f, 1.f, k_black}}};
    loft(m, strap, 16, 1, Mat::Flat);
    // Ear cups and chin strap.
    for (float side : {-1.f, 1.f}) {
      bevel_box(m, h.moved(-0.004f, -0.012f, side * 0.051f), {0.02f, 0.024f, 0.0115f}, 0.009f,
                rgb(70, 72, 58), Mat::Flat);
      m.beam(h.at(0.008f, 0.f, side * 0.0475f), h.at(0.03f, -0.057f, side * 0.022f), 0.003f, 0.0055f,
             rgb(60, 56, 44), Mat::Flat);
    }
    m.beam(h.at(0.031f, -0.06f, -0.023f), h.at(0.031f, -0.06f, 0.023f), 0.007f, 0.004f, rgb(60, 56, 44),
           Mat::Flat);
    return;
  }
  auto cloth_ring = [&](float y, float x, float f, float b, float s, Col c) {
    return Ring{h.at(x, y, 0.f), h.x, h.z, f, b, s, 0.96f, c};
  };
  if (gear == Headgear::Shemagh) {
    // Wrapped round the head and across the face, loose at the neck.
    const std::array<Ring, 5> crown = {{cloth_ring(0.012f, -0.004f, 0.056f, 0.064f, 0.055f, g * 0.75f),
                                        cloth_ring(0.024f, -0.004f, 0.061f, 0.068f, 0.059f, g),
                                        cloth_ring(0.05f, -0.006f, 0.056f, 0.064f, 0.054f, g * 1.04f),
                                        cloth_ring(0.074f, -0.008f, 0.036f, 0.044f, 0.036f, g),
                                        cloth_ring(0.084f, -0.01f, 0.006f, 0.008f, 0.006f, g)}};
    loft(m, crown, 12, 2, Mat::Cloth, true, true);
    const std::array<Ring, 5> face = {{cloth_ring(-0.012f, 0.f, 0.057f, 0.058f, 0.05f, g * 0.92f),
                                       cloth_ring(-0.03f, 0.f, 0.055f, 0.057f, 0.05f, g),
                                       cloth_ring(-0.058f, 0.004f, 0.046f, 0.056f, 0.05f, g * 0.96f),
                                       cloth_ring(-0.088f, 0.f, 0.062f, 0.068f, 0.072f, g),
                                       cloth_ring(-0.108f, 0.f, 0.05f, 0.058f, 0.066f, g * 0.7f)}};
    loft(m, face, 12, 2, Mat::Cloth, true, false);
    const std::array<Ring, 4> tail = {{Ring{h.at(-0.055f, 0.02f, 0.02f), h.x, h.z, 0.012f, 0.012f, 0.022f, 1.f, g},
                                       Ring{h.at(-0.074f, -0.03f, 0.028f), h.x, h.z, 0.011f, 0.011f, 0.028f, 1.f, g},
                                       Ring{h.at(-0.084f, -0.09f, 0.034f), h.x, h.z, 0.01f, 0.01f, 0.03f, 1.f, g * 0.94f},
                                       Ring{h.at(-0.08f, -0.14f, 0.04f), h.x, h.z, 0.003f, 0.003f, 0.02f, 1.f, g * 0.9f}}};
    loft(m, tail, 6, 1, Mat::Cloth);
  } else if (gear == Headgear::Turban) {
    for (int k = 0; k < 3; ++k) {
      // Overlapping coils, each tipped a little differently.
      const float y = 0.026f + 0.02f * static_cast<float>(k);
      const float r0 = 0.069f - 0.009f * static_cast<float>(k);
      const Frame c = h.moved(-0.004f, y, 0.f).rolled(k == 1 ? 0.22f : -0.18f).pitched(0.08f);
      const Col shade = g * (k == 1 ? 0.93f : 1.03f);
      const std::array<Ring, 4> coil = {{Ring{c.at(0, -0.017f, 0), c.x, c.z, r0 * 0.8f, r0 * 0.84f, r0 * 0.76f, 1.f, shade * 0.7f},
                                         Ring{c.at(0, -0.006f, 0), c.x, c.z, r0, r0 * 1.05f, r0 * 0.94f, 1.f, shade},
                                         Ring{c.at(0, 0.008f, 0), c.x, c.z, r0 * 0.98f, r0 * 1.02f, r0 * 0.92f, 1.f, shade},
                                         Ring{c.at(0, 0.02f, 0), c.x, c.z, r0 * 0.55f, r0 * 0.6f, r0 * 0.52f, 1.f, shade * 0.9f}}};
      loft(m, coil, 12, 1, Mat::Cloth, false, true);
    }
  } else {
    // Knitted cap, or a field cap with a peak.
    const bool cap = gear == Headgear::Cap;
    const std::array<Ring, 5> crown = {{cloth_ring(0.014f, -0.004f, 0.0535f, 0.062f, 0.051f, g * 0.7f),
                                        cloth_ring(0.022f, -0.004f, 0.057f, 0.065f, 0.0545f, g * 0.9f),
                                        cloth_ring(0.048f, -0.004f, cap ? 0.056f : 0.053f, 0.06f, 0.052f, g),
                                        cloth_ring(0.07f, -0.006f, cap ? 0.045f : 0.036f, 0.044f, 0.038f, g),
                                        cloth_ring(cap ? 0.075f : 0.08f, -0.008f, 0.008f, 0.008f, 0.008f, g)}};
    loft(m, crown, 12, 2, Mat::Cloth, false, true);
    if (cap) {
      const Frame pk = h.moved(0.07f, 0.018f, 0.f).pitched(-0.22f);
      bevel_box(m, pk, {0.03f, 0.0035f, 0.036f}, 0.003f, g * 0.85f, Mat::Cloth);
    }
  }
}

/// Pouches, packs and straps, placed round the torso.
struct Rigging {
  Mesh& m;
  const Rig& r;
  /// Point on a belt round the body: height on the spine, angle from the
  /// front (positive to the right) and distance out.
  [[nodiscard]] Frame around(float y, float ang, float fx, float fz) const {
    const Frame s = spine_at(r, y);
    const float c = std::cos(ang);
    const float n = std::sin(ang);
    return Frame{s.at(c * fx, 0.f, n * fz), s.x, s.y, s.z}.yawed(-ang);
  }
  void pouch(float y, float ang, float fx, float fz, V3 half, Col col, Mat mat = Mat::Cloth) const {
    const Frame f = around(y, ang, fx, fz);
    bevel_box(m, f.moved(half.x * 0.7f, 0.f, 0.f), half, std::min(half.x, 0.008f), col, mat);
    // Flap.
    bevel_box(m, f.moved(half.x * 0.7f + 0.002f, half.y * 0.72f, 0.f),
              {half.x + 0.001f, half.y * 0.34f, half.z + 0.0015f}, 0.004f, col * 1.1f, mat);
  }
};

void add_torso(Mesh& m, const Rig& r, const Palette& p, const SoldierLook& look) {
  auto ring = [&](float y, float f, float b, float s, Col c, float sq = 0.86f) {
    const Frame k = spine_at(r, y);
    return Ring{k.o, k.x, k.z, f, b, s, sq, c};
  };
  const Col u = p.uniform;
  // Seat and hips belong to the trousers.
  const std::array<Ring, 4> hips = {{ring(-0.045f, 0.03f, 0.036f, 0.05f, p.pants * 0.75f),
                                     ring(-0.018f, 0.06f, 0.066f, 0.092f, p.pants * 0.92f),
                                     ring(0.03f, 0.063f, 0.068f, 0.094f, p.pants),
                                     ring(0.07f, 0.059f, 0.06f, 0.085f, p.pants)}};
  loft(m, hips, 12, 2, p.cloth, true, false);
  if (look.militia) {
    // Loose shirt worn over the belt.
    const std::array<Ring, 7> shirt = {{ring(-0.03f, 0.078f, 0.082f, 0.108f, u * 0.7f),
                                        ring(-0.012f, 0.077f, 0.082f, 0.108f, u * 0.92f),
                                        ring(0.07f, 0.069f, 0.068f, 0.095f, u * 0.96f),
                                        ring(0.17f, 0.074f, 0.07f, 0.102f, u),
                                        ring(0.25f, 0.071f, 0.07f, 0.112f, u),
                                        ring(0.3f, 0.054f, 0.06f, 0.098f, u),
                                        ring(0.325f, 0.034f, 0.038f, 0.044f, u * 0.85f)}};
    loft(m, shirt, 14, 2, p.cloth, true, false);
  } else {
    const std::array<Ring, 6> shirt = {{ring(0.055f, 0.062f, 0.063f, 0.088f, u * 0.85f),
                                        ring(0.12f, 0.066f, 0.063f, 0.092f, u),
                                        ring(0.2f, 0.072f, 0.068f, 0.104f, u),
                                        ring(0.265f, 0.066f, 0.068f, 0.116f, u),
                                        ring(0.302f, 0.052f, 0.058f, 0.098f, u),
                                        ring(0.33f, 0.034f, 0.038f, 0.042f, u * 0.85f)}};
    loft(m, shirt, 12, 2, p.cloth);
  }
  // Neck.
  {
    const Frame c = r.chest;
    const std::array<Ring, 3> neck = {{Ring{c.at(0.f, 0.3f, 0.f), c.x, c.z, 0.03f, 0.032f, 0.031f, 1.f, p.skin * 0.8f},
                                       Ring{c.at(0.004f, 0.335f, 0.f), c.x, c.z, 0.026f, 0.028f, 0.027f, 1.f, p.skin * 0.85f},
                                       Ring{r.head.at(-0.004f, -0.045f, 0.f), r.head.x, r.head.z, 0.028f, 0.03f, 0.028f, 1.f, p.skin * 0.8f}}};
    loft(m, neck, 8, 2, Mat::Skin);
  }

  const Rigging gear{m, r};
  const Col v = p.vest;
  if (!look.militia) {
    // Plate carrier: thick front and back with a clear top edge.
    const std::array<Ring, 6> carrier = {{ring(0.082f, 0.07f, 0.07f, 0.092f, v * 0.55f, 0.7f),
                                          ring(0.09f, 0.081f, 0.078f, 0.103f, v * 0.8f, 0.7f),
                                          ring(0.16f, 0.09f, 0.084f, 0.112f, v, 0.68f),
                                          ring(0.235f, 0.087f, 0.084f, 0.108f, v, 0.68f),
                                          ring(0.276f, 0.075f, 0.076f, 0.088f, v * 1.04f, 0.68f),
                                          ring(0.284f, 0.06f, 0.062f, 0.075f, v * 0.7f, 0.7f)}};
    loft(m, carrier, 16, 2, Mat::Cloth, true, true);
    // Shoulder straps.
    for (float z : {-0.055f, 0.055f}) {
      const Frame c = r.chest;
      const std::array<V3, 5> run = {c.at(0.07f, 0.262f, z), c.at(0.05f, 0.31f, z * 1.02f),
                                     c.at(-0.005f, 0.328f, z * 1.05f), c.at(-0.055f, 0.31f, z * 1.02f),
                                     c.at(-0.073f, 0.262f, z)};
      for (std::size_t i = 0; i + 1 < run.size(); ++i) {
        m.beam(run[i], run[i + 1], 0.0165f, 0.0065f, v * 1.03f, Mat::Cloth);
      }
    }
    // Belt with buckle.
    const std::array<Ring, 2> belt = {{ring(0.04f, 0.071f, 0.074f, 0.1f, v * 0.6f),
                                       ring(0.066f, 0.069f, 0.071f, 0.097f, v * 0.66f)}};
    loft(m, belt, 14, 1, Mat::Cloth);
    // Three magazine pouches, admin pouch, radio, grenades.
    for (int i = -1; i <= 1; ++i) {
      gear.pouch(0.13f, static_cast<float>(i) * 0.44f, 0.09f, 0.104f, {0.013f, 0.033f, 0.02f}, v * 0.88f);
    }
    gear.pouch(0.222f, 0.12f, 0.085f, 0.1f, {0.008f, 0.02f, 0.03f}, v * 0.94f);
    const Frame rad = gear.around(0.21f, -0.62f, 0.09f, 0.108f);
    bevel_box(m, rad.moved(0.008f, 0.f, 0.f), {0.012f, 0.03f, 0.015f}, 0.004f, rgb(48, 50, 44), Mat::Flat);
    m.beam(rad.at(0.01f, 0.028f, 0.008f), rad.at(0.004f, 0.1f, 0.01f), 0.0022f, 0.0022f, k_black, Mat::Flat);
    // Hip pouches, dump pouch, holster.
    gear.pouch(0.035f, 1.3f, 0.072f, 0.1f, {0.012f, 0.03f, 0.022f}, v * 0.8f);
    gear.pouch(0.035f, -1.25f, 0.072f, 0.1f, {0.013f, 0.032f, 0.026f}, v * 0.86f);
    gear.pouch(0.035f, 2.5f, 0.075f, 0.1f, {0.014f, 0.026f, 0.028f}, v * 0.82f);
    gear.pouch(0.035f, -2.4f, 0.075f, 0.1f, {0.012f, 0.026f, 0.024f}, v * 0.9f);
  } else {
    // Chest rig: a row of long pouches on a harness, or a bandolier.
    const bool bandolier = look.role == UnitRole::Heavy;
    const Frame c = r.chest;
    if (!bandolier) {
      const std::array<Ring, 2> band = {{ring(0.105f, 0.077f, 0.074f, 0.103f, v * 0.8f),
                                         ring(0.175f, 0.08f, 0.076f, 0.107f, v * 0.9f)}};
      loft(m, band, 14, 1, Mat::Cloth);
      for (int i = -2; i <= 2; ++i) {
        gear.pouch(0.138f, static_cast<float>(i) * 0.36f, 0.08f, 0.106f, {0.012f, 0.036f, 0.0165f}, v);
      }
      for (float z : {-0.05f, 0.05f}) {
        m.beam(c.at(0.078f, 0.175f, z), c.at(0.048f, 0.318f, z * 1.1f), 0.012f, 0.005f, v * 0.85f, Mat::Cloth);
        m.beam(c.at(0.048f, 0.318f, z * 1.1f), c.at(-0.06f, 0.312f, z), 0.012f, 0.005f, v * 0.85f, Mat::Cloth);
        m.beam(c.at(-0.06f, 0.312f, z), c.at(-0.078f, 0.17f, z * -0.6f), 0.012f, 0.005f, v * 0.85f, Mat::Cloth);
      }
    } else {
      for (float s : {-1.f, 1.f}) {
        const std::array<V3, 4> run = {c.at(0.02f, 0.325f, s * 0.07f), c.at(0.079f, 0.25f, s * 0.045f),
                                       c.at(0.082f, 0.16f, s * -0.02f), c.at(0.06f, 0.075f, s * -0.08f)};
        for (std::size_t i = 0; i + 1 < run.size(); ++i) {
          m.beam(run[i], run[i + 1], 0.0145f, 0.006f, rgb(176, 138, 66), Mat::Cloth);
        }
      }
    }
    const std::array<Ring, 2> belt = {{ring(0.045f, 0.075f, 0.076f, 0.1f, rgb(58, 44, 32)),
                                       ring(0.063f, 0.074f, 0.075f, 0.099f, rgb(58, 44, 32))}};
    loft(m, belt, 14, 1, Mat::Cloth);
  }

  // Backpacks by job.
  const Frame b = r.chest;
  auto pack = [&](V3 half, float y, Col col, bool roll) {
    const Frame f = b.moved(-0.082f - half.x, y, 0.f);
    bevel_box(m, f, half, 0.018f, col, Mat::Cloth, 0.88f);
    bevel_box(m, f.moved(-0.004f, half.y * 0.86f, 0.f), {half.x * 0.96f, half.y * 0.2f, half.z * 0.93f},
              0.009f, col * 1.1f, Mat::Cloth);
    bevel_box(m, f.moved(-half.x - 0.008f, -half.y * 0.3f, 0.f), {0.012f, half.y * 0.45f, half.z * 0.62f},
              0.008f, col * 0.9f, Mat::Cloth);
    for (float z : {-0.45f, 0.45f}) {
      m.beam(f.at(-half.x - 0.004f, half.y * 0.95f, half.z * z), f.at(-half.x - 0.005f, -half.y * 0.9f, half.z * z),
             0.006f, 0.003f, col * 0.65f, Mat::Flat);
    }
    if (roll) {
      const V3 a = f.at(-0.004f, -half.y - 0.018f, -half.z * 1.12f);
      const V3 e = f.at(-0.004f, -half.y - 0.018f, half.z * 1.12f);
      m.cylinder_axis(a, e, 0.021f, 8, mix(col, rgb(96, 100, 74), 0.5f), Mat::Cloth);
    }
  };
  switch (look.role) {
    case UnitRole::Medic:
      pack({0.036f, 0.092f, 0.074f}, 0.195f, p.pack, false);
      bevel_box(m, b.moved(-0.172f, 0.215f, 0.f), {0.004f, 0.026f, 0.026f}, 0.003f, rgb(232, 230, 222), Mat::Flat);
      bevel_box(m, b.moved(-0.177f, 0.215f, 0.f), {0.0025f, 0.018f, 0.006f}, 0.001f, rgb(190, 32, 30), Mat::Flat);
      bevel_box(m, b.moved(-0.177f, 0.215f, 0.f), {0.0025f, 0.006f, 0.018f}, 0.001f, rgb(190, 32, 30), Mat::Flat);
      break;
    case UnitRole::AntiTank:
      // Two spare rockets in a carrier.
      pack({0.024f, 0.07f, 0.06f}, 0.16f, p.pack, false);
      for (float z : {-0.032f, 0.032f}) {
        const std::array<Turn, 6> rocket = {{{0.f, 0.012f}, {0.13f, 0.012f}, {0.15f, 0.03f}, {0.19f, 0.031f},
                                             {0.255f, 0.01f}, {0.275f, 0.f}}};
        turned(m, b.at(-0.115f, 0.11f, z), b.y + b.z * (z * 2.f), rocket, 8, rgb(88, 94, 58), Mat::Flat);
      }
      break;
    case UnitRole::Heavy:
      pack({0.034f, 0.076f, 0.07f}, 0.18f, p.pack, true);
      break;
    case UnitRole::Lead:
      pack({0.028f, 0.07f, 0.06f}, 0.19f, p.pack, false);
      m.beam(b.at(-0.11f, 0.25f, -0.05f), b.at(-0.13f, 0.52f, -0.06f), 0.0025f, 0.0025f, k_black, Mat::Flat);
      break;
    default:
      if (!look.militia || look.seed % 3 == 1) {
        pack({0.03f, 0.078f, 0.066f}, 0.185f, p.pack, look.seed % 2 == 0);
      }
      break;
  }
}

}  // namespace

float soldier_muzzle_height(float crouch) { return 0.755f - 0.2f * crouch; }

void build_soldier(Mesh& out, const SoldierLook& look, const SoldierPose& pose) {
  std::uint32_t s = look.seed * 2654435761u + 7u;
  const Palette p = palette_for(look, s);
  const float dead = std::clamp(pose.dead, 0.f, 1.f);
  const float run = std::clamp(pose.run, 0.f, 1.f) * (1.f - dead);
  const float c = std::clamp(pose.crouch, 0.f, 1.f) * (1.f - run * 0.8f) * (1.f - dead);
  const float aim = std::clamp(pose.aim, 0.f, 1.f) * (1.f - run) * (1.f - dead);
  const bool launcher = look.role == UnitRole::AntiTank && !pose.mounted;
  auto mixf = [](float a, float b, float t) { return a + (b - a) * t; };

  Rig r;
  // Pelvis: lower on a knee, bobbing on the run.
  const float bob = run * 0.022f * std::cos(2.f * pose.walk);
  r.pelvis.o = {mixf(0.f, -0.03f, c), mixf(0.478f, 0.268f, c) - 0.012f * run + bob, 0.f};
  const float blade = mixf(0.12f, pose.mounted ? 0.f : launcher ? 0.35f : 0.6f, aim) * (1.f - run * 0.6f);
  const float lean = mixf(mixf(0.05f, 0.13f, aim), 0.2f, c) + 0.2f * run;
  const float swing = run * 0.16f * std::sin(pose.walk);
  Frame base;
  r.pelvis = Frame{r.pelvis.o, base.x, base.y, base.z}.yawed(-blade * 0.45f - swing).pitched(-lean * 0.35f);
  {
    // Lean is always toward the front, whatever way the hips are turned.
    Frame ch = Frame{r.pelvis.at(0.f, 0.f, 0.f), base.x, base.y, base.z}.pitched(-lean);
    ch = ch.yawed(-blade + swing);
    r.chest = ch;
    // Chest coordinates are measured from the pelvis, so shift the chest to
    // meet the lower spine half way up.
    r.chest.o = r.pelvis.at(0.f, 0.15f, 0.f) - ch.y * 0.15f;
  }

  // Feet.
  for (int i = 0; i < 2; ++i) {
    const float side = i == 0 ? -1.f : 1.f;
    r.hip[i] = r.pelvis.at(0.f, 0.f, side * 0.052f);
    const V3 stand = i == 0 ? V3{0.09f, 0.045f, -0.085f} : V3{-0.1f, 0.045f, 0.085f};
    const V3 kneel = i == 0 ? V3{0.165f, 0.045f, -0.085f} : V3{-0.235f, 0.075f, 0.075f};
    V3 ankle = lerp(stand, kneel, c);
    const float toe_out = i == 0 ? mixf(0.12f, 0.1f, c) : mixf(-0.55f, -0.12f, c);
    float toe_down = i == 1 ? 1.05f * c : 0.f;
    if (run > 0.f) {
      const float ph = pose.walk + (i == 0 ? 0.f : k_pi);
      const float sn = std::sin(ph);
      const V3 step{0.24f * std::cos(ph) - 0.03f, 0.045f + std::max(0.f, -sn) * 0.17f, side * 0.05f};
      ankle = lerp(ankle, step, run);
      const float pitch = std::max(0.f, -sn) * 0.9f + std::max(0.f, -std::cos(ph)) * 0.5f -
                          std::max(0.f, std::cos(ph)) * 0.25f;
      toe_down = mixf(toe_down, pitch, run);
    }
    V3 pole = lerp(V3{1.f, 0.35f, side * 0.12f}, i == 0 ? V3{0.6f, 1.f, -0.1f} : V3{0.8f, -1.f, 0.1f}, c);
    pole = lerp(pole, V3{1.f, 0.4f, 0.f}, run);
    r.ankle[i] = ankle;
    r.knee[i] = bend_joint(r.hip[i], r.ankle[i], 0.228f, 0.232f, pole);
    const float yaw = mixf(toe_out, 0.f, run);
    const Frame boot = base.yawed(yaw).pitched(-toe_down);
    r.toe[i] = boot.x;
  }

  // Shoulders and weapon.
  r.shoulder[0] = r.chest.at(0.f, 0.272f, -0.108f);
  r.shoulder[1] = r.chest.at(0.f, 0.272f, 0.108f);
  const V3 world_up{0.f, 1.f, 0.f};
  Frame aimed, carried;
  if (launcher) {
    aimed = frame_along(r.chest.at(-0.005f, 0.355f, 0.075f), {1.f, 0.02f, 0.f}, world_up);
    carried = frame_along(r.chest.at(0.07f, 0.13f, 0.1f), {0.5f, 0.62f, -0.55f}, {-0.5f, 0.6f, 0.f});
  } else {
    aimed = frame_along(r.chest.at(0.048f, 0.285f, 0.062f), {1.f, 0.f, -0.03f}, world_up);
    const Frame ready = frame_along(r.chest.at(0.075f, 0.24f, 0.085f), {0.72f, -0.52f, -0.42f}, {0.5f, 0.8f, 0.f});
    const Frame port = frame_along(r.chest.at(0.085f, 0.115f, 0.13f), {0.42f, 0.46f, -0.74f}, {-0.4f, 0.85f, 0.2f});
    carried = blend(ready, port, run);
  }
  r.weapon = blend(carried, aimed, aim);
  r.weapon.o = r.weapon.o - r.weapon.x * (0.022f * std::clamp(pose.recoil, 0.f, 1.f));
  Frame held = r.weapon;
  if (dead > 0.f) {
    // Dropped beside the body, lying on its side.
    const Frame ground = frame_along({look.seed % 2 == 0 ? 0.12f : -0.05f, 0.022f, 0.3f}, {0.8f, 0.f, 0.5f},
                                     {0.45f, 0.15f, -0.8f});
    held = blend(r.weapon, ground, std::min(1.f, dead * 1.3f));
  }
  Mesh gun;
  gun.coarse = !look.close_up;
  Weapon w;
  const bool wood = look.militia;
  switch (look.role) {
    case UnitRole::Heavy: w = build_machine_gun(gun, held, wood); break;
    case UnitRole::AntiTank: w = build_launcher(gun, held); break;
    case UnitRole::Marksman: w = build_marksman_rifle(gun, held, wood); break;
    case UnitRole::Assault: w = build_rifle(gun, held, false, true, !look.militia); break;
    case UnitRole::Medic: w = build_rifle(gun, held, wood, true, false); break;
    default: w = build_rifle(gun, held, wood, false, false); break;
  }
  r.hand[1] = r.weapon.at(w.grip);
  r.hand[0] = r.weapon.at(w.fore);
  if (dead > 0.f) {
    r.hand[0] = lerp(r.hand[0], r.chest.at(0.f, 0.44f, -0.23f), dead);
    r.hand[1] = lerp(r.hand[1], r.chest.at(0.05f, 0.09f, 0.26f), dead);
    // One knee drawn up to the side.
    r.ankle[0] = lerp(r.ankle[0], V3{0.01f, 0.03f, -0.1f}, dead);
    r.ankle[1] = lerp(r.ankle[1], V3{0.05f, 0.13f, 0.12f}, dead);
    r.knee[0] = bend_joint(r.hip[0], r.ankle[0], 0.228f, 0.232f, {0.3f, 0.f, -1.f});
    r.knee[1] = bend_joint(r.hip[1], r.ankle[1], 0.228f, 0.232f, {0.35f, 0.f, 1.f});
    r.toe[0] = normalize(lerp(r.toe[0], V3{0.5f, -0.6f, -0.6f}, dead));
    r.toe[1] = normalize(lerp(r.toe[1], V3{0.5f, -0.5f, 0.7f}, dead));
  }
  if (pose.mounted) {
    r.hand[0] = {0.14f, 0.545f, -0.042f};
    r.hand[1] = {0.14f, 0.545f, 0.042f};
  }
  r.elbow[1] = bend_joint(r.shoulder[1], r.hand[1], 0.15f, 0.158f, r.chest.dir({-0.45f, -1.f, 0.75f}));
  r.elbow[0] = bend_joint(r.shoulder[0], r.hand[0], 0.15f, 0.158f, r.chest.dir({0.05f, -1.f, -0.45f}));

  // Head: eyes level toward the target, cheek on the stock when aiming.
  {
    const V3 at = r.chest.at(0.022f, 0.405f, 0.f) + V3{0.018f * aim, -0.008f * aim, 0.f};
    Frame level{at, base.x, base.y, base.z};
    level = level.pitched(-0.05f - 0.06f * aim).rolled(launcher ? -0.06f * aim : 0.14f * aim);
    level.o = level.o + V3{0.f, 0.f, (launcher ? -0.004f : 0.016f) * aim};
    if (dead > 0.f) {
      Frame limp{r.chest.at(0.01f, 0.4f, -0.01f), r.chest.x, r.chest.y, r.chest.z};
      level = blend(level, limp.yawed(0.8f), dead);
    }
    r.head = level;
  }

  Headgear gear = Headgear::Helmet;
  if (look.militia) {
    static constexpr Headgear kinds[] = {Headgear::Shemagh, Headgear::Cap, Headgear::Beanie,
                                         Headgear::Turban, Headgear::Shemagh};
    gear = kinds[(look.seed / 2) % 5];
  }
  Mesh body;
  body.coarse = !look.close_up;
  body.tris.reserve(3600);
  for (int i = 0; i < 2; ++i) {
    add_leg(body, r, i, p, look.militia, !look.militia);
  }
  add_torso(body, r, p, look);
  add_arm(body, r, 1, p, look.militia && look.seed % 2 == 1, r.weapon.x);
  add_arm(body, r, 0, p, look.militia && look.seed % 2 == 1, r.weapon.x);
  add_head(body, r.head, p, look, gear);
  if (look.role == UnitRole::Medic) {
    // White armband with a red cross on the left arm.
    const V3 along = normalize(r.elbow[0] - r.shoulder[0]);
    const Frame a = frame_along(lerp(r.shoulder[0], r.elbow[0], 0.42f), r.chest.x, along * -1.f);
    const std::array<Ring, 2> band = {{Ring{a.at(0, -0.018f, 0), a.x, a.z, 0.043f, 0.043f, 0.041f, 1.f, rgb(232, 230, 222)},
                                       Ring{a.at(0, 0.018f, 0), a.x, a.z, 0.044f, 0.044f, 0.042f, 1.f, rgb(232, 230, 222)}}};
    loft(body, band, 10, 1, Mat::Flat);
    bevel_box(body, a.moved(0.f, 0.f, -0.043f), {0.004f, 0.013f, 0.002f}, 0.001f, rgb(190, 32, 30), Mat::Flat);
    bevel_box(body, a.moved(0.f, 0.f, -0.043f), {0.013f, 0.004f, 0.002f}, 0.001f, rgb(190, 32, 30), Mat::Flat);
  }

  if (dead > 0.f) {
    // The body goes down about the feet, forward or back, and ends lying
    // flat with the middle roughly where the soldier stood.
    const float way = look.seed % 3 == 0 ? 1.f : -1.f;
    const float fall = dead * dead * (3.f - 2.f * dead);
    const Frame lying = Frame{}.pitched(way * fall * 1.53f);
    const V3 shift{way * 0.42f * fall, 0.1f * fall, 0.f};
    for (auto& t : body.tris) {
      for (auto& v : t.v) {
        v.p = lying.at(v.p) + shift;
        v.p.y = std::max(v.p.y, 0.006f);
        v.n = lying.dir(v.n);
        v.c = v.c * (1.f - 0.2f * dead);
      }
    }
  }
  if (!pose.mounted) {
    body.append(gun);
  }
  body.set_origin({0, 0, 0});
  out.append(body);
}

}  // namespace gsg::tactical::gfx
