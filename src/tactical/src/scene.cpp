#include "scene.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace gsg::tactical::gfx {
namespace {

float roadness(const BattleMap& map, float x, float z) {
  // Average over four samples around the point; roads extend past the edges.
  float sum = 0.f;
  for (float oz : {-0.25f, 0.25f}) {
    for (float ox : {-0.25f, 0.25f}) {
      const int tx = std::clamp(static_cast<int>(std::floor(x + ox)), 0, map.width - 1);
      const int tz = std::clamp(static_cast<int>(std::floor(z + oz)), 0, map.height - 1);
      const auto k = map.at({tx, tz}).kind;
      sum += (k == TileKind::Road) ? 1.f : (k == TileKind::Rubble ? 0.4f : 0.f);
    }
  }
  return sum * 0.25f;
}


bool is_water(const BattleMap& map, float x, float z) {
  const Point p{static_cast<int>(std::floor(x)), static_cast<int>(std::floor(z))};
  if (map.in_bounds(p)) {
    return map.at(p).kind == TileKind::Water;
  }
  // Outside the map, water continues from the nearest edge tile.
  const Point q{std::clamp(p.x, 0, map.width - 1), std::clamp(p.y, 0, map.height - 1)};
  return map.at(q).kind == TileKind::Water;
}

// Height of the ground outside the playable map. Mountain battles sit in a
// valley whose sides climb away from the map edge; other biomes stay flat.
// The map itself is always flat, so rules and units are untouched.
float outskirts_height(const BattleMap& map, float x, float z) {
  if (map.terrain != Terrain::Mountain) {
    return 0.f;
  }
  const float dx = std::max({0.f, -x, x - static_cast<float>(map.width)});
  const float dz = std::max({0.f, -z, z - static_cast<float>(map.height)});
  const float d = std::sqrt(dx * dx + dz * dz) - 1.5f;
  if (d <= 0.f) {
    return 0.f;
  }
  const float ridge = fbm2(x * 0.22f + 11.f, z * 0.22f - 5.f, 4);
  return std::min(7.f, d * (0.55f + ridge * 0.9f));
}

int connect_bits(const BattleMap& map, Point p, TileKind kind) {
  int bits = 0;
  auto same = [&](int dx, int dy) {
    const Point q{p.x + dx, p.y + dy};
    if (!map.in_bounds(q)) {
      return false;
    }
    const auto k = map.at(q).kind;
    if (kind == TileKind::Wall || kind == TileKind::LowWall) {
      return k == TileKind::Wall || k == TileKind::LowWall || k == TileKind::Building;
    }
    return k == kind;
  };
  if (same(1, 0)) bits |= 1;
  if (same(-1, 0)) bits |= 2;
  if (same(0, 1)) bits |= 4;
  if (same(0, -1)) bits |= 8;
  return bits;
}

float tile_height(TileKind k, int floors) {
  switch (k) {
    case TileKind::Building: return 1.35f * static_cast<float>(floors) + 0.28f;
    case TileKind::Wall: return 1.15f;
    case TileKind::Container: return 1.25f;
    case TileKind::Rock: return 0.6f;
    case TileKind::LowWall:
    case TileKind::Sandbags:
    case TileKind::Barrier:
      return 0.48f;
    case TileKind::Crate:
    case TileKind::Barrels:
    case TileKind::Wreck:
      return 0.4f;
    default:
      return 0.f;
  }
}

}  // namespace

void StaticScene::build(const BattleMap& map, std::uint64_t seed) {
  ground.clear();
  props.clear();
  const int B = k_outskirts;
  lo = {-static_cast<float>(B), 0.f, -static_cast<float>(B)};
  hi = {static_cast<float>(map.width + B), 3.5f, static_cast<float>(map.height + B)};
  const BiomeStyle& bio = biome_style(map.terrain);
  const Col sand = bio.ground;
  const Col road = bio.road;

  const auto vheight = [&](float x, float z) { return outskirts_height(map, x, z); };
  if (map.terrain == Terrain::Mountain) {
    hi.y = 7.5f;
  }

  // --- ground grid (0.5 spacing) --------------------------------------------
  const float step = 0.5f;
  const int nx = static_cast<int>((hi.x - lo.x) / step);
  const int nz = static_cast<int>((hi.z - lo.z) / step);
  std::vector<Col> vcol(static_cast<std::size_t>((nx + 1) * (nz + 1)));
  std::vector<float> vroad(vcol.size());
  for (int j = 0; j <= nz; ++j) {
    for (int i = 0; i <= nx; ++i) {
      const float x = lo.x + static_cast<float>(i) * step;
      const float z = lo.z + static_cast<float>(j) * step;
      const float r = roadness(map, x, z);
      const float tint = fbm2(x * 0.18f + 3.f, z * 0.18f, 3);
      Col c = mix(sand * 0.94f, bio.ground_alt, tint);
      // Trodden earth in patches and around dug-in positions.
      // Industrial yards are churned up far more than open country.
      const bool churned = map.terrain == Terrain::Industrial;
      float mud = std::clamp((fbm2(x * 0.5f - 7.f, z * 0.5f + 2.f, 3) - (churned ? 0.47f : 0.6f)) * 3.f,
                             0.f, churned ? 0.85f : 0.75f);
      {
        const int tx = static_cast<int>(std::floor(x));
        const int tz = static_cast<int>(std::floor(z));
        for (int dz = -1; dz <= 1; ++dz) {
          for (int dx = -1; dx <= 1; ++dx) {
            const Point q{tx + dx, tz + dz};
            if (map.in_bounds(q) && map.at(q).kind == TileKind::Sandbags) {
              mud = std::max(mud, 0.55f);
            }
          }
        }
      }
      c = mix(c, bio.mud, mud);
      c = mix(c, road, r);
      if (const float hgt = vheight(x, z); hgt > 0.f) {
        const float rock = std::clamp(hgt * 0.45f + (fbm2(x * 0.7f, z * 0.7f, 3) - 0.5f), 0.f, 0.85f);
        c = mix(c, rgb(122, 116, 106), rock);
        const float snow = std::clamp((hgt - 4.2f) * 0.8f + (fbm2(x * 0.4f + 2.f, z * 0.4f, 3) - 0.5f) * 1.5f,
                                      0.f, 1.f);
        c = mix(c, rgb(228, 232, 238), snow);
      }
      if (is_water(map, x, z)) {
        c = map.terrain == Terrain::Arctic ? rgb(170, 190, 205) : rgb(52, 92, 104);
        // Shallows and a line of surf along the shore.
        if (map.terrain != Terrain::Arctic) {
          int land = 0;
          for (float o : {0.5f, 1.f, 1.5f}) {
            land += !is_water(map, x + o, z) ? 1 : 0;
            land += !is_water(map, x - o, z) ? 1 : 0;
            land += !is_water(map, x, z + o) ? 1 : 0;
            land += !is_water(map, x, z - o) ? 1 : 0;
          }
          if (land > 0) {
            c = mix(c, rgb(96, 150, 150), 0.6f);
          }
          if (!is_water(map, x + 0.5f, z) || !is_water(map, x - 0.5f, z) ||
              !is_water(map, x, z + 0.5f) || !is_water(map, x, z - 0.5f)) {
            c = mix(c, rgb(214, 228, 226), 0.55f);
          }
        }
      } else if (map.terrain == Terrain::Coast &&
                 (is_water(map, x + 0.5f, z) || is_water(map, x - 0.5f, z) ||
                  is_water(map, x + 1.f, z) || is_water(map, x - 1.f, z))) {
        c = c * 0.78f;  // wet sand
      }
      vcol[static_cast<std::size_t>(j * (nx + 1) + i)] = c;
      vroad[static_cast<std::size_t>(j * (nx + 1) + i)] = r;
    }
  }
  for (int j = 0; j < nz; ++j) {
    for (int i = 0; i < nx; ++i) {
      const float x0 = lo.x + static_cast<float>(i) * step;
      const float z0 = lo.z + static_cast<float>(j) * step;
      const auto id = [&](int a, int b) { return static_cast<std::size_t>((j + b) * (nx + 1) + i + a); };
      const float rr = (vroad[id(0, 0)] + vroad[id(1, 0)] + vroad[id(0, 1)] + vroad[id(1, 1)]) * 0.25f;
      const bool wet = is_water(map, x0 + step * 0.5f, z0 + step * 0.5f);
      const Mat mat = wet ? Mat::Water : rr > 0.5f ? Mat::Road : bio.ground_mat;
      const auto vtx = [&](float x, float z, Col col) {
        const float y = vheight(x, z);
        const V3 n = normalize(V3{vheight(x - 0.25f, z) - vheight(x + 0.25f, z), 0.5f,
                                  vheight(x, z - 0.25f) - vheight(x, z + 0.25f)});
        return Vtx{{x, y, z}, n, col};
      };
      const Vtx a = vtx(x0, z0, vcol[id(0, 0)]);
      const Vtx b = vtx(x0 + step, z0, vcol[id(1, 0)]);
      const Vtx c = vtx(x0 + step, z0 + step, vcol[id(1, 1)]);
      const Vtx d = vtx(x0, z0 + step, vcol[id(0, 1)]);
      ground.smooth(a, b, c, mat);
      ground.smooth(a, c, d, mat);
    }
  }

  // --- buildings -------------------------------------------------------------
  std::uint32_t bseed = static_cast<std::uint32_t>(seed);
  for (std::size_t i = 0; i < map.buildings.size(); ++i) {
    const auto& b = map.buildings[i];
    Mesh m;
    build_building(m, b.w, b.h, b.floors, b.style, bseed + static_cast<std::uint32_t>(i) * 31u);
    Xf xf;
    xf.pos = {static_cast<float>(b.x), 0.f, static_cast<float>(b.y)};
    props.append(m, xf);
  }
  // --- tile props --------------------------------------------------------------
  for (int y = 0; y < map.height; ++y) {
    for (int x = 0; x < map.width; ++x) {
      const Tile& t = map.at({x, y});
      if (t.kind == TileKind::Ground || t.kind == TileKind::Road ||
          t.kind == TileKind::Building || t.kind == TileKind::Water) {
        continue;
      }
      Mesh m;
      build_prop(m, t.kind, t.variant, connect_bits(map, {x, y}, t.kind), map.terrain);
      Xf xf;
      xf.pos = {static_cast<float>(x) + 0.5f, 0.f, static_cast<float>(y) + 0.5f};
      props.append(m, xf);
    }
  }
  // Painted lane marks on paved roads: a dashed centre line between two road
  // tiles and a worn edge line, in whichever direction the road runs.
  if (bio.asphalt) {
    Mesh marks;
    const Col paint = rgb(214, 210, 196);
    const auto road_at = [&](int x, int y) {
      return map.in_bounds({x, y}) && map.at({x, y}).kind == TileKind::Road;
    };
    for (int y = 0; y < map.height; ++y) {
      for (int x = 0; x < map.width; ++x) {
        if (!road_at(x, y)) {
          continue;
        }
        const float fx = static_cast<float>(x), fy = static_cast<float>(y);
        const bool along_z = road_at(x, y - 1) || road_at(x, y + 1);
        if (along_z) {
          if (road_at(x + 1, y) && !road_at(x - 1, y)) {
            marks.box({fx + 0.96f, 0.f, fy + 0.15f}, {fx + 1.04f, 0.012f, fy + 0.65f}, paint, Mat::Flat);
            marks.box({fx + 0.08f, 0.f, fy}, {fx + 0.13f, 0.01f, fy + 1.f}, paint * 0.9f, Mat::Flat);
          }
          if (road_at(x - 1, y) && !road_at(x + 1, y)) {
            marks.box({fx + 0.87f, 0.f, fy}, {fx + 0.92f, 0.01f, fy + 1.f}, paint * 0.9f, Mat::Flat);
          }
        } else if (road_at(x, y + 1) == false && road_at(x, y - 1) == false &&
                   (road_at(x - 1, y) || road_at(x + 1, y))) {
          marks.box({fx + 0.15f, 0.f, fy + 0.46f}, {fx + 0.65f, 0.012f, fy + 0.54f}, paint, Mat::Flat);
        }
      }
    }
    props.append(marks, Xf{});
  }
  for (const auto& d : map.decor) {
    Mesh m;
    build_decor(m, d.type, d.variant);
    Xf xf;
    xf.pos = {static_cast<float>(d.x4) / 4.f, 0.f, static_cast<float>(d.y4) / 4.f};
    const bool aligned = d.type == decor::rail || d.type == decor::fence;
    xf.yaw = aligned ? 0.f : static_cast<float>(d.variant) * 0.0246f;
    props.append(m, xf);
  }

  // --- outskirts: more compounds around the battle map ------------------------
  Rng rng{seed ^ 0x0075ULL};
  std::vector<std::uint8_t> used(static_cast<std::size_t>((map.width + 2 * B) * (map.height + 2 * B)), 0);
  auto cell = [&](int x, int z) -> std::uint8_t& {
    return used[static_cast<std::size_t>((z + B) * (map.width + 2 * B) + (x + B))];
  };
  auto outside = [&](int x, int z) {
    return x < -1 || z < -1 || x > map.width || z > map.height;
  };
  // Farmland: crop fields in the outskirts, rows of wheat, young crop or
  // ploughed furrows, so the region reads as worked land.
  if (map.terrain == Terrain::Plains) {
    const Col crops[] = {rgb(196, 168, 92), rgb(98, 126, 54), rgb(116, 88, 62), rgb(168, 150, 80)};
    for (int f = 0; f < 70; ++f) {
      const int fw = rng.range(4, 7);
      const int fd = rng.range(3, 6);
      const int fx = rng.range(-B, map.width + B - fw);
      const int fz = rng.range(-B, map.height + B - fd);
      bool ok = true;
      for (int zz = fz; zz < fz + fd && ok; ++zz) {
        for (int xx = fx; xx < fx + fw && ok; ++xx) {
          // Fields may also lie on open ground inside the map: crops are
          // low enough to walk through and do not change the rules.
          const bool open_ground = outside(xx, zz) || (map.in_bounds({xx, zz}) &&
                                                       map.at({xx, zz}).kind == TileKind::Ground);
          if (!open_ground || cell(xx, zz) != 0 ||
              roadness(map, static_cast<float>(xx) + 0.5f, static_cast<float>(zz) + 0.5f) > 0.f) {
            ok = false;
          }
        }
      }
      if (!ok) {
        continue;
      }
      for (int zz = fz; zz < fz + fd; ++zz) {
        for (int xx = fx; xx < fx + fw; ++xx) {
          cell(xx, zz) = 1;
        }
      }
      const Col crop = crops[rng.range(0, 3)];
      const bool rows_x = rng.roll(50);
      const float x0 = static_cast<float>(fx) + 0.1f, x1 = static_cast<float>(fx + fw) - 0.1f;
      const float z0 = static_cast<float>(fz) + 0.1f, z1 = static_cast<float>(fz + fd) - 0.1f;
      Mesh m;
      const float pitch = 0.3f;
      const float hgt = crop.r > 0.6f ? 0.16f : 0.06f;
      for (float t = (rows_x ? z0 : x0) + 0.1f; t < (rows_x ? z1 : x1); t += pitch) {
        const Col rc = mix(crop, crop * 0.85f, hash2(static_cast<int>(t * 10.f), f) * 0.6f);
        if (rows_x) {
          m.box({x0, 0.f, t - 0.08f}, {x1, hgt, t + 0.08f}, rc, Mat::Grass);
        } else {
          m.box({t - 0.08f, 0.f, z0}, {t + 0.08f, hgt, z1}, rc, Mat::Grass);
        }
      }
      props.append(m, Xf{});
    }
  }
  const bool urban = bio.outskirts_build_pct >= 100;
  const int attempts = bio.outskirts_attempts;
  for (int i = 0; i < attempts; ++i) {
    const int w = rng.range(2, 4);
    const int d = rng.range(2, 4);
    const int x = rng.range(-B, map.width + B - w);
    const int z = rng.range(-B, map.height + B - d);
    bool ok = true;
    for (int zz = z - 1; zz <= z + d && ok; ++zz) {
      for (int xx = x - 1; xx <= x + w && ok; ++xx) {
        if (xx < -B || zz < -B || xx >= map.width + B || zz >= map.height + B) {
          continue;
        }
        if (!outside(xx, zz) || cell(xx, zz) != 0 ||
            roadness(map, static_cast<float>(xx) + 0.5f, static_cast<float>(zz) + 0.5f) > 0.f ||
            is_water(map, static_cast<float>(xx) + 0.5f, static_cast<float>(zz) + 0.5f)) {
          ok = false;
        }
      }
    }
    if (!ok) {
      continue;
    }
    for (int zz = z; zz < z + d; ++zz) {
      for (int xx = x; xx < x + w; ++xx) {
        cell(xx, zz) = 1;
      }
    }
    if (urban || rng.roll(bio.outskirts_build_pct)) {
      Mesh m;
      build_building(m, w, d, rng.roll(25) ? 2 : 1,
                     static_cast<std::uint8_t>(rng.range(bio.style_lo, bio.style_hi)),
                     static_cast<std::uint32_t>(rng.next()));
      Xf xf;
      const float cx = static_cast<float>(x) + static_cast<float>(w) * 0.5f;
      const float cz = static_cast<float>(z) + static_cast<float>(d) * 0.5f;
      if (vheight(cx, cz) > 0.6f) {
        continue;  // no houses on the valley sides
      }
      xf.pos = {static_cast<float>(x), vheight(cx, cz), static_cast<float>(z)};
      props.append(m, xf);
    }
  }
  // Scatter scrub and palms in the outskirts.
  for (int i = 0; i < bio.veg_count; ++i) {
    const float x = lo.x + rng.unit() * (hi.x - lo.x);
    const float z = lo.z + rng.unit() * (hi.z - lo.z);
    if (is_water(map, x, z) && map.terrain != Terrain::Arctic) {
      continue;
    }
    const int ix = static_cast<int>(std::floor(x));
    const int iz = static_cast<int>(std::floor(z));
    if (!outside(ix, iz) || cell(std::clamp(ix, -B, map.width + B - 1), std::clamp(iz, -B, map.height + B - 1)) != 0) {
      continue;
    }
    Mesh m;
    const int pick = rng.range(0, 9);
    const std::uint8_t type = pick < 5 ? bio.veg[0] : pick < 8 ? bio.veg[1] : bio.veg[2];
    build_decor(m, type, static_cast<std::uint8_t>(rng.range(0, 255)));
    Xf xf;
    xf.pos = {x, vheight(x, z) - 0.05f, z};
    props.append(m, xf);
  }

  // --- lighting -----------------------------------------------------------------
  light = Light{};
  // Late-morning sun about 40 degrees up (was about 50): longer shadows
  // that show the shape of walls and houses (fix log item 22).
  light.to_sun = normalize(V3{-0.60f, 0.60f, -0.28f});
  light.sun = light.sun * bio.sun;
  light.sky = light.sky * bio.sky_tint;
  std::vector<const Mesh*> casters{&props};
  shadow.build(casters, light, lo, hi, 3072);

  // Height field for ambient occlusion (4 texels per unit).
  const float tpu = 4.f;
  const int aw = static_cast<int>((hi.x - lo.x) * tpu);
  const int ah = static_cast<int>((hi.z - lo.z) * tpu);
  std::vector<float> heights(static_cast<std::size_t>(aw * ah), 0.f);
  for (int j = 0; j < ah; ++j) {
    for (int i = 0; i < aw; ++i) {
      const float x = lo.x + (static_cast<float>(i) + 0.5f) / tpu;
      const float z = lo.z + (static_cast<float>(j) + 0.5f) / tpu;
      const int tx = static_cast<int>(std::floor(x));
      const int tz = static_cast<int>(std::floor(z));
      float hgt = 0.f;
      if (map.in_bounds({tx, tz})) {
        const Tile& t = map.at({tx, tz});
        int floors = 1;
        if (t.building >= 0) {
          floors = map.buildings[static_cast<std::size_t>(t.building)].floors;
        }
        hgt = tile_height(t.kind, floors);
        // Thin props only occupy the middle of the tile.
        const float fx = x - static_cast<float>(tx);
        const float fz = z - static_cast<float>(tz);
        if (t.kind != TileKind::Building && t.kind != TileKind::Container &&
            (std::fabs(fx - 0.5f) > 0.3f && std::fabs(fz - 0.5f) > 0.3f)) {
          hgt *= 0.5f;
        }
      } else if (tx >= -B && tz >= -B && tx < map.width + B && tz < map.height + B &&
                 cell(tx, tz) != 0) {
        hgt = urban ? 1.5f : 0.f;
      }
      heights[static_cast<std::size_t>(j * aw + i)] = hgt;
    }
  }
  ao.build(heights, aw, ah, tpu, lo);
}

// --- renderer ----------------------------------------------------------------

void BattleRenderer::set_map(const BattleMap& map, std::uint64_t seed) {
  seed_ = seed;
  scene_.build(map, seed);
  cache_valid_ = false;
  ++static_version_;
}

void BattleRenderer::rebuild(const BattleMap& map) {
  scene_.build(map, seed_);
  cache_valid_ = false;
  ++static_version_;
}

void append_gpu_vertices(const Mesh& mesh, std::vector<GpuVertex>& out) {
  out.reserve(out.size() + mesh.tris.size() * 3);
  for (const Tri& t : mesh.tris) {
    V3 g = cross(t.v[1].p - t.v[0].p, t.v[2].p - t.v[0].p);
    const float len = length(g);
    g = len > 1e-12f ? g * (1.f / len) : V3{0, 1, 0};
    for (const Vtx& v : t.v) {
      GpuVertex o{};
      o.pos[0] = v.p.x;
      o.pos[1] = v.p.y;
      o.pos[2] = v.p.z;
      o.normal[0] = v.n.x;
      o.normal[1] = v.n.y;
      o.normal[2] = v.n.z;
      o.color[0] = v.c.r;
      o.color[1] = v.c.g;
      o.color[2] = v.c.b;
      o.origin[0] = t.origin.x;
      o.origin[1] = t.origin.y;
      o.origin[2] = t.origin.z;
      o.face[0] = g.x;
      o.face[1] = g.y;
      o.face[2] = g.z;
      o.material = static_cast<std::uint32_t>(t.mat);
      o.flags = t.two_sided ? k_gpu_two_sided : 0u;
      out.push_back(o);
    }
  }
}

void BattleRenderer::set_gpu_record(bool on) {
  gpu_record_ = on;
  cache_valid_ = false;
}

const GpuStaticScene& BattleRenderer::gpu_static() {
  if (gpu_static_.version == static_version_) {
    return gpu_static_;
  }
  GpuStaticScene& g = gpu_static_;
  g.version = static_version_;
  g.vertices.clear();
  append_gpu_vertices(scene_.ground, g.vertices);
  g.caster_first = static_cast<std::uint32_t>(g.vertices.size());
  append_gpu_vertices(scene_.props, g.vertices);
  const auto put3 = [](float* d, float a, float b, float c) {
    d[0] = a;
    d[1] = b;
    d[2] = c;
  };
  put3(g.lo, scene_.lo.x, scene_.lo.y, scene_.lo.z);
  put3(g.hi, scene_.hi.x, scene_.hi.y, scene_.hi.z);
  g.ao_width = scene_.ao.width();
  g.ao_height = scene_.ao.height();
  g.ao_texels_per_unit = scene_.ao.texels_per_unit();
  const V3 ao_o = scene_.ao.origin();
  put3(g.ao_origin, ao_o.x, ao_o.y, ao_o.z);
  g.ao = scene_.ao.values();
  const Light& L = scene_.light;
  put3(g.light.to_sun, L.to_sun.x, L.to_sun.y, L.to_sun.z);
  put3(g.light.sun, L.sun.r, L.sun.g, L.sun.b);
  put3(g.light.sky, L.sky.r, L.sky.g, L.sky.b);
  put3(g.light.bounce, L.bounce.r, L.bounce.g, L.bounce.b);
  const Col bg = rgb(150, 128, 96);  // same as the CPU cache clear
  put3(g.background, bg.r, bg.g, bg.b);
  return g;
}

void BattleRenderer::record(const Mesh& mesh, GpuDraw draw) {
  if (mesh.tris.empty()) {
    return;
  }
  draw.first = static_cast<std::uint32_t>(gpu_frame_.vertices.size());
  append_gpu_vertices(mesh, gpu_frame_.vertices);
  draw.count = static_cast<std::uint32_t>(gpu_frame_.vertices.size()) - draw.first;
  gpu_frame_.draws.push_back(draw);
}

void BattleRenderer::render_static(int w, int h) {
  const auto t0 = std::chrono::steady_clock::now();
  margin_ = std::max(256, std::min(w, h) / 2);
  cache_cam_ = camera;
  cache_cam_.width = w + 2 * margin_;
  cache_cam_.height = h + 2 * margin_;
  cache_cam_.off_x = 0.f;
  cache_cam_.off_y = 0.f;
  cache_.resize(cache_cam_.width, cache_cam_.height);
  cache_.clear(rgb(150, 128, 96));
  ShadeContext ctx{&scene_.light, &scene_.shadow, &scene_.ao};
  std::vector<const Mesh*> meshes{&scene_.ground, &scene_.props};
  render(cache_, cache_cam_, meshes, ctx);
  cache_valid_ = true;
  static_ms_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

void BattleRenderer::begin_frame(int w, int h) {
  if (gpu_record_) {
    // No cache: the GPU draws the whole view each frame from the camera.
    frame_cam_ = camera;
    frame_cam_.width = w;
    frame_cam_.height = h;
    frame_cam_.off_x = 0.f;
    frame_cam_.off_y = 0.f;
    gpu_frame_.static_version = static_version_;
    gpu_frame_.view.yaw = camera.yaw;
    gpu_frame_.view.pitch = camera.pitch;
    gpu_frame_.view.zoom = camera.zoom;
    gpu_frame_.view.target[0] = camera.target.x;
    gpu_frame_.view.target[1] = camera.target.y;
    gpu_frame_.view.target[2] = camera.target.z;
    gpu_frame_.view.width = w;
    gpu_frame_.view.height = h;
    gpu_frame_.vertices.clear();
    gpu_frame_.draws.clear();
    return;
  }
  const bool same_view = cache_valid_ && cache_cam_.zoom == camera.zoom &&
                         cache_cam_.yaw == camera.yaw && cache_cam_.pitch == camera.pitch &&
                         cache_cam_.width == w + 2 * margin_ &&
                         cache_cam_.height == h + 2 * margin_;
  float dx = 0.f;
  float dy = 0.f;
  if (same_view) {
    const V3 p = cache_cam_.project(camera.target);
    dx = p.x - static_cast<float>(cache_cam_.width) * 0.5f;
    dy = p.y - static_cast<float>(cache_cam_.height) * 0.5f;
  }
  if (!same_view || std::fabs(dx) > static_cast<float>(margin_) - 1.f ||
      std::fabs(dy) > static_cast<float>(margin_) - 1.f) {
    render_static(w, h);
    dx = 0.f;
    dy = 0.f;
  }
  const int ox = margin_ + static_cast<int>(std::lround(dx));
  const int oy = margin_ + static_cast<int>(std::lround(dy));
  frame_cam_ = cache_cam_;
  frame_cam_.width = w;
  frame_cam_.height = h;
  frame_cam_.off_x = static_cast<float>(cache_cam_.width) * 0.5f - static_cast<float>(ox) -
                     static_cast<float>(w) * 0.5f;
  frame_cam_.off_y = static_cast<float>(cache_cam_.height) * 0.5f - static_cast<float>(oy) -
                     static_cast<float>(h) * 0.5f;
  if (frame_.width() != w || frame_.height() != h) {
    frame_.resize(w, h);
  }
  for (int y = 0; y < h; ++y) {
    const std::size_t src = static_cast<std::size_t>((y + oy) * cache_.width() + ox);
    const std::size_t dst = static_cast<std::size_t>(y * w);
    std::memcpy(&frame_.color[dst], &cache_.color[src], sizeof(Col) * static_cast<std::size_t>(w));
    std::memcpy(&frame_.depth[dst], &cache_.depth[src], sizeof(float) * static_cast<std::size_t>(w));
  }
}

void BattleRenderer::draw_lit(const Mesh& mesh) {
  if (gpu_record_) {
    record(mesh, GpuDraw{GpuPass::Lit});
    return;
  }
  ShadeContext ctx{&scene_.light, &scene_.shadow, &scene_.ao};
  std::vector<const Mesh*> meshes{&mesh};
  render(frame_, frame_cam_, meshes, ctx);
}

void BattleRenderer::draw_lit_outlined(const Mesh& mesh, float lift, float outline) {
  if (gpu_record_) {
    GpuDraw d{GpuPass::LitOutlined};
    d.lift = lift;
    d.outline = outline;
    record(mesh, d);
    return;
  }
  const int w = frame_.width();
  const int h = frame_.height();
  outline_depth_ = frame_.depth;
  draw_lit(mesh);
  const std::size_t n = frame_.depth.size();
  outline_mask_.assign(n, 0);
  for (std::size_t i = 0; i < n; ++i) {
    if (frame_.depth[i] < outline_depth_[i]) {
      outline_mask_[i] = 1;
      frame_.color[i] = frame_.color[i] * lift;
    }
  }
  const Col ink = rgb(14, 18, 16);
  for (int y = 1; y < h - 1; ++y) {
    for (int x = 1; x < w - 1; ++x) {
      const std::size_t i = static_cast<std::size_t>(y * w + x);
      if (outline_mask_[i] != 0) {
        continue;
      }
      const int nb = outline_mask_[i - 1] + outline_mask_[i + 1] +
                     outline_mask_[i - static_cast<std::size_t>(w)] +
                     outline_mask_[i + static_cast<std::size_t>(w)];
      if (nb > 0) {
        frame_.color[i] = mix(frame_.color[i], ink, outline * std::min(1.f, 0.5f + 0.25f * static_cast<float>(nb)));
      }
    }
  }
}

void BattleRenderer::draw_shadow(const Mesh& mesh, float strength) {
  if (gpu_record_) {
    GpuDraw d{GpuPass::GroundShadow};
    d.alpha = strength;
    record(mesh, d);
    return;
  }
  planar_shadow(frame_, frame_cam_, mesh, scene_.light, strength);
}

void BattleRenderer::draw_overlay(const Mesh& mesh, float alpha, bool additive, float bias) {
  if (gpu_record_) {
    GpuDraw d{additive ? GpuPass::OverlayAdditive : GpuPass::Overlay};
    d.alpha = alpha;
    d.depth_bias = bias;
    record(mesh, d);
    return;
  }
  overlay(frame_, frame_cam_, mesh, alpha, additive, bias);
}

void BattleRenderer::resolve(gsg::draw::Image& out) {
  if (gpu_record_) {
    // Transparent: the HUD drawn next is composited over the GPU's view.
    std::fill(out.bytes().begin(), out.bytes().end(), std::uint8_t{0});
    return;
  }
  gfx::resolve(frame_, out, 0, 0, true);
}

}  // namespace gsg::tactical::gfx
