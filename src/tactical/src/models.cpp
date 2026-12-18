#include "models.hpp"

#include <algorithm>
#include <cmath>

namespace gsg::tactical::gfx {
namespace {

constexpr float k_pi = 3.14159265f;

float frand(std::uint32_t& s) {
  s = s * 1664525u + 1013904223u;
  return static_cast<float>((s >> 8) & 0xFFFFu) / 65535.f;
}

Col jitter(Col c, std::uint32_t& s, float amount) {
  const float k = 1.f + (frand(s) - 0.5f) * 2.f * amount;
  return c * k;
}

// Angular low-poly rock: a squashed dome with jittered vertices and flat
// facets, so it reads as broken stone rather than a smooth pebble.
void faceted_rock(Mesh& m, V3 c, V3 r, Col col, std::uint32_t& s) {
  constexpr int kSegs = 7;
  constexpr int kRings = 3;
  V3 v[kRings + 1][kSegs];
  const float twist = frand(s) * 6.283f;
  for (int k = 0; k <= kRings; ++k) {
    const float phi = static_cast<float>(k) / static_cast<float>(kRings) * 1.45f;
    for (int i = 0; i < kSegs; ++i) {
      const float th = twist + static_cast<float>(i) / static_cast<float>(kSegs) * 6.283f;
      const float j = 0.75f + frand(s) * 0.5f;
      const float ring = std::cos(phi) * j;
      v[k][i] = c + V3{std::cos(th) * ring * r.x, std::sin(phi) * r.y * (0.8f + frand(s) * 0.4f),
                       std::sin(th) * ring * r.z};
    }
  }
  const V3 top = c + V3{(frand(s) - 0.5f) * r.x * 0.4f, r.y * 1.02f, (frand(s) - 0.5f) * r.z * 0.4f};
  for (int k = 0; k < kRings; ++k) {
    for (int i = 0; i < kSegs; ++i) {
      const int n = (i + 1) % kSegs;
      const Col fc = jitter(col, s, 0.07f);
      m.tri(v[k][i], v[k + 1][i], v[k][n], fc, Mat::Rock);
      m.tri(v[k][n], v[k + 1][i], v[k + 1][n], fc, Mat::Rock);
    }
  }
  for (int i = 0; i < kSegs; ++i) {
    m.tri(v[kRings][i], top, v[kRings][(i + 1) % kSegs], jitter(col, s, 0.06f), Mat::Rock);
  }
}

// Rotate a point around the z axis through `pivot` (pitching a limb or body
// forward in the x-y plane).
V3 rot_z(V3 p, V3 pivot, float ang) {
  const float c = std::cos(ang);
  const float s = std::sin(ang);
  const V3 d = p - pivot;
  return {pivot.x + d.x * c - d.y * s, pivot.y + d.x * s + d.y * c, p.z};
}

}  // namespace

// --- soldier -----------------------------------------------------------------

void build_soldier(Mesh& out, const SoldierLook& look, const SoldierPose& pose) {
  std::uint32_t s = look.seed * 2654435761u + 7u;
  const Col skins[] = {rgb(72, 48, 34), rgb(96, 64, 44), rgb(124, 88, 62),
                       rgb(150, 110, 80), rgb(84, 56, 40)};
  const Col skin = skins[look.seed % 5];
  Col uniform, pants, vest, head_col, boots = rgb(58, 46, 34);
  if (!look.militia) {
    // Desert multicam: tan fatigues, darker coyote plate carrier and helmet.
    uniform = jitter(rgb(194, 176, 138), s, 0.05f);
    pants = jitter(rgb(184, 166, 128), s, 0.05f);
    vest = jitter(rgb(150, 134, 98), s, 0.05f);
    head_col = jitter(rgb(164, 148, 112), s, 0.04f);
    if (look.camo == Camo::Woodland) {
      uniform = jitter(rgb(138, 138, 102), s, 0.05f);
      pants = jitter(rgb(128, 128, 94), s, 0.05f);
      // Coyote plate carrier over green multicam, as worn in the reference.
      vest = jitter(rgb(136, 120, 88), s, 0.05f);
      head_col = jitter(rgb(100, 106, 76), s, 0.04f);
    } else if (look.camo == Camo::Jungle) {
      uniform = jitter(rgb(96, 110, 70), s, 0.05f);
      pants = jitter(rgb(90, 102, 66), s, 0.05f);
      vest = jitter(rgb(112, 104, 74), s, 0.05f);
      head_col = jitter(rgb(84, 96, 62), s, 0.04f);
    } else if (look.camo == Camo::Snow) {
      uniform = jitter(rgb(222, 224, 222), s, 0.03f);
      pants = jitter(rgb(206, 208, 206), s, 0.03f);
      vest = jitter(rgb(150, 154, 146), s, 0.05f);
      head_col = jitter(rgb(214, 216, 214), s, 0.03f);
    }
  } else {
    const Col shirts[] = {rgb(150, 132, 98), rgb(118, 112, 104), rgb(128, 96, 70),
                          rgb(96, 104, 84), rgb(160, 150, 130)};
    const Col wraps[] = {rgb(40, 38, 36), rgb(150, 44, 38), rgb(176, 160, 128),
                         rgb(60, 70, 90)};
    uniform = shirts[(look.seed / 3) % 5];
    pants = jitter(rgb(70, 64, 56), s, 0.1f);
    vest = jitter(rgb(84, 78, 60), s, 0.08f);
    head_col = wraps[(look.seed / 7) % 4];
    boots = rgb(44, 38, 32);
  }
  const Col gun = rgb(34, 34, 34);
  const Col gun_wood = rgb(92, 60, 36);
  const Mat body_mat = look.militia ? Mat::Cloth : Mat::Camo;

  const float c = std::clamp(pose.crouch, 0.f, 1.f);
  const float stride = pose.walk != 0.f ? std::sin(pose.walk) * 0.09f : 0.f;
  const float lift = pose.walk != 0.f ? std::max(0.f, std::cos(pose.walk)) * 0.03f : 0.f;

  // Hip height drops when crouching.
  const float hip_y = 0.48f - 0.2f * c + lift * 0.3f;
  const float hip_w = 0.065f;

  Mesh body;
  // Legs: thigh then shin, for each side (z = +/-).
  for (int side = -1; side <= 1; side += 2) {
    const float z = static_cast<float>(side) * hip_w;
    const float sw = static_cast<float>(side) * stride;
    V3 hip{0.f, hip_y, z};
    V3 knee, foot;
    if (side < 0) {
      // Front leg when crouching: knee up, foot forward.
      knee = {0.17f * c + sw + 0.02f, hip_y - 0.22f + 0.12f * c, z};
      foot = {0.16f * c + sw * 1.4f + 0.02f, 0.035f + lift * (sw > 0 ? 1.f : 0.f), z};
    } else {
      // Back leg: knee on the ground when kneeling.
      knee = {0.02f - 0.04f * c + sw, hip_y - 0.22f - 0.08f * c, z};
      foot = {-0.2f * c + sw * 1.4f - 0.01f, 0.035f + 0.02f * c, z};
    }
    body.capsule(hip, knee, 0.044f, 0.035f, pants, body_mat);
    body.capsule(knee, foot + V3{0, 0.03f, 0}, 0.033f, 0.028f, pants, body_mat);
    // Knee pad and boot.
    body.ellipsoid(knee + V3{0.03f, 0.f, 0.f}, {0.03f, 0.035f, 0.035f}, 3, 6,
                   look.militia ? pants * 0.9f : vest * 0.8f, Mat::Cloth);
    body.pillow(foot + V3{0.025f, 0.f, 0.f}, {0.065f, 0.035f, 0.036f}, boots, Mat::Flat);
  }
  // Torso leans forward when aiming / crouching.
  const float lean = 0.12f + 0.22f * c;
  const V3 pelvis{0.f, hip_y, 0.f};
  const float torso_h = 0.3f;
  Mesh torso;
  torso.pillow({0.f, 0.02f, 0.f}, {0.06f, 0.05f, 0.09f}, pants, body_mat);  // hips
  torso.pillow({0.f, torso_h * 0.55f, 0.f}, {0.065f, torso_h * 0.5f, 0.1f}, uniform, body_mat);
  if (!look.militia || look.seed % 2 == 0) {
    // Plate carrier / chest rig.
    torso.pillow({0.005f, torso_h * 0.55f, 0.f}, {0.08f, torso_h * 0.36f, 0.108f}, vest, Mat::Cloth);
    for (int i = -1; i <= 1; ++i) {
      torso.pillow({0.085f, 0.1f, static_cast<float>(i) * 0.062f}, {0.018f, 0.04f, 0.026f},
                   vest * 0.82f, Mat::Cloth);
    }
  }
  // Backpack.
  if (!look.militia) {
    torso.pillow({-0.1f, 0.18f, 0.f}, {0.038f, 0.085f, 0.075f}, vest * 0.9f, Mat::Cloth);
  }
  // Neck and head.
  torso.capsule({0.f, torso_h - 0.01f, 0.f}, {0.005f, torso_h + 0.04f, 0.f}, 0.03f, 0.028f, skin, Mat::Skin, 6);
  const V3 head_c{0.01f, torso_h + 0.1f, 0.f};
  torso.ellipsoid(head_c, {0.06f, 0.07f, 0.056f}, 5, 10, skin, Mat::Skin);
  if (!look.militia) {
    torso.ellipsoid(head_c + V3{-0.008f, 0.022f, 0.f}, {0.082f, 0.072f, 0.078f}, 5, 12,
                    head_col, Mat::Camo, true);
    torso.cylinder(head_c + V3{-0.008f, 0.014f, 0.f}, 0.086f, 0.084f, 0.016f, 12,
                   head_col * 0.85f, Mat::Flat);
    // Goggles band / NVG mount nub.
    torso.box(head_c + V3{0.06f, 0.05f, -0.015f}, head_c + V3{0.085f, 0.075f, 0.015f},
              rgb(40, 42, 38), Mat::Flat);
  } else {
    // Head wrap: fuller cloth wrap with a tail.
    torso.ellipsoid(head_c + V3{-0.01f, 0.025f, 0.f}, {0.072f, 0.062f, 0.068f}, 4, 10,
                    head_col, Mat::Cloth, true);
    torso.ellipsoid(head_c + V3{-0.005f, -0.035f, 0.f}, {0.06f, 0.032f, 0.062f}, 3, 9,
                    head_col, Mat::Cloth);
    torso.capsule(head_c + V3{-0.06f, 0.02f, 0.02f}, head_c + V3{-0.1f, -0.1f, 0.04f}, 0.02f,
                  0.012f, head_col, Mat::Cloth, 6);
  }
  // Arms holding the weapon at the shoulder.
  const float aim = std::clamp(pose.aim, 0.f, 1.f);
  const V3 sh_r{0.0f, torso_h - 0.04f, 0.11f};
  const V3 sh_l{0.0f, torso_h - 0.04f, -0.11f};
  const float gun_y = torso_h - 0.06f - (1.f - aim) * 0.14f;
  const V3 grip{0.12f, gun_y - 0.02f, 0.05f};
  const V3 fore{0.28f, gun_y - 0.005f, 0.01f};
  const V3 elbow_r{0.05f, torso_h - 0.17f, 0.15f};
  const V3 elbow_l{0.16f, torso_h - 0.15f, -0.08f};
  torso.capsule(sh_r, elbow_r, 0.031f, 0.026f, uniform, body_mat);
  torso.capsule(elbow_r, grip, 0.026f, 0.022f, uniform, body_mat);
  torso.capsule(sh_l, elbow_l, 0.031f, 0.026f, uniform, body_mat);
  torso.capsule(elbow_l, fore, 0.026f, 0.022f, uniform, body_mat);
  const Col glove = look.militia ? skin : rgb(60, 56, 44);
  torso.ellipsoid(grip, {0.024f, 0.022f, 0.022f}, 3, 6, glove, Mat::Skin);
  torso.ellipsoid(fore, {0.024f, 0.022f, 0.022f}, 3, 6, glove, Mat::Skin);
  // Weapon.
  const V3 stock{-0.02f, gun_y + 0.01f, 0.07f};
  switch (look.role) {
    case UnitRole::Heavy: {
      // PKM-style: slim stock and receiver, long thin barrel, box under it.
      const V3 receiver{0.24f, gun_y + 0.015f, 0.035f};
      const V3 muzzle{0.56f, gun_y + 0.025f, 0.03f};
      torso.beam(stock, receiver, 0.015f, 0.024f, gun, Mat::Flat);
      torso.beam(receiver, muzzle, 0.008f, 0.009f, gun, Mat::Flat);
      torso.box(V3{0.13f, gun_y - 0.06f, 0.012f}, V3{0.19f, gun_y - 0.005f, 0.06f},
                rgb(70, 72, 52), Mat::Flat);  // ammo box
      torso.beam(V3{0.46f, gun_y, 0.03f}, V3{0.52f, gun_y - 0.12f, 0.06f}, 0.008f,
                 0.008f, gun, Mat::Flat);  // bipod
      break;
    }
    case UnitRole::AntiTank: {
      const V3 back{-0.24f, torso_h + 0.03f, 0.1f};
      const V3 front{0.42f, torso_h + 0.02f, 0.08f};
      torso.cylinder_axis(back, front, 0.035f, 8, rgb(70, 80, 52), Mat::Flat);
      torso.ellipsoid(front + V3{0.07f, 0.f, 0.f}, {0.09f, 0.045f, 0.045f}, 3, 8,
                      rgb(60, 66, 46), Mat::Flat);
      break;
    }
    case UnitRole::Marksman: {
      torso.beam(stock, V3{0.6f, gun_y + 0.02f, 0.03f}, 0.014f, 0.02f, gun, Mat::Flat);
      torso.beam(V3{0.06f, gun_y + 0.05f, 0.05f}, V3{0.2f, gun_y + 0.05f, 0.05f},
                 0.016f, 0.016f, rgb(20, 20, 20), Mat::Flat);  // scope
      break;
    }
    default: {
      const V3 muzzle{0.46f, gun_y + 0.01f, 0.03f};
      torso.beam(stock, muzzle, 0.014f, 0.022f, gun, Mat::Flat);
      torso.box(V3{0.15f, gun_y - 0.08f, 0.025f}, V3{0.19f, gun_y, 0.045f},
                look.militia ? gun_wood : gun, Mat::Flat);  // magazine
      if (look.militia) {
        torso.beam(stock, V3{0.06f, gun_y, 0.06f}, 0.016f, 0.026f, gun_wood, Mat::Wood);
      }
      break;
    }
  }
  if (look.role == UnitRole::Medic) {
    // White armband with a red cross.
    torso.box({-0.03f, torso_h - 0.12f, 0.125f}, {0.04f, torso_h - 0.07f, 0.15f},
              rgb(230, 230, 225), Mat::Flat);
    torso.box({-0.005f, torso_h - 0.115f, 0.15f}, {0.015f, torso_h - 0.075f, 0.153f},
              rgb(200, 30, 30), Mat::Flat);
  }
  // Pitch the torso forward at the hips.
  for (auto& t : torso.tris) {
    for (auto& v : t.v) {
      v.p = rot_z(v.p, V3{0, 0, 0}, -lean);
      const V3 nn = rot_z(v.n, V3{0, 0, 0}, -lean);
      v.n = nn;
      v.p = v.p + pelvis;
    }
  }
  body.append(torso);

  if (pose.dead > 0.f) {
    // Topple backwards around the feet.
    const float ang = pose.dead * 1.45f;
    for (auto& t : body.tris) {
      for (auto& v : t.v) {
        const V3 p = rot_z(v.p, V3{-0.05f, 0.f, 0.f}, ang);
        v.p = {p.x, std::max(0.01f, p.y * (1.f - pose.dead * 0.6f)), p.z};
        v.n = rot_z(v.n, V3{0, 0, 0}, ang);
        v.c = v.c * (1.f - 0.25f * pose.dead);
      }
    }
  }
  body.set_origin({0, 0, 0});
  out.append(body);
}

// --- vehicles ----------------------------------------------------------------

namespace {

void wheel(Mesh& m, V3 c, float r, float w) {
  m.cylinder_axis(c + V3{0, 0, -w}, c + V3{0, 0, w}, r, 12, rgb(30, 30, 28), Mat::Rubber);
  m.cylinder_axis(c + V3{0, 0, w > 0 ? w : -w} * 1.02f,
                  c + V3{0, 0, w > 0 ? w : -w} * 1.03f, r * 0.55f, 8,
                  rgb(70, 72, 60), Mat::Flat);
}

// Extruded side profile (in x-y) across z in [-hw, hw], with outward faces.
void extrude(Mesh& m, const std::vector<V3>& prof, float hw, Col col, Mat mat,
             float top_hw = -1.f) {
  if (top_hw < 0.f) {
    top_hw = hw;
  }
  const std::size_t n = prof.size();
  // Centroid for outward direction.
  V3 cen{};
  for (const auto& p : prof) {
    cen = cen + p;
  }
  cen = cen * (1.f / static_cast<float>(n));
  float maxy = -1e9f, miny = 1e9f;
  for (const auto& p : prof) {
    maxy = std::max(maxy, p.y);
    miny = std::min(miny, p.y);
  }
  auto width_at = [&](float y) {
    const float t = (y - miny) / std::max(1e-4f, maxy - miny);
    return hw + (top_hw - hw) * t;
  };
  for (std::size_t i = 0; i < n; ++i) {
    const V3 a = prof[i];
    const V3 b = prof[(i + 1) % n];
    const V3 a0{a.x, a.y, -width_at(a.y)}, a1{a.x, a.y, width_at(a.y)};
    const V3 b0{b.x, b.y, -width_at(b.y)}, b1{b.x, b.y, width_at(b.y)};
    const V3 mid = (a + b) * 0.5f;
    V3 out = normalize(V3{-(b.y - a.y), b.x - a.x, 0.f});
    if (dot(out, mid - cen) < 0.f) {
      out = out * -1.f;
    }
    m.face(a0, b0, b1, a1, out, col, mat);
  }
  // Side panels: fan from centroid (convex profiles).
  for (int side = -1; side <= 1; side += 2) {
    const float sz = static_cast<float>(side);
    const V3 nrm{0, 0, sz};
    for (std::size_t i = 0; i < n; ++i) {
      const V3 a = prof[i];
      const V3 b = prof[(i + 1) % n];
      const V3 pa{a.x, a.y, sz * width_at(a.y)};
      const V3 pb{b.x, b.y, sz * width_at(b.y)};
      const V3 pc{cen.x, cen.y, sz * width_at(cen.y)};
      Vtx va{pa, nrm, col * 0.95f}, vb{pb, nrm, col * 0.95f}, vc{pc, nrm, col * 0.95f};
      m.smooth(va, vb, vc, mat);
    }
  }
}

}  // namespace

void build_apc(Mesh& out, bool destroyed) {
  Mesh m;
  const Col paint = destroyed ? rgb(46, 42, 38) : rgb(96, 98, 66);
  // Hull side profile (x forward, y up).
  const std::vector<V3> hull = {{-1.15f, 0.26f, 0}, {0.95f, 0.26f, 0},
                                {1.22f, 0.46f, 0},  {1.02f, 0.66f, 0},
                                {0.55f, 0.86f, 0},  {-1.05f, 0.86f, 0},
                                {-1.18f, 0.62f, 0}};
  extrude(m, hull, 0.5f, paint, Mat::Paint, 0.4f);
  // Wheels.
  for (float x : {-0.82f, -0.42f, 0.28f, 0.7f}) {
    wheel(m, {x, 0.2f, 0.47f}, 0.2f, 0.07f);
    wheel(m, {x, 0.2f, -0.47f}, 0.2f, -0.07f);
  }
  // Turret and gun.
  if (!destroyed) {
    m.cylinder({0.18f, 0.86f, 0.f}, 0.2f, 0.15f, 0.16f, 12, paint * 0.95f, Mat::Paint);
    m.cylinder_axis({0.3f, 0.95f, 0.f}, {0.95f, 0.97f, 0.f}, 0.025f, 6,
                    rgb(36, 36, 32), Mat::Flat);
    // Hatches and stowage.
    m.cylinder({-0.4f, 0.86f, 0.18f}, 0.09f, 0.09f, 0.025f, 8, paint * 0.85f, Mat::Paint);
    m.cylinder({-0.4f, 0.86f, -0.18f}, 0.09f, 0.09f, 0.025f, 8, paint * 0.85f, Mat::Paint);
    m.box({-0.9f, 0.86f, -0.32f}, {-0.6f, 0.94f, 0.32f}, rgb(90, 84, 60), Mat::Cloth);
    // Vision blocks.
    m.box({0.62f, 0.78f, -0.3f}, {0.72f, 0.83f, 0.3f}, rgb(30, 36, 40), Mat::Flat);
  }
  m.set_origin({0, 0, 0});
  out.append(m);
}

void build_ifv(Mesh& out, bool destroyed) {
  Mesh m;
  const Col paint = destroyed ? rgb(46, 42, 38) : rgb(84, 98, 62);
  // Low hull with the sharp ribbed nose.
  const std::vector<V3> hull = {{-1.2f, 0.3f, 0}, {0.9f, 0.3f, 0}, {1.3f, 0.52f, 0},
                                {0.72f, 0.7f, 0}, {-1.12f, 0.74f, 0}, {-1.22f, 0.58f, 0}};
  extrude(m, hull, 0.52f, paint, Mat::Paint, 0.46f);
  // Tracks: dark belts with road wheels and side skirts.
  for (float side : {-1.f, 1.f}) {
    const float z = side * 0.5f;
    m.box({-1.22f, 0.04f, std::min(z, z + side * 0.14f)}, {1.12f, 0.36f, std::max(z, z + side * 0.14f)},
          rgb(38, 36, 32), Mat::Rubber);
    for (int i = 0; i < 6; ++i) {
      const float x = -0.95f + static_cast<float>(i) * 0.37f;
      m.cylinder_axis({x, 0.17f, z + side * 0.145f}, {x, 0.17f, z + side * 0.16f}, 0.15f, 10,
                      rgb(64, 66, 56), Mat::Flat);
    }
    m.box({-1.2f, 0.36f, std::min(z, z + side * 0.16f)}, {1.0f, 0.42f, std::max(z, z + side * 0.16f)},
          paint * 0.85f, Mat::Paint);
  }
  if (!destroyed) {
    // Turret with long autocannon and ATGM tube.
    m.cylinder({0.0f, 0.74f, 0.f}, 0.32f, 0.24f, 0.22f, 12, paint * 0.95f, Mat::Paint);
    m.cylinder_axis({0.25f, 0.86f, 0.f}, {1.45f, 0.88f, 0.f}, 0.028f, 6, rgb(34, 34, 30), Mat::Flat);
    m.cylinder_axis({-0.1f, 1.0f, 0.12f}, {0.35f, 1.0f, 0.12f}, 0.04f, 6, paint * 0.8f, Mat::Paint);
    // Rear troop hatches, stowage, exhausts.
    for (float x : {-0.55f, -0.85f}) {
      for (float z : {-0.2f, 0.2f}) {
        m.box({x - 0.12f, 0.74f, z - 0.12f}, {x + 0.12f, 0.77f, z + 0.12f}, paint * 0.88f, Mat::Paint);
      }
    }
    m.box({-1.15f, 0.62f, -0.4f}, {-1.05f, 0.72f, 0.4f}, rgb(90, 84, 60), Mat::Cloth);
    m.box({0.55f, 0.66f, -0.36f}, {0.7f, 0.7f, -0.24f}, rgb(30, 36, 40), Mat::Flat);
  }
  m.set_origin({0, 0, 0});
  out.append(m);
}

void build_technical(Mesh& out, bool insurgent, bool destroyed) {
  Mesh m;
  Col paint = insurgent ? rgb(150, 66, 50) : rgb(110, 116, 78);
  if (destroyed) {
    paint = rgb(48, 42, 36);
  }
  const Col trim = insurgent ? rgb(210, 200, 180) : rgb(150, 140, 110);
  // Chassis and bed.
  m.box({-0.95f, 0.22f, -0.4f}, {0.95f, 0.36f, 0.4f}, paint * 0.8f, Mat::Paint);
  m.box({-0.95f, 0.36f, -0.4f}, {-0.05f, 0.58f, -0.34f}, paint, Mat::Paint);
  m.box({-0.95f, 0.36f, 0.34f}, {-0.05f, 0.58f, 0.4f}, paint, Mat::Paint);
  m.box({-0.95f, 0.36f, -0.4f}, {-0.89f, 0.58f, 0.4f}, paint, Mat::Paint);
  // Cab and hood.
  const std::vector<V3> cab = {{-0.05f, 0.36f, 0}, {0.55f, 0.36f, 0},
                               {0.5f, 0.62f, 0},   {0.38f, 0.82f, 0},
                               {-0.03f, 0.82f, 0}};
  extrude(m, cab, 0.4f, insurgent ? trim : paint, Mat::Paint, 0.37f);
  m.box({0.55f, 0.36f, -0.39f}, {0.96f, 0.56f, 0.39f}, paint, Mat::Paint);
  // Windscreen and side windows.
  m.face({0.505f, 0.63f, -0.33f}, {0.505f, 0.63f, 0.33f}, {0.395f, 0.8f, 0.33f},
         {0.395f, 0.8f, -0.33f}, normalize(V3{0.85f, 0.55f, 0}), rgb(40, 50, 58), Mat::Flat);
  for (int side = -1; side <= 1; side += 2) {
    const float z = static_cast<float>(side) * 0.376f;
    m.face({0.02f, 0.62f, z}, {0.4f, 0.62f, z}, {0.34f, 0.78f, z}, {0.02f, 0.78f, z},
           {0, 0, static_cast<float>(side)}, rgb(40, 50, 58), Mat::Flat);
  }
  for (float x : {-0.6f, 0.62f}) {
    wheel(m, {x, 0.18f, 0.4f}, 0.18f, 0.06f);
    wheel(m, {x, 0.18f, -0.4f}, 0.18f, -0.06f);
  }
  if (!destroyed) {
    // Pintle-mounted machine gun.
    m.beam({-0.45f, 0.36f, 0.f}, {-0.45f, 0.86f, 0.f}, 0.025f, 0.025f, rgb(40, 40, 38), Mat::Flat);
    m.box({-0.55f, 0.84f, -0.05f}, {-0.3f, 0.93f, 0.05f}, rgb(34, 34, 32), Mat::Flat);
    m.beam({-0.3f, 0.89f, 0.f}, {0.15f, 0.9f, 0.f}, 0.015f, 0.015f, rgb(30, 30, 30), Mat::Flat);
    m.box({-0.58f, 0.78f, -0.14f}, {-0.52f, 0.98f, 0.14f}, rgb(60, 62, 56), Mat::Flat);  // shield
    if (insurgent) {
      // Patchy white paint on the doors.
      for (int side = -1; side <= 1; side += 2) {
        const float z = static_cast<float>(side) * 0.402f;
        m.face({0.05f, 0.4f, z}, {0.3f, 0.4f, z}, {0.3f, 0.56f, z}, {0.05f, 0.56f, z},
               {0, 0, static_cast<float>(side)}, trim, Mat::Paint);
      }
    }
  }
  m.set_origin({0, 0, 0});
  out.append(m);
}

// --- props -------------------------------------------------------------------

namespace {

void sandbag_row(Mesh& m, V3 a, V3 b, float y, std::uint32_t& s, Col base) {
  const V3 d = b - a;
  const float len = length(d);
  const int bags = std::max(1, static_cast<int>(len / 0.27f));
  const float yaw = std::atan2(-d.z, d.x);
  for (int i = 0; i < bags; ++i) {
    const float t = (static_cast<float>(i) + 0.5f) / static_cast<float>(bags);
    const V3 c = a + d * t + V3{(frand(s) - 0.5f) * 0.03f, y, (frand(s) - 0.5f) * 0.03f};
    Mesh bag;
    bag.pillow({0, 0.06f, 0}, {0.155f, 0.06f, 0.1f}, jitter(base, s, 0.07f), Mat::Sandbag);
    Xf xf;
    xf.pos = c;
    xf.yaw = yaw + (frand(s) - 0.5f) * 0.25f;
    const std::size_t first = m.tris.size();
    m.append(bag, xf);
    for (std::size_t k = first; k < m.tris.size(); ++k) {
      m.tris[k].origin = c;
    }
  }
}

// Set by build_prop: wall segments use fired brick instead of plaster.
bool g_wall_brick = false;

void wall_segment(Mesh& m, V3 a, V3 b, float h, float thick, Col col,
                  std::uint32_t& s, bool broken) {
  const V3 d = b - a;
  const float len = length(d);
  if (len < 1e-3f) {
    return;
  }
  const V3 dir = d * (1.f / len);
  const V3 perp{-dir.z, 0, dir.x};
  auto slab = [&](V3 p0, V3 p1, float y0, float y1, float half_w, Col c, Mat mat) {
    const V3 sd = perp * half_w;
    const V3 lo{std::min(p0.x, p1.x) - std::fabs(sd.x), y0, std::min(p0.z, p1.z) - std::fabs(sd.z)};
    const V3 hi{std::max(p0.x, p1.x) + std::fabs(sd.x), y1, std::max(p0.z, p1.z) + std::fabs(sd.z)};
    m.box(lo, hi, c, c * 1.05f, mat);
  };
  const float half = thick * 0.5f;
  // Darker stone plinth along the foot.
  slab(a, b, 0.f, 0.1f, half + 0.025f, jitter(col * 0.82f, s, 0.03f), Mat::Concrete);
  if (!broken) {
    // One smooth plaster run with a cap ledge; the odd chunk knocked out of the top.
    const bool notch = frand(s) < 0.3f;
    const float n0 = 0.2f + 0.4f * frand(s);
    const float n1 = std::min(1.f, n0 + 0.2f + 0.2f * frand(s));
    if (!notch) {
      slab(a, b, 0.1f, h, half, jitter(col, s, 0.02f), (g_wall_brick ? Mat::Brick : Mat::Plaster));
      slab(a, b, h, h + 0.05f, half + 0.03f, col * 1.08f, (g_wall_brick ? Mat::Brick : Mat::Plaster));
    } else {
      const V3 pa = a + d * n0;
      const V3 pb = a + d * n1;
      const float nh = h * (0.55f + 0.2f * frand(s));
      slab(a, pa, 0.1f, h, half, jitter(col, s, 0.02f), (g_wall_brick ? Mat::Brick : Mat::Plaster));
      slab(a, pa, h, h + 0.05f, half + 0.03f, col * 1.08f, (g_wall_brick ? Mat::Brick : Mat::Plaster));
      slab(pa, pb, 0.1f, nh, half, jitter(col, s, 0.02f), (g_wall_brick ? Mat::Brick : Mat::MudBrick));
      slab(pb, b, 0.1f, h, half, jitter(col, s, 0.02f), (g_wall_brick ? Mat::Brick : Mat::Plaster));
      slab(pb, b, h, h + 0.05f, half + 0.03f, col * 1.08f, (g_wall_brick ? Mat::Brick : Mat::Plaster));
      // Rubble from the notch.
      for (int k = 0; k < 3; ++k) {
        const V3 c = (pa + pb) * 0.5f + perp * (half * (1.6f + frand(s)) * (frand(s) < 0.5f ? 1.f : -1.f)) +
                     dir * (frand(s) - 0.5f) * 0.2f;
        const float sz = 0.04f + 0.05f * frand(s);
        m.box({c.x - sz, 0.f, c.z - sz * 0.7f}, {c.x + sz, sz * 1.2f, c.z + sz * 0.7f},
              jitter(col, s, 0.08f) * 0.9f, (g_wall_brick ? Mat::Brick : Mat::MudBrick));
      }
    }
    // Square pillar where the run meets the tile centre.
    const V3 pc = (std::fabs(a.x) + std::fabs(a.z) < 1e-3f) ? a : b;
    slab(pc - dir * 0.09f, pc + dir * 0.09f, 0.f, h + 0.12f, half + 0.05f, jitter(col * 0.96f, s, 0.03f),
         (g_wall_brick ? Mat::Brick : Mat::Plaster));
    slab(pc - dir * 0.11f, pc + dir * 0.11f, h + 0.12f, h + 0.16f, half + 0.07f, col * 1.1f, (g_wall_brick ? Mat::Brick : Mat::Plaster));
  } else {
    // Ruined low wall: a solid base with broken mud-brick chunks on top.
    const float base = h * 0.55f;
    slab(a, b, 0.1f, base, half, jitter(col, s, 0.03f), (g_wall_brick ? Mat::Brick : Mat::MudBrick));
    const int pieces = std::max(1, static_cast<int>(len / 0.17f));
    for (int i = 0; i < pieces; ++i) {
      if (frand(s) < 0.3f) {
        continue;
      }
      const float t0 = static_cast<float>(i) / static_cast<float>(pieces);
      const float t1 = static_cast<float>(i + 1) / static_cast<float>(pieces);
      const float top = base + (h - base) * (0.3f + 0.7f * frand(s));
      slab(a + d * t0, a + d * t1, base, top, half * (0.8f + 0.2f * frand(s)), jitter(col, s, 0.05f),
           (g_wall_brick ? Mat::Brick : Mat::MudBrick));
    }
    if (frand(s) < 0.6f) {
      const V3 c = (a + b) * 0.5f + perp * (thick * (frand(s) < 0.5f ? 1.5f : -1.5f));
      const float sz = 0.05f + 0.05f * frand(s);
      m.box({c.x - sz, 0.f, c.z - sz * 0.7f}, {c.x + sz, sz, c.z + sz * 0.7f},
            jitter(col, s, 0.08f) * 0.92f, (g_wall_brick ? Mat::Brick : Mat::MudBrick));
    }
  }
}

}  // namespace

const BiomeStyle& biome_style(Terrain terrain) {
  static const BiomeStyle styles[] = {
      // Urban (arid mud-brick town).
      {rgb(188, 158, 120), rgb(198, 170, 130), rgb(160, 130, 96), rgb(162, 136, 106), Mat::Sand,
       false, 320, 100, 0, 3, {decor::scrub, decor::palm, decor::debris}, 140, Camo::Desert,
       rgb(176, 156, 116), rgb(255, 255, 255), 1.f},
      // Desert.
      {rgb(206, 176, 130), rgb(214, 186, 140), rgb(176, 146, 106), rgb(180, 152, 116), Mat::Sand,
       false, 90, 40, 0, 3, {decor::scrub, decor::dry_grass, decor::palm}, 160, Camo::Desert,
       rgb(176, 156, 116), rgb(255, 255, 255), 1.05f},
      // Forest (temperate / boreal).
      {rgb(88, 98, 58), rgb(104, 106, 62), rgb(98, 82, 60), rgb(120, 104, 82), Mat::Grass, false,
       60, 30, 5, 6, {decor::pine, decor::broadleaf, decor::birch}, 260, Camo::Woodland,
       rgb(150, 140, 106), rgb(225, 235, 245), 0.95f},
      // Plains (temperate farmland).
      {rgb(112, 120, 66), rgb(140, 136, 78), rgb(116, 96, 68), rgb(128, 112, 88), Mat::Grass,
       false, 110, 45, 5, 5, {decor::broadleaf, decor::bush, decor::green_grass}, 170,
       Camo::Woodland, rgb(160, 148, 112), rgb(225, 235, 245), 1.f},
      // Mountain.
      {rgb(132, 124, 104), rgb(110, 112, 84), rgb(118, 104, 86), rgb(140, 128, 110), Mat::Sand,
       false, 70, 35, 8, 8, {decor::boulder, decor::pine, decor::dry_grass}, 200,
       Camo::Woodland, rgb(160, 148, 120), rgb(235, 240, 250), 1.05f},
      // Industrial (temperate city outskirts).
      {rgb(104, 112, 62), rgb(128, 120, 80), rgb(106, 88, 66), rgb(86, 86, 84), Mat::Grass, true,
       200, 80, 4, 4, {decor::broadleaf, decor::bush, decor::green_grass}, 150, Camo::Woodland,
       rgb(150, 138, 104), rgb(220, 230, 242), 0.92f},
      // Jungle.
      {rgb(70, 92, 46), rgb(86, 104, 50), rgb(104, 78, 52), rgb(122, 92, 62), Mat::Grass, false,
       60, 30, 7, 7, {decor::jungle_tree, decor::fern, decor::palm}, 300, Camo::Jungle,
       rgb(140, 128, 96), rgb(220, 240, 225), 0.95f},
      // Arctic.
      {rgb(232, 236, 240), rgb(214, 222, 232), rgb(170, 164, 156), rgb(190, 188, 184), Mat::Snow,
       false, 60, 35, 12, 12, {decor::snow_pine, decor::snow_pine, decor::boulder}, 180,
       Camo::Snow, rgb(190, 186, 170), rgb(215, 228, 255), 0.85f},
      // Coast.
      {rgb(214, 196, 150), rgb(196, 184, 140), rgb(170, 150, 112), rgb(176, 160, 128), Mat::Sand,
       false, 110, 60, 10, 10, {decor::palm, decor::reeds, decor::scrub}, 140, Camo::Desert,
       rgb(176, 156, 116), rgb(235, 245, 255), 1.05f},
  };
  const auto i = static_cast<std::size_t>(terrain);
  return styles[i < sizeof(styles) / sizeof(styles[0]) ? i : 0];
}

void build_prop(Mesh& m, TileKind kind, std::uint8_t variant, int connect,
                Terrain terrain) {
  std::uint32_t s = variant * 2246822519u + 3u;
  const Col bagcol = biome_style(terrain).sandbag;
  switch (kind) {
    case TileKind::Wall:
    case TileKind::LowWall: {
      const bool low = kind == TileKind::LowWall;
      if (kind == TileKind::Wall && (variant & 0x40) != 0) {
        // Precast concrete fence panel (T-wall style), along the connected run.
        const bool along_z = (connect & 12) != 0 && (connect & 3) == 0;
        const Col conc = jitter(rgb(168, 166, 158), s, 0.04f);
        auto panel = [&](float a, float b) {
          if (along_z) {
            m.box({-0.07f, 0.f, a}, {0.07f, 1.3f, b}, conc, conc * 1.05f, Mat::Concrete);
          } else {
            m.box({a, 0.f, -0.07f}, {b, 1.3f, 0.07f}, conc, conc * 1.05f, Mat::Concrete);
          }
        };
        panel(-0.49f, 0.49f);
        // Foot and a grimy band.
        if (along_z) {
          m.box({-0.18f, 0.f, -0.5f}, {0.18f, 0.14f, 0.5f}, conc * 0.85f, Mat::Concrete);
        } else {
          m.box({-0.5f, 0.f, -0.18f}, {0.5f, 0.14f, 0.18f}, conc * 0.85f, Mat::Concrete);
        }
        break;
      }
      if (terrain == Terrain::Plains && low) {
        // Hedgerow.
        const bool along_z = (connect & 12) != 0 && (connect & 3) == 0;
        // Lumpy shrubs of mixed size and shade over a dark base, with the odd
        // flowering or dried bush, so the row reads as living hedge.
        const auto P = [&](float t, float y, float w) { return along_z ? V3{w, y, t} : V3{t, y, w}; };
        for (int i = 0; i < 4; ++i) {
          const float t = -0.4f + 0.27f * static_cast<float>(i) + (frand(s) - 0.5f) * 0.08f;
          m.ellipsoid(P(t, 0.16f, 0.f), {0.2f, 0.18f, 0.2f}, 3, 6, jitter(rgb(48, 68, 36), s, 0.1f),
                      Mat::Foliage);
        }
        for (int i = 0; i < 6; ++i) {
          const float t = -0.42f + 0.17f * static_cast<float>(i) + (frand(s) - 0.5f) * 0.1f;
          const float r = 0.14f + frand(s) * 0.12f;
          const float y = 0.24f + frand(s) * 0.2f;
          Col leaf = jitter(rgb(70, 98, 46), s, 0.16f);
          if (frand(s) < 0.12f) {
            leaf = rgb(118, 112, 60);
          }
          m.ellipsoid(P(t, y, (frand(s) - 0.5f) * 0.16f), {r, r * 0.9f, r}, 4, 6, leaf, Mat::Foliage);
        }
        break;
      }
      const float h = low ? 0.5f : 1.15f;
      const float th = low ? 0.26f : 0.22f;
      Col col = jitter(low ? rgb(182, 150, 110) : rgb(198, 172, 134), s, 0.04f);
      if (terrain == Terrain::Industrial) {
        col = jitter(rgb(150, 82, 60), s, 0.06f);
      } else if (terrain == Terrain::Mountain || terrain == Terrain::Arctic ||
                 terrain == Terrain::Forest || terrain == Terrain::Plains) {
        col = jitter(rgb(146, 140, 128), s, 0.06f);
      }
      g_wall_brick = terrain == Terrain::Industrial;
      // Centre post and arms toward connected neighbours.
      bool any = false;
      if (connect & 1) { wall_segment(m, {0, 0, 0}, {0.5f, 0, 0}, h, th, col, s, low); any = true; }
      if (connect & 2) { wall_segment(m, {-0.5f, 0, 0}, {0, 0, 0}, h, th, col, s, low); any = true; }
      if (connect & 4) { wall_segment(m, {0, 0, 0}, {0, 0, 0.5f}, h, th, col, s, low); any = true; }
      if (connect & 8) { wall_segment(m, {0, 0, -0.5f}, {0, 0, 0}, h, th, col, s, low); any = true; }
      if (!any) {
        const bool along_x = (variant & 1) != 0;
        wall_segment(m, along_x ? V3{-0.5f, 0, 0} : V3{0, 0, -0.5f},
                     along_x ? V3{0.5f, 0, 0} : V3{0, 0, 0.5f}, h, th, col, s, low);
      }
      break;
    }
    case TileKind::Sandbags: {
      const bool x_run = (connect & 3) != 0 || ((connect & 12) == 0 && (variant & 1));
      const V3 a = x_run ? V3{-0.5f, 0, 0.1f} : V3{0.1f, 0, -0.5f};
      const V3 b = x_run ? V3{0.5f, 0, 0.1f} : V3{0.1f, 0, 0.5f};
      for (int row = 0; row < 4; ++row) {
        const float off = row % 2 == 0 ? 0.f : 0.13f;
        const V3 shift = x_run ? V3{off, 0, 0} : V3{0, 0, off};
        sandbag_row(m, a + shift * 0.5f, b + shift * 0.5f, static_cast<float>(row) * 0.12f,
                    s, bagcol);
      }
      // Second row behind.
      const V3 back = x_run ? V3{0, 0, -0.2f} : V3{-0.2f, 0, 0};
      for (int row = 0; row < 3; ++row) {
        sandbag_row(m, a + back, b + back, static_cast<float>(row) * 0.12f, s, bagcol * 0.97f);
      }
      // Dug-in position: a spoil berm of raw earth in front and a dark,
      // trodden trench floor behind the bags.
      {
        const Col earth = biome_style(terrain).mud;
        const V3 mid = (a + b) * 0.5f;
        const V3 front = x_run ? V3{0, 0, 0.3f} : V3{0.3f, 0, 0};
        const V3 rear = x_run ? V3{0, 0, -0.46f} : V3{-0.46f, 0, 0};
        const V3 half_len = x_run ? V3{0.52f, 0, 0} : V3{0, 0, 0.52f};
        const V3 berm_r = x_run ? V3{0.56f, 0.07f, 0.16f} : V3{0.16f, 0.07f, 0.56f};
        m.pillow(mid + front, berm_r, jitter(earth, s, 0.05f), Mat::Sand);
        const V3 c0 = mid + rear - half_len;
        const V3 c1 = mid + rear + half_len;
        const V3 w = x_run ? V3{0, 0, 0.17f} : V3{0.17f, 0, 0};
        const Col floor_col = earth * 0.62f;
        m.tri(c0 - w + V3{0, 0.006f, 0}, c1 + w + V3{0, 0.006f, 0}, c1 - w + V3{0, 0.006f, 0}, floor_col, Mat::Sand);
        m.tri(c0 - w + V3{0, 0.006f, 0}, c0 + w + V3{0, 0.006f, 0}, c1 + w + V3{0, 0.006f, 0}, floor_col, Mat::Sand);
        m.tri(c0 - w + V3{0, 0.006f, 0}, c1 - w + V3{0, 0.006f, 0}, c1 + w + V3{0, 0.006f, 0}, floor_col, Mat::Sand);
        m.tri(c0 - w + V3{0, 0.006f, 0}, c1 + w + V3{0, 0.006f, 0}, c0 + w + V3{0, 0.006f, 0}, floor_col, Mat::Sand);
      }
      break;
    }
    case TileKind::Crate: {
      const int n = 1 + static_cast<int>(variant % 3);
      for (int i = 0; i < n; ++i) {
        const float sz = 0.28f + 0.08f * frand(s);
        const V3 c{(frand(s) - 0.5f) * 0.4f, 0.f, (frand(s) - 0.5f) * 0.4f};
        const float y0 = i == 2 ? 0.36f : 0.f;
        const Col col = jitter(rgb(130, 98, 62), s, 0.1f);
        m.box_rot(c + V3{0, y0 + sz * 0.5f, 0}, {sz * 0.5f, sz * 0.5f, sz * 0.5f},
                  frand(s) * 0.6f, col, Mat::Wood);
      }
      break;
    }
    case TileKind::Barrels: {
      const Col cols[] = {rgb(52, 84, 130), rgb(120, 70, 44), rgb(70, 90, 60)};
      const Col col = cols[variant % 3];
      const int n = 2 + static_cast<int>(variant % 3);
      for (int i = 0; i < n; ++i) {
        const V3 c{(frand(s) - 0.5f) * 0.5f, 0.f, (frand(s) - 0.5f) * 0.5f};
        m.cylinder(c, 0.14f, 0.14f, 0.42f, 10, jitter(col, s, 0.08f), Mat::Metal);
        m.cylinder(c + V3{0, 0.14f, 0}, 0.145f, 0.145f, 0.02f, 10, col * 0.7f, Mat::Metal, false);
      }
      break;
    }
    case TileKind::Container: {
      if ((variant & 0x80) != 0) {
        // Railway boxcar on two bogies, drawn from the first tile of the run.
        if ((connect & 2) == 0) {
          const Col body = jitter(rgb(120, 62, 44), s, 0.05f);
          m.box({-0.46f, 0.36f, -0.42f}, {2.46f, 1.42f, 0.42f}, body, body * 0.9f, Mat::Wood);
          // Curved roof and frame.
          m.box({-0.5f, 1.42f, -0.46f}, {2.5f, 1.48f, 0.46f}, body * 0.8f, Mat::Metal);
          m.box({-0.5f, 0.3f, -0.44f}, {2.5f, 0.38f, 0.44f}, rgb(40, 36, 34), Mat::Metal);
          // Vertical ribs and sliding doors.
          for (float x = -0.4f; x < 2.45f; x += 0.24f) {
            m.box({x, 0.38f, -0.44f}, {x + 0.035f, 1.42f, -0.42f}, body * 0.75f, Mat::Metal);
            m.box({x, 0.38f, 0.42f}, {x + 0.035f, 1.42f, 0.44f}, body * 0.75f, Mat::Metal);
          }
          m.box({0.7f, 0.42f, -0.45f}, {1.3f, 1.36f, -0.43f}, body * 0.85f, Mat::Wood);
          m.box({0.7f, 0.42f, 0.43f}, {1.3f, 1.36f, 0.45f}, body * 0.85f, Mat::Wood);
          // Bogies and wheels.
          for (float bx : {0.05f, 1.95f}) {
            m.box({bx - 0.3f, 0.12f, -0.3f}, {bx + 0.3f, 0.3f, 0.3f}, rgb(36, 34, 32), Mat::Metal);
            for (float wx : {bx - 0.18f, bx + 0.18f}) {
              for (float wz : {-0.24f, 0.24f}) {
                m.cylinder_axis({wx, 0.14f, wz - 0.03f}, {wx, 0.14f, wz + 0.03f}, 0.12f, 8,
                                rgb(50, 46, 42), Mat::Metal);
              }
            }
          }
        }
        break;
      }
      // Drawn once from the first tile of a run: spans 3 tiles along x.
      if ((connect & 2) == 0) {
        const Col cols[] = {rgb(62, 104, 128), rgb(56, 92, 116), rgb(140, 70, 44)};
        const Col col = cols[(variant / 3) % 3];
        m.box({-0.48f, 0.f, -0.48f}, {2.48f, 1.25f, 0.48f}, col, col * 1.05f, Mat::Metal);
        // Door end detail.
        m.box({2.48f, 0.05f, -0.44f}, {2.5f, 1.2f, 0.44f}, col * 0.85f, Mat::MetalZ);
        m.box({2.5f, 0.1f, -0.03f}, {2.52f, 1.15f, 0.03f}, col * 0.6f, Mat::Flat);
        // Corrugated side ribs, top rails and corner posts.
        for (float x = -0.36f; x < 2.4f; x += 0.16f) {
          m.box({x, 0.06f, -0.51f}, {x + 0.06f, 1.19f, -0.48f}, col * 0.9f, Mat::Metal);
          m.box({x, 0.06f, 0.48f}, {x + 0.06f, 1.19f, 0.51f}, col * 0.9f, Mat::Metal);
        }
        for (float x : {-0.5f, 2.42f}) {
          for (float z : {-0.52f, 0.44f}) {
            m.box({x, 0.f, z}, {x + 0.08f, 1.27f, z + 0.08f}, col * 0.7f, Mat::Metal);
          }
        }
        m.box({-0.5f, 1.2f, -0.52f}, {2.5f, 1.27f, -0.46f}, col * 0.75f, Mat::Metal);
        m.box({-0.5f, 1.2f, 0.46f}, {2.5f, 1.27f, 0.52f}, col * 0.75f, Mat::Metal);
        // Rust streaks.
        for (int r = 0; r < 4; ++r) {
          const float rx = -0.3f + static_cast<float>((s >> (r * 5)) % 25u) * 0.1f;
          m.box({rx, 0.3f, -0.515f}, {rx + 0.05f, 1.1f, -0.505f}, rgb(120, 70, 40), Mat::Flat);
        }
      }
      break;
    }
    case TileKind::Barrier: {
      // Jersey barrier section running along the connected line.
      const bool along_x = (connect & 3) != 0 || ((connect & 12) == 0 && (variant & 1) != 0);
      const std::vector<V3> prof = {{-0.2f, 0, 0}, {0.2f, 0, 0}, {0.08f, 0.13f, 0},
                                    {0.06f, 0.55f, 0}, {-0.06f, 0.55f, 0}, {-0.08f, 0.13f, 0}};
      Mesh b;
      extrude(b, prof, 0.47f, jitter(rgb(176, 172, 162), s, 0.04f), Mat::Concrete);
      Xf xf;
      xf.yaw = along_x ? 1.5707963f : 0.f;
      m.append(b, xf);
      break;
    }
    case TileKind::Wreck: {
      Mesh car;
      build_technical(car, (variant & 1) != 0, true);
      Xf xf;
      xf.yaw = static_cast<float>(variant) * 0.05f;
      xf.scale = 0.9f;
      m.append(car, xf);
      break;
    }
    case TileKind::Tree: {
      switch (terrain) {
        case Terrain::Forest:
          build_decor(m, variant % 3 == 0 ? decor::birch : variant % 3 == 1 ? decor::broadleaf : decor::pine,
                      variant);
          break;
        case Terrain::Mountain: build_decor(m, decor::pine, variant); break;
        case Terrain::Plains:
        case Terrain::Industrial: build_decor(m, decor::broadleaf, variant); break;
        case Terrain::Jungle: build_decor(m, decor::jungle_tree, variant); break;
        case Terrain::Arctic: build_decor(m, decor::snow_pine, variant); break;
        default: build_decor(m, decor::palm, variant); break;
      }
      break;
    }
    case TileKind::Rock: {
      const int n = 2 + static_cast<int>(variant % 3);
      for (int i = 0; i < n; ++i) {
        const V3 c{(frand(s) - 0.5f) * 0.5f, 0.f, (frand(s) - 0.5f) * 0.5f};
        const float r = 0.25f + 0.2f * frand(s);
        faceted_rock(m, c, {r * 1.1f, r * (0.7f + frand(s) * 0.6f), r}, jitter(rgb(132, 124, 112), s, 0.1f), s);
      }
      break;
    }
    case TileKind::Rubble: {
      for (int i = 0; i < 9; ++i) {
        const V3 c{(frand(s) - 0.5f) * 0.8f, 0.f, (frand(s) - 0.5f) * 0.8f};
        const float sz = 0.04f + 0.07f * frand(s);
        m.box_rot(c + V3{0, sz * 0.5f, 0}, {sz, sz * 0.6f, sz * 0.8f}, frand(s) * 3.f,
                  jitter(rgb(150, 124, 92), s, 0.12f), Mat::MudBrick);
      }
      break;
    }
    default:
      break;
  }
}


namespace {

// Gable roof over the box lo..hi (top at y0), ridge along x when `ridge_x`.
void gable_roof(Mesh& m, V3 lo, V3 hi, float y0, float rise, float over, bool ridge_x,
                Col col, Mat mat, Col gable_col, Mat gable_mat) {
  if (ridge_x) {
    const float zc = (lo.z + hi.z) * 0.5f;
    const float x0 = lo.x - over, x1 = hi.x + over;
    const float za = lo.z - over, zb = hi.z + over;
    const float drop = rise * over / std::max(0.01f, zc - lo.z);
    m.face({x0, y0 - drop, za}, {x1, y0 - drop, za}, {x1, y0 + rise, zc}, {x0, y0 + rise, zc},
           normalize(V3{0, zc - lo.z, -rise}), col, mat);
    m.face({x0, y0 - drop, zb}, {x1, y0 - drop, zb}, {x1, y0 + rise, zc}, {x0, y0 + rise, zc},
           normalize(V3{0, zc - lo.z, rise}), col, mat);
    for (float x : {lo.x, hi.x}) {
      m.tri({x, y0, lo.z}, {x, y0, hi.z}, {x, y0 + rise, zc}, gable_col, gable_mat);
      m.tri({x, y0, hi.z}, {x, y0, lo.z}, {x, y0 + rise, zc}, gable_col, gable_mat);
    }
  } else {
    const float xc = (lo.x + hi.x) * 0.5f;
    const float z0 = lo.z - over, z1 = hi.z + over;
    const float xa = lo.x - over, xb = hi.x + over;
    const float drop = rise * over / std::max(0.01f, xc - lo.x);
    m.face({xa, y0 - drop, z0}, {xa, y0 - drop, z1}, {xc, y0 + rise, z1}, {xc, y0 + rise, z0},
           normalize(V3{-rise, xc - lo.x, 0}), col, mat);
    m.face({xb, y0 - drop, z0}, {xb, y0 - drop, z1}, {xc, y0 + rise, z1}, {xc, y0 + rise, z0},
           normalize(V3{rise, xc - lo.x, 0}), col, mat);
    for (float z : {lo.z, hi.z}) {
      m.tri({lo.x, y0, z}, {hi.x, y0, z}, {xc, y0 + rise, z}, gable_col, gable_mat);
      m.tri({hi.x, y0, z}, {lo.x, y0, z}, {xc, y0 + rise, z}, gable_col, gable_mat);
    }
  }
}

// Windows on the four faces of lo..hi: dark panes with a frame and sill.
void window_rows(Mesh& m, V3 lo, V3 hi, int floors, float floor_h, float spacing, float pw,
                 float ph, float sill_y, Col frame, Col pane, bool mullions, std::uint32_t& s,
                 bool door_front, Col door_col) {
  auto face_openings = [&](bool along_x, float fixed, float sign, float a0, float a1, bool front) {
    const float len = a1 - a0;
    const int count = std::max(1, static_cast<int>(len / spacing));
    for (int i = 0; i < count; ++i) {
      const float t = a0 + (static_cast<float>(i) + 0.5f) * len / static_cast<float>(count);
      for (int f = 0; f < floors; ++f) {
        const bool door = front && door_front && f == 0 && i == count / 2;
        const float y0 = static_cast<float>(f) * floor_h + (door ? 0.f : sill_y);
        const float y1 = door ? std::min(floor_h * 0.8f, 0.9f) : y0 + ph;
        const float half = door ? std::max(pw, 0.2f) : pw * 0.5f;
        const float out = 0.012f * sign;
        const Col fill = door ? door_col : (frand(s) < 0.15f ? pane * 1.8f : pane);
        auto quad = [&](float u0, float u1, float v0, float v1, float o, Col c, Mat mt) {
          if (along_x) {
            m.face({u0, v0, fixed + o}, {u1, v0, fixed + o}, {u1, v1, fixed + o}, {u0, v1, fixed + o},
                   {0, 0, sign}, c, mt);
          } else {
            m.face({fixed + o, v0, u0}, {fixed + o, v0, u1}, {fixed + o, v1, u1}, {fixed + o, v1, u0},
                   {sign, 0, 0}, c, mt);
          }
        };
        quad(t - half - 0.03f, t + half + 0.03f, y0 - 0.03f, y1 + 0.03f, out, frame, Mat::Flat);
        quad(t - half, t + half, y0, y1, out * 1.6f, fill, door ? Mat::Wood : Mat::Flat);
        if (mullions && !door) {
          for (int k = 1; k < 3; ++k) {
            const float u = t - half + 2.f * half * static_cast<float>(k) / 3.f;
            quad(u - 0.008f, u + 0.008f, y0, y1, out * 2.2f, frame, Mat::Flat);
          }
          const float v = (y0 + y1) * 0.5f;
          quad(t - half, t + half, v - 0.008f, v + 0.008f, out * 2.2f, frame, Mat::Flat);
        }
        if (!door) {
          // Sill.
          if (along_x) {
            m.box({t - half - 0.04f, y0 - 0.05f, std::min(fixed, fixed + 0.05f * sign)},
                  {t + half + 0.04f, y0 - 0.02f, std::max(fixed, fixed + 0.05f * sign)}, frame * 0.9f,
                  Mat::Concrete);
          } else {
            m.box({std::min(fixed, fixed + 0.05f * sign), y0 - 0.05f, t - half - 0.04f},
                  {std::max(fixed, fixed + 0.05f * sign), y0 - 0.02f, t + half + 0.04f}, frame * 0.9f,
                  Mat::Concrete);
          }
        }
      }
    }
  };
  face_openings(true, hi.z, 1.f, lo.x + 0.2f, hi.x - 0.2f, false);
  face_openings(true, lo.z, -1.f, lo.x + 0.2f, hi.x - 0.2f, true);
  face_openings(false, hi.x, 1.f, lo.z + 0.2f, hi.z - 0.2f, true);
  face_openings(false, lo.x, -1.f, lo.z + 0.2f, hi.z - 0.2f, false);
}

void build_building_styled(Mesh& m, int w, int d, int floors, std::uint8_t style,
                           std::uint32_t& s) {
  const float fw = static_cast<float>(w) - 0.1f;
  const float fd = static_cast<float>(d) - 0.1f;
  const V3 lo{0.05f, 0.f, 0.05f};
  const bool ridge_x = w >= d;
  switch (style) {
    case 4:    // brick warehouse: tall floors, big grid windows, corrugated gable roof
    case 11: {  // ruined brick shell: same walls, roof partly gone
      const float fh = 1.6f;
      const float h = fh * static_cast<float>(floors);
      const V3 hi{lo.x + fw, h, lo.z + fd};
      const Col brick = jitter(rgb(150, 82, 60), s, 0.06f);
      m.box(lo, hi, brick, brick, Mat::Brick);
      // Pilasters and a dentil band under the eaves.
      for (float x = lo.x; x <= hi.x + 0.01f; x += std::max(0.8f, fw / std::max(1, w))) {
        for (float z : {lo.z - 0.04f, hi.z}) {
          m.box({x - 0.06f, 0.f, z}, {x + 0.06f, h, z + 0.04f}, brick * 0.92f, Mat::Brick);
        }
      }
      m.box({lo.x - 0.04f, h - 0.12f, lo.z - 0.04f}, {hi.x + 0.04f, h, hi.z + 0.04f}, brick * 0.85f,
            Mat::Brick);
      m.box({lo.x - 0.03f, 0.f, lo.z - 0.03f}, {hi.x + 0.03f, 0.18f, hi.z + 0.03f},
            rgb(120, 116, 108), Mat::Concrete);
      window_rows(m, lo, hi, floors, fh, 0.75f, 0.42f, 0.62f, 0.55f, rgb(170, 160, 140),
                  rgb(30, 34, 36), true, s, true, rgb(70, 78, 72));
      const Col roof = jitter(rgb(112, 108, 100), s, 0.06f);
      if (style == 4) {
        gable_roof(m, lo, hi, h, 0.55f, 0.12f, ridge_x, roof, ridge_x ? Mat::MetalZ : Mat::Metal, brick,
                   Mat::Brick);
        // Roof lights.
        const int n = std::max(1, w - 1);
        for (int i = 0; i < n; ++i) {
          const float x = lo.x + (static_cast<float>(i) + 0.5f) * fw / static_cast<float>(n);
          m.box({x - 0.15f, h + 0.3f, lo.z + fd * 0.3f}, {x + 0.15f, h + 0.33f, lo.z + fd * 0.42f},
                rgb(150, 170, 176), Mat::Flat);
        }
      } else {
        // Broken roof: a few rafters left.
        for (float x = lo.x + 0.3f; x < hi.x; x += 0.5f) {
          if (frand(s) < 0.5f) {
            m.beam({x, h, lo.z}, {x, h + 0.4f, (lo.z + hi.z) * 0.5f}, 0.03f, 0.04f, rgb(70, 60, 50), Mat::Wood);
          }
        }
      }
      break;
    }
    case 5: {  // farmhouse: white plaster, red tile gable roof, chimney
      const float fh = 1.25f;
      const float h = fh * static_cast<float>(floors);
      const V3 hi{lo.x + fw, h, lo.z + fd};
      const Col wall = jitter(rgb(222, 214, 196), s, 0.04f);
      m.box(lo, hi, wall, wall, Mat::Plaster);
      m.box({lo.x - 0.02f, 0.f, lo.z - 0.02f}, {hi.x + 0.02f, 0.2f, hi.z + 0.02f}, rgb(130, 126, 118),
            Mat::Concrete);
      window_rows(m, lo, hi, floors, fh, 0.8f, 0.3f, 0.42f, 0.5f, rgb(240, 236, 226),
                  rgb(36, 44, 50), true, s, true, rgb(92, 64, 44));
      const Col roof = jitter(rgb(150, 70, 50), s, 0.08f);
      gable_roof(m, lo, hi, h, 0.7f, 0.15f, ridge_x, roof, ridge_x ? Mat::MetalZ : Mat::Metal, wall,
                 Mat::Plaster);
      const float cx = lo.x + fw * 0.7f, cz = lo.z + fd * 0.5f;
      m.box({cx - 0.1f, h, cz - 0.1f}, {cx + 0.1f, h + 0.85f, cz + 0.1f}, rgb(140, 84, 64), Mat::Brick);
      break;
    }
    case 6:
    case 12: {  // log cabin (12: snowed in)
      const float h = 1.15f;
      const V3 hi{lo.x + fw, h, lo.z + fd};
      const Col logs = jitter(rgb(110, 80, 56), s, 0.06f);
      for (float y = 0.f; y < h; y += 0.14f) {
        m.box({lo.x, y, lo.z}, {hi.x, y + 0.13f, hi.z}, logs * (0.9f + 0.15f * frand(s)), Mat::Wood);
      }
      window_rows(m, lo, hi, 1, h, 1.0f, 0.28f, 0.32f, 0.45f, rgb(200, 190, 160), rgb(34, 38, 40), true,
                  s, true, rgb(80, 56, 40));
      const Col roof = style == 12 ? rgb(236, 240, 244) : jitter(rgb(76, 82, 74), s, 0.05f);
      gable_roof(m, lo, hi, h, 0.75f, 0.2f, ridge_x, roof, style == 12 ? Mat::Snow : Mat::MetalZ, logs,
                 Mat::Wood);
      break;
    }
    case 7: {  // stilt hut: plank walls on posts, thatch roof
      const float base = 0.45f;
      const float h = base + 1.0f;
      for (float x : {lo.x + 0.08f, lo.x + fw - 0.08f}) {
        for (float z : {lo.z + 0.08f, lo.z + fd - 0.08f}) {
          m.cylinder({x, 0.f, z}, 0.05f, 0.05f, base, 6, rgb(92, 70, 48), Mat::Wood, false);
        }
      }
      const V3 bl{lo.x, base, lo.z};
      const V3 hi{lo.x + fw, h, lo.z + fd};
      const Col planks = jitter(rgb(140, 110, 72), s, 0.06f);
      m.box(bl, hi, planks, planks, Mat::Wood);
      m.box({lo.x - 0.15f, base - 0.05f, lo.z - 0.15f}, {hi.x + 0.15f, base, hi.z + 0.15f},
            rgb(118, 90, 60), Mat::Wood);
      const Col thatch = jitter(rgb(150, 128, 78), s, 0.08f);
      gable_roof(m, bl, hi, h, 0.8f, 0.3f, ridge_x, thatch, Mat::Thatch, planks, Mat::Wood);
      m.box({lo.x + fw * 0.4f, base + 0.02f, lo.z - 0.01f}, {lo.x + fw * 0.6f, base + 0.7f, lo.z},
            rgb(40, 30, 22), Mat::Flat);
      break;
    }
    case 8: {  // stone hut: rough grey stone, flat slate roof with lip
      const float h = 1.2f;
      const V3 hi{lo.x + fw, h, lo.z + fd};
      const Col stone = jitter(rgb(150, 144, 132), s, 0.06f);
      m.box(lo, hi, stone, stone, Mat::Rock);
      window_rows(m, lo, hi, 1, h, 1.0f, 0.24f, 0.28f, 0.5f, rgb(100, 90, 78), rgb(28, 26, 24), false,
                  s, true, rgb(80, 60, 44));
      m.box({lo.x - 0.1f, h, lo.z - 0.1f}, {hi.x + 0.1f, h + 0.12f, hi.z + 0.1f}, rgb(90, 92, 96),
            Mat::Rock);
      break;
    }
    case 9: {  // concrete block: panel walls, flat roof, balconies
      const float fh = 1.25f;
      const int fl = std::max(2, floors + 1);
      const float h = fh * static_cast<float>(fl);
      const V3 hi{lo.x + fw, h, lo.z + fd};
      const Col conc = jitter(rgb(170, 168, 160), s, 0.05f);
      m.box(lo, hi, conc, conc * 0.9f, Mat::Concrete);
      for (int f = 1; f < fl; ++f) {
        const float y = static_cast<float>(f) * fh;
        m.box({lo.x - 0.02f, y - 0.03f, lo.z - 0.02f}, {hi.x + 0.02f, y, hi.z + 0.02f}, conc * 0.8f,
              Mat::Concrete);
      }
      window_rows(m, lo, hi, fl, fh, 0.7f, 0.36f, 0.5f, 0.45f, rgb(190, 188, 180), rgb(34, 40, 46),
                  true, s, true, rgb(60, 64, 66));
      m.box({lo.x, h, lo.z}, {hi.x, h + 0.12f, lo.z + 0.08f}, conc * 0.85f, Mat::Concrete);
      m.box({lo.x, h, hi.z - 0.08f}, {hi.x, h + 0.12f, hi.z}, conc * 0.85f, Mat::Concrete);
      break;
    }
    case 10:
    default: {  // whitewashed coastal house: flat roof, blue shutters
      const float fh = 1.25f;
      const float h = fh * static_cast<float>(floors);
      const V3 hi{lo.x + fw, h, lo.z + fd};
      const Col wall = jitter(rgb(236, 234, 226), s, 0.03f);
      m.box(lo, hi, wall, wall, Mat::Plaster);
      window_rows(m, lo, hi, floors, fh, 0.85f, 0.28f, 0.4f, 0.5f, rgb(60, 110, 160), rgb(30, 50, 70),
                  false, s, true, rgb(50, 100, 150));
      m.box({lo.x, h, lo.z}, {hi.x, h + 0.16f, lo.z + 0.08f}, wall, Mat::Plaster);
      m.box({lo.x, h, hi.z - 0.08f}, {hi.x, h + 0.16f, hi.z}, wall, Mat::Plaster);
      m.box({lo.x, h, lo.z}, {lo.x + 0.08f, h + 0.16f, hi.z}, wall, Mat::Plaster);
      m.box({hi.x - 0.08f, h, lo.z}, {hi.x, h + 0.16f, hi.z}, wall, Mat::Plaster);
      break;
    }
  }
}

}  // namespace

void build_building(Mesh& m, int w, int d, int floors, std::uint8_t style,
                    std::uint32_t seed) {
  const std::size_t first_tri = m.tris.size();
  std::uint32_t s = seed * 747796405u + 11u;
  if (style >= 4) {
    build_building_styled(m, w, d, floors, style, s);
    for (std::size_t i = first_tri; i < m.tris.size(); ++i) {
      m.tris[i].origin = V3{};
    }
    return;
  }
  const Col walls[] = {rgb(196, 158, 112), rgb(186, 146, 100), rgb(204, 172, 128),
                       rgb(178, 140, 98)};
  const Col wall = jitter(walls[style % 4], s, 0.03f);
  const float fw = static_cast<float>(w) - 0.08f;
  const float fd = static_cast<float>(d) - 0.08f;
  const float h = 1.35f * static_cast<float>(floors) + 0.1f;
  const V3 lo{0.04f, 0.f, 0.04f};
  const V3 hi{0.04f + fw, h, 0.04f + fd};
  m.box(lo, hi, wall, wall * 0.97f, Mat::MudBrick);
  // Parapet around the roof.
  const float pt = 0.1f;
  const float ph = 0.18f;
  m.box({lo.x, h, lo.z}, {hi.x, h + ph, lo.z + pt}, wall, wall * 1.04f, Mat::MudBrick);
  m.box({lo.x, h, hi.z - pt}, {hi.x, h + ph, hi.z}, wall, wall * 1.04f, Mat::MudBrick);
  m.box({lo.x, h, lo.z}, {lo.x + pt, h + ph, hi.z}, wall, wall * 1.04f, Mat::MudBrick);
  m.box({hi.x - pt, h, lo.z}, {hi.x, h + ph, hi.z}, wall, wall * 1.04f, Mat::MudBrick);
  // Roof beam ends (protruding timbers below the parapet).
  const Col timber = rgb(96, 70, 46);
  for (float x = lo.x + 0.3f; x < hi.x - 0.2f; x += 0.45f) {
    for (float z : {lo.z, hi.z}) {
      const float dz = z == lo.z ? -0.12f : 0.12f;
      m.box({x - 0.025f, h - 0.12f, std::min(z, z + dz)},
            {x + 0.025f, h - 0.07f, std::max(z, z + dz)}, timber, Mat::Wood);
    }
  }
  for (float z = lo.z + 0.3f; z < hi.z - 0.2f; z += 0.45f) {
    for (float x : {lo.x, hi.x}) {
      const float dx = x == lo.x ? -0.12f : 0.12f;
      m.box({std::min(x, x + dx), h - 0.12f, z - 0.025f},
            {std::max(x, x + dx), h - 0.07f, z + 0.025f}, timber, Mat::Wood);
    }
  }
  // Doors and windows on each face.
  auto openings = [&](bool along_x, float fixed, float sign, float span0, float span1) {
    const float len = span1 - span0;
    int count = std::max(1, static_cast<int>(len / 0.9f));
    for (int i = 0; i < count; ++i) {
      const float t = span0 + (static_cast<float>(i) + 0.5f) * len / static_cast<float>(count);
      const bool door = i == 0 && frand(s) < 0.6f;
      for (int f = 0; f < floors; ++f) {
        const float y0 = static_cast<float>(f) * 1.35f + (door && f == 0 ? 0.0f : 0.55f);
        const float y1 = door && f == 0 ? static_cast<float>(f) * 1.35f + 0.85f
                                        : static_cast<float>(f) * 1.35f + 0.9f;
        const float half = door && f == 0 ? 0.17f : 0.12f;
        const Col fill = door && f == 0 ? (frand(s) < 0.5f ? rgb(70, 52, 34) : rgb(58, 88, 104))
                                        : rgb(26, 22, 20);
        const float out = 0.012f * sign;
        if (along_x) {
          m.face({t - half, y0, fixed + out}, {t + half, y0, fixed + out},
                 {t + half, y1, fixed + out}, {t - half, y1, fixed + out}, {0, 0, sign},
                 fill, door ? Mat::Wood : Mat::Flat);
          // Lintel.
          m.box({t - half - 0.05f, y1, std::min(fixed, fixed + 0.05f * sign)},
                {t + half + 0.05f, y1 + 0.05f, std::max(fixed, fixed + 0.05f * sign)},
                timber, Mat::Wood);
        } else {
          m.face({fixed + out, y0, t - half}, {fixed + out, y0, t + half},
                 {fixed + out, y1, t + half}, {fixed + out, y1, t - half}, {sign, 0, 0},
                 fill, door ? Mat::Wood : Mat::Flat);
          m.box({std::min(fixed, fixed + 0.05f * sign), y1, t - half - 0.05f},
                {std::max(fixed, fixed + 0.05f * sign), y1 + 0.05f, t + half + 0.05f},
                timber, Mat::Wood);
        }
      }
    }
  };
  openings(true, hi.z, 1.f, lo.x + 0.2f, hi.x - 0.2f);
  openings(true, lo.z, -1.f, lo.x + 0.2f, hi.x - 0.2f);
  openings(false, hi.x, 1.f, lo.z + 0.2f, hi.z - 0.2f);
  openings(false, lo.x, -1.f, lo.z + 0.2f, hi.z - 0.2f);
  // Roof clutter.
  if (frand(s) < 0.5f) {
    const V3 c{lo.x + 0.4f + frand(s) * (fw - 0.8f), h, lo.z + 0.4f + frand(s) * (fd - 0.8f)};
    m.cylinder(c, 0.18f, 0.18f, 0.32f, 10, rgb(70, 72, 76), Mat::Metal);
  }
  if (frand(s) < 0.6f) {
    const V3 c{lo.x + 0.3f + frand(s) * (fw - 0.6f), h, lo.z + 0.3f + frand(s) * (fd - 0.6f)};
    m.box_rot(c + V3{0, 0.1f, 0}, {0.15f, 0.1f, 0.12f}, frand(s), rgb(124, 96, 64), Mat::Wood);
  }
  // Stair block on one side for flavour.
  if (style % 2 == 0 && w >= 2) {
    for (int i = 0; i < 4; ++i) {
      const float sy = static_cast<float>(i + 1) * h / 5.f;
      m.box({hi.x - 0.35f - static_cast<float>(i) * 0.22f, 0.f, hi.z},
            {hi.x - 0.13f - static_cast<float>(i) * 0.22f, sy, hi.z + 0.26f}, wall * 0.96f,
            Mat::MudBrick);
    }
  }
  for (std::size_t i = first_tri; i < m.tris.size(); ++i) {
    m.tris[i].origin = V3{};
  }
}

void build_decor(Mesh& m, std::uint8_t type, std::uint8_t variant) {
  const std::size_t first_tri = m.tris.size();
  std::uint32_t s = variant * 3266489917u + 5u;
  switch (type) {
    case 0: {  // date palm
      const float h = 1.9f + frand(s) * 0.9f;
      const float lean_x = (frand(s) - 0.5f) * 0.4f;
      const float lean_z = (frand(s) - 0.5f) * 0.4f;
      const int segs = 7;
      V3 prev{0, 0, 0};
      for (int i = 1; i <= segs; ++i) {
        const float t = static_cast<float>(i) / segs;
        const V3 p{lean_x * t * t, h * t, lean_z * t * t};
        const float r = 0.085f - 0.03f * t;
        m.cylinder(prev, r + 0.01f, r, length(p - prev), 7, rgb(112, 88, 62) * (0.9f + 0.1f * frand(s)),
                   Mat::Wood, false);
        prev = p;
      }
      const V3 top = prev;
      const int fronds = 11;
      for (int i = 0; i < fronds; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / fronds + frand(s) * 0.4f;
        const float len = 0.85f + frand(s) * 0.35f;
        const V3 dir{std::cos(a), 0.f, std::sin(a)};
        const V3 side{-dir.z, 0.f, dir.x};
        const float droop = 0.35f + frand(s) * 0.3f;
        const Col leaf = jitter(rgb(78, 104, 52), s, 0.15f);
        V3 p0 = top;
        for (int k = 1; k <= 4; ++k) {
          const float t = static_cast<float>(k) / 4.f;
          const V3 p1 = top + dir * (len * t) + V3{0, 0.25f * t - droop * t * t, 0};
          const float wdt = 0.13f * std::sin(t * k_pi) + 0.02f;
          m.tri(p0, p1 + side * wdt, p1 - side * wdt, leaf, Mat::Foliage);
          m.tri(p0 + side * 0.03f, p0 - side * 0.03f, p1, leaf * 0.9f, Mat::Foliage);
          p0 = p1;
        }
      }
      // Date clusters.
      m.ellipsoid(top + V3{0.05f, -0.1f, 0.05f}, {0.08f, 0.1f, 0.08f}, 3, 6,
                  rgb(150, 96, 40), Mat::Flat);
      break;
    }
    case 1: {  // scrub bush
      const int n = 5 + static_cast<int>(variant % 4);
      const Col base = (variant & 4) != 0 ? rgb(116, 116, 70) : rgb(96, 104, 58);
      for (int i = 0; i < n; ++i) {
        const V3 c{(frand(s) - 0.5f) * 0.3f, 0.f, (frand(s) - 0.5f) * 0.3f};
        const float r = 0.08f + 0.08f * frand(s);
        m.ellipsoid(c + V3{0, r * 0.6f, 0}, {r, r * 0.8f, r}, 3, 6, jitter(base, s, 0.15f),
                    Mat::Foliage);
      }
      break;
    }
    case 2: {  // debris: stones, planks, tyre
      for (int i = 0; i < 4; ++i) {
        const V3 c{(frand(s) - 0.5f) * 0.4f, 0.f, (frand(s) - 0.5f) * 0.4f};
        if (frand(s) < 0.5f) {
          m.box_rot(c + V3{0, 0.015f, 0}, {0.18f, 0.012f, 0.03f}, frand(s) * 3.f,
                    rgb(110, 84, 58), Mat::Wood);
        } else {
          const float r = 0.03f + 0.04f * frand(s);
          m.ellipsoid(c + V3{0, r * 0.4f, 0}, {r, r * 0.6f, r}, 3, 5,
                      jitter(rgb(150, 134, 112), s, 0.1f), Mat::Rock);
        }
      }
      break;
    }
    case 3: {  // tyre tracks (flat dark strips on the ground)
      const float len = 1.5f + frand(s) * 2.f;
      for (int k = -1; k <= 1; k += 2) {
        const float x = static_cast<float>(k) * 0.32f;
        m.face({x - 0.06f, 0.006f, -len * 0.5f}, {x + 0.06f, 0.006f, -len * 0.5f},
               {x + 0.06f, 0.006f, len * 0.5f}, {x - 0.06f, 0.006f, len * 0.5f}, {0, 1, 0},
               rgb(140, 118, 92), Mat::Road);
      }
      break;
    }
    case 4: {  // pine / broadleaf tree
      const float h = 1.6f + frand(s) * 0.8f;
      m.cylinder({0, 0, 0}, 0.08f, 0.05f, h * 0.45f, 6, rgb(92, 70, 50), Mat::Wood, false);
      for (int i = 0; i < 3; ++i) {
        const float y = h * (0.3f + 0.22f * static_cast<float>(i));
        const float r = 0.55f - 0.15f * static_cast<float>(i);
        m.cylinder({0, y, 0}, r, 0.02f, h * 0.4f, 8,
                   jitter(rgb(62, 90, 52), s, 0.12f), Mat::Foliage);
      }
      break;
    }
    case 6: {  // pebbles
      for (int i = 0; i < 6; ++i) {
        const V3 c{(frand(s) - 0.5f) * 0.7f, 0.f, (frand(s) - 0.5f) * 0.7f};
        const float r = 0.015f + 0.03f * frand(s);
        m.box_rot(c + V3{0, r * 0.4f, 0}, {r, r * 0.6f, r * 0.8f}, frand(s) * 3.f,
                  jitter(rgb(160, 140, 112), s, 0.15f), Mat::Rock);
      }
      break;
    }
    case 7: {  // dry grass tuft
      const Col straw = jitter(rgb(170, 150, 96), s, 0.12f);
      const int blades = 7;
      for (int i = 0; i < blades; ++i) {
        const float a = frand(s) * 6.283f;
        const float h = 0.08f + 0.1f * frand(s);
        const V3 b{std::cos(a) * 0.03f, 0.f, std::sin(a) * 0.03f};
        const V3 tip = b * 3.f + V3{0, h, 0};
        const V3 side{-std::sin(a) * 0.012f, 0.f, std::cos(a) * 0.012f};
        m.tri(b - side, b + side, tip, straw, Mat::Foliage);
      }
      break;
    }
    case 5: {  // boulder
      const float r = 0.2f + frand(s) * 0.25f;
      faceted_rock(m, {0, 0, 0}, {r, r * 0.75f, r * 0.85f}, jitter(rgb(136, 128, 116), s, 0.1f), s);
      break;
    }
    case 8:     // broadleaf tree
    case 18: {  // birch
      const bool birch = type == 18;
      const float h = 1.7f + frand(s) * 1.0f;
      const Col bark = birch ? rgb(214, 210, 200) : rgb(86, 68, 50);
      m.cylinder({0, 0, 0}, 0.07f, 0.05f, h * 0.55f, 6, bark, Mat::Wood, false);
      const int blobs = 4 + static_cast<int>(frand(s) * 3.f);
      const Col leaf = birch ? rgb(120, 140, 70) : rgb(74, 98, 50);
      for (int i = 0; i < blobs; ++i) {
        const float a = frand(s) * 6.283f;
        const float r = 0.15f + frand(s) * 0.3f;
        const V3 c{std::cos(a) * r, h * (0.6f + 0.3f * frand(s)), std::sin(a) * r};
        const float rr = (birch ? 0.3f : 0.42f) + frand(s) * 0.2f;
        m.ellipsoid(c, {rr, rr * 0.8f, rr}, 4, 7, jitter(leaf, s, 0.14f), Mat::Foliage);
      }
      break;
    }
    case 9: {  // rail segment along x: two rails on timber sleepers on ballast
      const bool along_z = (variant & 1) != 0;
      auto P = [&](float x, float y, float z) { return along_z ? V3{z, y, x} : V3{x, y, z}; };
      const Col ballast = rgb(120, 112, 100);
      {
        const V3 a = P(-0.5f, 0.f, -0.45f), b = P(0.5f, 0.05f, 0.45f);
        m.box({std::min(a.x, b.x), 0.f, std::min(a.z, b.z)}, {std::max(a.x, b.x), 0.05f, std::max(a.z, b.z)},
              ballast, Mat::Rock);
      }
      for (float x = -0.42f; x < 0.5f; x += 0.21f) {
        const V3 a = P(x - 0.05f, 0.05f, -0.36f), b = P(x + 0.05f, 0.09f, 0.36f);
        m.box({std::min(a.x, b.x), 0.05f, std::min(a.z, b.z)}, {std::max(a.x, b.x), 0.09f, std::max(a.z, b.z)},
              jitter(rgb(82, 66, 52), s, 0.1f), Mat::Wood);
      }
      for (float z : {-0.22f, 0.22f}) {
        const V3 a = P(-0.5f, 0.09f, z - 0.025f), b = P(0.5f, 0.14f, z + 0.025f);
        m.box({std::min(a.x, b.x), 0.09f, std::min(a.z, b.z)}, {std::max(a.x, b.x), 0.14f, std::max(a.z, b.z)},
              rgb(110, 92, 80), Mat::Metal);
      }
      break;
    }
    case 10: {  // chain-link fence panel along x (1 unit) with posts
      const bool along_z = (variant & 1) != 0;
      auto P = [&](float x, float y) { return along_z ? V3{0.f, y, x} : V3{x, y, 0.f}; };
      const Col post = rgb(120, 122, 118);
      m.cylinder(P(-0.5f, 0.f), 0.025f, 0.025f, 0.95f, 5, post, Mat::Metal, false);
      const Col mesh_col = rgb(150, 152, 146);
      // Mesh as a sparse lattice of thin diagonal strands.
      for (int i = 0; i < 6; ++i) {
        const float x = -0.5f + static_cast<float>(i) * 0.2f;
        m.beam(P(x, 0.05f), P(std::min(0.5f, x + 0.3f), 0.9f), 0.004f, 0.004f, mesh_col, Mat::Metal);
        m.beam(P(std::min(0.5f, x + 0.3f), 0.05f), P(x, 0.9f), 0.004f, 0.004f, mesh_col, Mat::Metal);
      }
      m.beam(P(-0.5f, 0.92f), P(0.5f, 0.92f), 0.012f, 0.012f, post, Mat::Metal);
      break;
    }
    case 11: {  // jungle tree: tall trunk, buttress roots, broad umbrella canopy
      const float h = 2.4f + frand(s) * 1.3f;
      m.cylinder({0, 0, 0}, 0.13f, 0.08f, h, 7, rgb(104, 92, 74), Mat::Wood, false);
      for (int i = 0; i < 4; ++i) {
        const float a = static_cast<float>(i) * 1.57f + frand(s);
        m.beam({0, 0.35f, 0}, {std::cos(a) * 0.35f, 0.f, std::sin(a) * 0.35f}, 0.03f, 0.08f,
               rgb(96, 84, 66), Mat::Wood);
      }
      for (int i = 0; i < 6; ++i) {
        const float a = frand(s) * 6.283f;
        const float r = 0.2f + frand(s) * 0.55f;
        const V3 c{std::cos(a) * r, h - 0.1f + frand(s) * 0.35f, std::sin(a) * r};
        m.ellipsoid(c, {0.6f, 0.28f, 0.6f}, 4, 7, jitter(rgb(52, 90, 40), s, 0.15f), Mat::Foliage);
      }
      break;
    }
    case 12: {  // snow-laden conifer
      const float h = 1.6f + frand(s) * 0.9f;
      m.cylinder({0, 0, 0}, 0.07f, 0.05f, h * 0.4f, 6, rgb(80, 64, 50), Mat::Wood, false);
      for (int i = 0; i < 4; ++i) {
        const float y = h * (0.22f + 0.19f * static_cast<float>(i));
        const float r = 0.56f - 0.12f * static_cast<float>(i);
        m.cylinder({0, y, 0}, r, 0.02f, h * 0.32f, 8, jitter(rgb(46, 70, 54), s, 0.1f), Mat::Foliage);
        m.cylinder({0, y + h * 0.1f, 0}, r * 0.75f, 0.02f, h * 0.24f, 8, rgb(232, 236, 242), Mat::Snow);
      }
      break;
    }
    case 13: {  // green grass tuft
      // A clump of a few tufts, some dried at the tips, so grass reads as
      // texture across the ground instead of lone spikes.
      const Col g = jitter(rgb(96, 120, 56), s, 0.15f);
      const Col dry = rgb(150, 140, 86);
      for (int i = 0; i < 22; ++i) {
        const float a = frand(s) * 6.283f;
        const float h = 0.08f + 0.14f * frand(s);
        const float spread = 0.03f + 0.16f * frand(s);
        const float ca = frand(s) * 6.283f;
        const V3 b{std::cos(ca) * spread + std::cos(a) * 0.03f, 0.f, std::sin(ca) * spread + std::sin(a) * 0.03f};
        const Col gc = i % 4 == 0 ? mix(g, dry, 0.6f) : g;
        const V3 tip = b + V3{std::cos(a) * 0.06f, h, std::sin(a) * 0.06f};
        const V3 side{-std::sin(a) * 0.014f, 0.f, std::cos(a) * 0.014f};
        m.tri(b - side, b + side, tip, gc, Mat::Foliage);
        m.tri(b + side, b - side, tip, gc, Mat::Foliage);
      }
      break;
    }
    case 14: {  // leafy bush
      for (int i = 0; i < 4; ++i) {
        const V3 c{(frand(s) - 0.5f) * 0.35f, 0.18f + frand(s) * 0.1f, (frand(s) - 0.5f) * 0.35f};
        const float r = 0.2f + frand(s) * 0.12f;
        m.ellipsoid(c, {r, r * 0.8f, r}, 4, 6, jitter(rgb(70, 96, 46), s, 0.15f), Mat::Foliage);
      }
      break;
    }
    case 15: {  // wooden utility pole with cross arm
      m.cylinder({0, 0, 0}, 0.045f, 0.035f, 2.6f, 6, rgb(90, 72, 56), Mat::Wood, false);
      m.beam({-0.35f, 2.4f, 0}, {0.35f, 2.4f, 0}, 0.025f, 0.03f, rgb(90, 72, 56), Mat::Wood);
      break;
    }
    case 16: {  // reeds
      const Col g = jitter(rgb(150, 150, 90), s, 0.12f);
      for (int i = 0; i < 12; ++i) {
        const V3 b{(frand(s) - 0.5f) * 0.4f, 0.f, (frand(s) - 0.5f) * 0.4f};
        const V3 tip = b + V3{(frand(s) - 0.5f) * 0.1f, 0.3f + frand(s) * 0.25f, (frand(s) - 0.5f) * 0.1f};
        m.beam(b, tip, 0.008f, 0.008f, g, Mat::Foliage);
      }
      break;
    }
    case 17: {  // fern
      const Col g = jitter(rgb(64, 110, 48), s, 0.15f);
      for (int i = 0; i < 7; ++i) {
        const float a = static_cast<float>(i) * 0.9f + frand(s);
        const V3 dir{std::cos(a), 0.f, std::sin(a)};
        const V3 side{-dir.z * 0.06f, 0.f, dir.x * 0.06f};
        const V3 tip = dir * 0.45f + V3{0, 0.12f, 0};
        const V3 mid = dir * 0.2f + V3{0, 0.22f, 0};
        m.tri(V3{}, mid + side, tip, g, Mat::Foliage);
        m.tri(V3{}, tip, mid - side, g, Mat::Foliage);
        m.tri(V3{}, tip, mid + side, g, Mat::Foliage);
        m.tri(V3{}, mid - side, tip, g, Mat::Foliage);
      }
      break;
    }
    default:
      break;
  }
  for (std::size_t i = first_tri; i < m.tris.size(); ++i) {
    m.tris[i].origin = V3{};
  }
}

}  // namespace gsg::tactical::gfx
