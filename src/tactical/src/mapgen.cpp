#include "gsg/tactical/battle.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <vector>

namespace gsg::tactical {

std::uint64_t Rng::next() noexcept {
  std::uint64_t z = (state_ += 0x9E3779B97F4A7C15ULL);
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
  return z ^ (z >> 31);
}

int Rng::range(int lo, int hi) noexcept {
  if (hi <= lo) {
    return lo;
  }
  const auto span = static_cast<std::uint64_t>(hi - lo + 1);
  return lo + static_cast<int>(next() % span);
}

float Rng::unit() noexcept {
  return static_cast<float>(next() >> 40) / static_cast<float>(1ULL << 24);
}

bool Rng::roll(int percent) noexcept { return range(0, 99) < percent; }

bool tile_walkable(TileKind kind) noexcept {
  switch (kind) {
    case TileKind::Ground:
    case TileKind::Road:
    case TileKind::Rubble:
      return true;
    default:
      return false;
  }
}

bool tile_blocks_sight(TileKind kind) noexcept {
  switch (kind) {
    case TileKind::Building:
    case TileKind::Wall:
    case TileKind::Container:
    case TileKind::Rock:
      return true;
    default:
      return false;
  }
}

Cover tile_cover(TileKind kind) noexcept {
  switch (kind) {
    case TileKind::Building:
    case TileKind::Wall:
    case TileKind::Container:
    case TileKind::Rock:
      return Cover::Full;
    case TileKind::LowWall:
    case TileKind::Sandbags:
    case TileKind::Crate:
    case TileKind::Barrels:
    case TileKind::Barrier:
    case TileKind::Wreck:
    case TileKind::Tree:
      return Cover::Half;
    default:
      return Cover::None;
  }
}

bool tile_destructible(TileKind kind) noexcept {
  return kind == TileKind::Sandbags || kind == TileKind::Crate ||
         kind == TileKind::Barrels || kind == TileKind::LowWall ||
         kind == TileKind::Tree;
}

namespace {

// Decor types (BattleMap::Decor::type).
constexpr std::uint8_t k_decor_palm = 0;
constexpr std::uint8_t k_decor_scrub = 1;
constexpr std::uint8_t k_decor_debris = 2;
constexpr std::uint8_t k_decor_tire_tracks = 3;
constexpr std::uint8_t k_decor_pine = 4;
constexpr std::uint8_t k_decor_boulder = 5;
constexpr std::uint8_t k_decor_pebbles = 6;
constexpr std::uint8_t k_decor_dry_grass = 7;
constexpr std::uint8_t k_decor_broadleaf = 8;
constexpr std::uint8_t k_decor_rail = 9;    // even variant: along x, odd: along z
constexpr std::uint8_t k_decor_fence = 10;  // even variant: along x, odd: along z
constexpr std::uint8_t k_decor_jungle_tree = 11;
constexpr std::uint8_t k_decor_snow_pine = 12;
constexpr std::uint8_t k_decor_green_grass = 13;
constexpr std::uint8_t k_decor_bush = 14;
constexpr std::uint8_t k_decor_pole = 15;
constexpr std::uint8_t k_decor_reeds = 16;
constexpr std::uint8_t k_decor_fern = 17;
constexpr std::uint8_t k_decor_birch = 18;

// Tile variant flags read by the renderer.
constexpr std::uint8_t k_variant_boxcar = 0x80;    // Container: railway boxcar
constexpr std::uint8_t k_variant_concrete = 0x40;  // Wall: precast concrete panel

std::uint8_t building_style(Terrain t, Rng& rng) {
  switch (t) {
    case Terrain::Forest: return static_cast<std::uint8_t>(rng.roll(50) ? 5 : 6);
    case Terrain::Plains: return 5;
    case Terrain::Mountain: return 8;
    case Terrain::Industrial: return static_cast<std::uint8_t>(rng.roll(75) ? 4 : 9);
    case Terrain::Jungle: return 7;
    case Terrain::Arctic: return 12;
    case Terrain::Coast: return 10;
    default: return static_cast<std::uint8_t>(rng.range(0, 3));
  }
}

struct Gen {
  BattleMap& m;
  Rng rng;

  bool free(int x, int y) const {
    return m.in_bounds({x, y}) && m.at({x, y}).kind == TileKind::Ground;
  }
  bool free_or_road(int x, int y) const {
    if (!m.in_bounds({x, y})) {
      return false;
    }
    const auto k = m.at({x, y}).kind;
    return k == TileKind::Ground || k == TileKind::Road;
  }
  void set(int x, int y, TileKind k) {
    if (m.in_bounds({x, y})) {
      auto& t = m.at({x, y});
      t.kind = k;
      t.variant = static_cast<std::uint8_t>(rng.range(0, 255));
    }
  }
  bool area_free(int x, int y, int w, int h, int margin) const {
    for (int yy = y - margin; yy < y + h + margin; ++yy) {
      for (int xx = x - margin; xx < x + w + margin; ++xx) {
        if (!m.in_bounds({xx, yy})) {
          return false;
        }
        if (m.at({xx, yy}).kind != TileKind::Ground) {
          return false;
        }
      }
    }
    return true;
  }
  void building(int x, int y, int w, int h, int floors) {
    const auto index = static_cast<std::int16_t>(m.buildings.size());
    BuildingInfo b;
    b.x = x;
    b.y = y;
    b.w = w;
    b.h = h;
    b.floors = floors;
    b.style = building_style(m.terrain, rng);
    m.buildings.push_back(b);
    for (int yy = y; yy < y + h; ++yy) {
      for (int xx = x; xx < x + w; ++xx) {
        set(xx, yy, TileKind::Building);
        m.at({xx, yy}).height = static_cast<std::uint8_t>(floors);
        m.at({xx, yy}).building = index;
      }
    }
  }
  void line(int x0, int y0, int x1, int y1, TileKind k, int gap_chance) {
    const int dx = (x1 > x0) - (x1 < x0);
    const int dy = (y1 > y0) - (y1 < y0);
    int x = x0;
    int y = y0;
    for (;;) {
      if (free(x, y) && !rng.roll(gap_chance)) {
        set(x, y, k);
      }
      if (x == x1 && y == y1) {
        break;
      }
      x += dx;
      y += dy;
    }
  }
  void decor(float x, float y, std::uint8_t type) {
    BattleMap::Decor d;
    d.x4 = static_cast<int>(std::lround(x * 4.f));
    d.y4 = static_cast<int>(std::lround(y * 4.f));
    d.type = type;
    d.variant = static_cast<std::uint8_t>(rng.range(0, 255));
    m.decor.push_back(d);
  }
  // Decor with a fixed orientation (rails, fences): along x or along z.
  void decor_aligned(float x, float y, std::uint8_t type, bool along_z) {
    decor(x, y, type);
    auto& v = m.decor.back().variant;
    v = static_cast<std::uint8_t>((v & 0xFEu) | (along_z ? 1u : 0u));
  }
  // Keep deployment zones (south-west and north-east corners) open.
  bool in_deploy(int x, int y) const {
    const int w = m.width;
    const int h = m.height;
    if (x >= 4 && x < 12 && y > h - 11 && y < h - 3 && ((x + y) % 3 != 0)) {
      return true;
    }
    if (x > w - 6 && y < 5) {
      return true;
    }
    return false;
  }
};

void scatter_cover(Gen& g, int count, const TileKind* kinds, int kind_count) {
  int placed = 0;
  int tries = 0;
  while (placed < count && tries < count * 40) {
    ++tries;
    const int x = g.rng.range(1, g.m.width - 2);
    const int y = g.rng.range(1, g.m.height - 2);
    if (!g.free(x, y) || g.in_deploy(x, y)) {
      continue;
    }
    const TileKind k = kinds[g.rng.range(0, kind_count - 1)];
    const bool horizontal = g.rng.roll(50);
    const int len = (k == TileKind::Sandbags || k == TileKind::LowWall ||
                     k == TileKind::Barrier)
                        ? g.rng.range(2, 4)
                        : 1;
    for (int i = 0; i < len; ++i) {
      const int xx = horizontal ? x + i : x;
      const int yy = horizontal ? y : y + i;
      if (g.free(xx, yy) && !g.in_deploy(xx, yy)) {
        g.set(xx, yy, k);
      }
    }
    ++placed;
  }
}

// Sandbag emplacement: an L or U of sandbags with a gap behind.
void emplacement(Gen& g, int cx, int cy, bool facing_south_west) {
  const int s = facing_south_west ? 1 : -1;
  for (int i = -1; i <= 1; ++i) {
    if (g.free(cx + i, cy + s)) {
      g.set(cx + i, cy + s, TileKind::Sandbags);
    }
  }
  if (g.free(cx - s, cy)) {
    g.set(cx - s, cy, TileKind::Sandbags);
  }
}

void gen_urban(Gen& g) {
  BattleMap& m = g.m;
  // Two dirt roads: one running north-south, one east-west, slightly offset.
  const int road_x = m.width / 2 + g.rng.range(-3, 3);
  const int road_y = m.height / 2 + g.rng.range(-3, 3);
  for (int y = 0; y < m.height; ++y) {
    for (int dx = 0; dx < 2; ++dx) {
      g.set(road_x + dx, y, TileKind::Road);
    }
  }
  for (int x = 0; x < m.width; ++x) {
    for (int dy = 0; dy < 2; ++dy) {
      g.set(x, road_y + dy, TileKind::Road);
    }
  }
  // Mud-brick compounds (fix log item 24, after the Gao reference): each
  // block between the roads is a walled yard with houses built against its
  // walls, a gate onto the road and a breach or two from the fighting. The
  // attacker's corner stays open ground with ruins.
  struct Block {
    int x0, y0, x1, y1;  // inclusive tile bounds between road and map edge
  };
  const Block blocks[] = {{1, 1, road_x - 2, road_y - 2},
                          {road_x + 3, 1, m.width - 2, road_y - 2},
                          {1, road_y + 3, road_x - 2, m.height - 2},
                          {road_x + 3, road_y + 3, m.width - 2, m.height - 2}};
  // Deployment corners, as boxes (in_deploy is a checkerboard inside them).
  const auto deploy_box = [&](int x, int y) {
    return (x >= 3 && x <= 12 && y >= m.height - 12 && y <= m.height - 3) ||
           (x >= m.width - 7 && y <= 5);
  };
  const auto put = [&](int x, int y, TileKind k) {
    if (g.free(x, y) && !deploy_box(x, y)) {
      g.set(x, y, k);
    }
  };
  for (int bi = 0; bi < 4; ++bi) {
    const Block& bl = blocks[bi];
    const int bw = bl.x1 - bl.x0 + 1;
    const int bh = bl.y1 - bl.y0 + 1;
    if (bw < 5 || bh < 5) {
      continue;
    }
    // Two yards side by side when the block is wide enough, else one.
    const bool split_x = bw >= 11 && bw >= bh;
    const bool split_y = !split_x && bh >= 11;
    const int yards = split_x || split_y ? 2 : 1;
    for (int yi = 0; yi < yards; ++yi) {
      int x0 = bl.x0, y0 = bl.y0, x1 = bl.x1, y1 = bl.y1;
      if (split_x) {
        const int mid = bl.x0 + bw / 2;
        x0 = yi == 0 ? bl.x0 : mid + 1;
        x1 = yi == 0 ? mid - 1 : bl.x1;
      } else if (split_y) {
        const int mid = bl.y0 + bh / 2;
        y0 = yi == 0 ? bl.y0 : mid + 1;
        y1 = yi == 0 ? mid - 1 : bl.y1;
      }
      // Deployment tiles stay open: walls there come out broken (put skips
      // them) and no house stands on one.
      // Houses first, against the inside of the wall line.
      const int houses = (x1 - x0 >= 6 && y1 - y0 >= 6) ? g.rng.range(2, 3) : 1;
      for (int h = 0, tries = 0; h < houses && tries < 80; ++tries) {
        const int w = g.rng.range(2, std::min(4, x1 - x0 - 1));
        const int d = g.rng.range(2, std::min(4, y1 - y0 - 1));
        const int corner = g.rng.range(0, 3);
        const int x = (corner & 1) ? x1 - w : x0 + 1;
        const int y = (corner & 2) ? y1 - d : y0 + 1;
        bool clear = g.area_free(x, y, w, d, 0);
        for (int yy = y - 1; clear && yy <= y + d; ++yy) {
          for (int xx = x - 1; xx <= x + w; ++xx) {
            clear = clear && !g.in_deploy(xx, yy);
          }
        }
        if (!clear) {
          continue;
        }
        g.building(x, y, w, d, g.rng.roll(35) ? 2 : 1);
        ++h;
      }
      // The yard wall, mud brick, with a gate facing the nearer road and
      // a breach or two.
      const int gate_side = (x1 < road_x) ? 1 : 3;  // east or west side
      const int gate_y = g.rng.range(y0 + 1, y1 - 1);
      for (int x = x0; x <= x1; ++x) {
        put(x, y0, TileKind::Wall);
        put(x, y1, TileKind::Wall);
      }
      for (int y = y0 + 1; y < y1; ++y) {
        const bool gate_e = gate_side == 1 && y == gate_y;
        const bool gate_w = gate_side == 3 && y == gate_y;
        if (!gate_w) put(x0, y, TileKind::Wall);
        if (!gate_e) put(x1, y, TileKind::Wall);
      }
      // A gate onto the other road too, so yards never trap a squad.
      const int gate_x = g.rng.range(x0 + 1, x1 - 1);
      const int gy = (y1 < road_y) ? y1 : y0;
      if (m.at({gate_x, gy}).kind == TileKind::Wall) {
        g.set(gate_x, gy, TileKind::Ground);
      }
      for (int k = 0, n = g.rng.range(1, 2); k < n; ++k) {
        const bool horiz = g.rng.roll(50);
        const int bx = horiz ? g.rng.range(x0 + 1, x1 - 1) : (g.rng.roll(50) ? x0 : x1);
        const int by = horiz ? (g.rng.roll(50) ? y0 : y1) : g.rng.range(y0 + 1, y1 - 1);
        if (m.in_bounds({bx, by}) && m.at({bx, by}).kind == TileKind::Wall) {
          g.set(bx, by, TileKind::Rubble);
        }
      }
      // Yard clutter: a low wall stub and a crate or barrels.
      const int cx = g.rng.range(x0 + 1, x1 - 1);
      const int cy = g.rng.range(y0 + 1, y1 - 1);
      put(cx, cy, g.rng.roll(50) ? TileKind::Crate : TileKind::Barrels);
    }
  }
  // A wall tile standing alone reads as a post, not a wall: knock it down.
  for (int y = 0; y < m.height; ++y) {
    for (int x = 0; x < m.width; ++x) {
      if (m.at({x, y}).kind != TileKind::Wall) {
        continue;
      }
      int joined = 0;
      const Point nb[] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
      for (const Point q : nb) {
        if (m.in_bounds(q) && (m.at(q).kind == TileKind::Wall || m.at(q).kind == TileKind::Building)) {
          ++joined;
        }
      }
      if (joined == 0) {
        m.at({x, y}).kind = TileKind::Rubble;
      }
    }
  }
  // Forward positions: the attacker's sandbag line and the defenders' nests.
  g.line(4, m.height - 12, 8, m.height - 12, TileKind::Sandbags, 15);
  g.line(10, m.height - 9, 10, m.height - 6, TileKind::LowWall, 10);
  emplacement(g, m.width - 7, 7, true);
  emplacement(g, m.width - 4, 10, true);
  // Ruined low walls across the middle of the sector.
  for (int i = 0; i < 3; ++i) {
    const int x = g.rng.range(4, m.width - 8);
    const int y = g.rng.range(4, m.height - 8);
    const int len = g.rng.range(2, 4);
    const TileKind k = TileKind::LowWall;
    if (g.rng.roll(50)) {
      g.line(x, y, x + len, y, k, 20);
    } else {
      g.line(x, y, x, y + len, k, 20);
    }
  }
  // Fighting positions near the middle: sandbag emplacements.
  for (int i = 0; i < 4; ++i) {
    const int cx = g.rng.range(5, m.width - 6);
    const int cy = g.rng.range(5, m.height - 6);
    if (g.free(cx, cy) && !g.in_deploy(cx, cy)) {
      emplacement(g, cx, cy, i % 2 == 0);
    }
  }
  const TileKind props[] = {TileKind::Crate, TileKind::Barrels,
                            TileKind::Sandbags, TileKind::LowWall,
                            TileKind::Barrier, TileKind::Wreck};
  scatter_cover(g, 14, props, 6);
  // One shipping container.
  for (int tries = 0, placed = 0; tries < 60 && placed < 1; ++tries) {
    const int x = g.rng.range(1, m.width - 6);
    const int y = g.rng.range(3, m.height - 4);
    if (g.area_free(x, y, 3, 1, 0) && !g.in_deploy(x, y) &&
        !g.in_deploy(x + 2, y)) {
      for (int k = 0; k < 3; ++k) {
        g.set(x + k, y, TileKind::Container);
        m.at({x + k, y}).variant = static_cast<std::uint8_t>(placed * 3 + k);
      }
      ++placed;
    }
  }
  // Palms and scrub.
  for (int i = 0; i < 14; ++i) {
    const int x = g.rng.range(0, m.width - 1);
    const int y = g.rng.range(0, m.height - 1);
    if (g.free(x, y) && !g.in_deploy(x, y) && g.rng.roll(40)) {
      g.set(x, y, TileKind::Tree);
    }
  }
  for (int i = 0; i < 90; ++i) {
    const float x = g.rng.unit() * static_cast<float>(m.width);
    const float y = g.rng.unit() * static_cast<float>(m.height);
    const int tx = static_cast<int>(x);
    const int ty = static_cast<int>(y);
    if (!g.free_or_road(tx, ty)) {
      continue;
    }
    g.decor(x, y, i % 3 == 0 ? k_decor_debris : k_decor_scrub);
  }
  // Small stones and dry grass tufts everywhere for ground texture.
  for (int i = 0; i < 260; ++i) {
    const float x = g.rng.unit() * static_cast<float>(m.width);
    const float y = g.rng.unit() * static_cast<float>(m.height);
    if (g.free_or_road(static_cast<int>(x), static_cast<int>(y))) {
      g.decor(x, y, i % 3 == 0 ? 7 : 6);
    }
  }
  for (int i = 0; i < 10; ++i) {
    g.decor(static_cast<float>(road_x) + 1.f + g.rng.unit() * 0.6f - 0.3f,
            g.rng.unit() * static_cast<float>(m.height), k_decor_tire_tracks);
  }
}

void gen_open(Gen& g, Terrain terrain) {
  BattleMap& m = g.m;
  // A track across the map.
  int x = g.rng.range(4, m.width - 5);
  for (int y = 0; y < m.height; ++y) {
    g.set(x, y, TileKind::Road);
    if (g.rng.roll(25)) {
      x = std::clamp(x + g.rng.range(-1, 1), 1, m.width - 2);
      g.set(x, y, TileKind::Road);
    }
  }
  // A few farm buildings / huts.
  const int huts = terrain == Terrain::Plains ? 5 : 3;
  for (int i = 0, tries = 0; i < huts && tries < 200; ++tries) {
    const int w = g.rng.range(2, 3);
    const int h = g.rng.range(2, 3);
    const int bx = g.rng.range(1, m.width - w - 1);
    const int by = g.rng.range(1, m.height - h - 1);
    if (g.area_free(bx, by, w, h, 1) && !g.in_deploy(bx, by)) {
      g.building(bx, by, w, h, 1);
      ++i;
    }
  }
  if (terrain == Terrain::Forest || terrain == Terrain::Jungle || terrain == Terrain::Arctic) {
    // Trees grow in stands with open clearings between them, and the
    // ground around the player's deployment stays clear so the squad and
    // its move grid are not hidden under canopy.
    const int stands = terrain == Terrain::Jungle ? 13 : terrain == Terrain::Arctic ? 9 : 13;
    const auto clearing = [&](int x, int y) {
      return x >= 3 && x <= 13 && y >= m.height - 11;
    };
    for (int i = 0; i < stands; ++i) {
      const int cx = g.rng.range(0, m.width - 1);
      const int cy = g.rng.range(0, m.height - 1);
      const int r = g.rng.range(2, 3);
      for (int yy = cy - r; yy <= cy + r; ++yy) {
        for (int xx = cx - r; xx <= cx + r; ++xx) {
          const int d2 = (xx - cx) * (xx - cx) + (yy - cy) * (yy - cy);
          if (d2 > r * r + 1 || !g.free(xx, yy) || g.in_deploy(xx, yy) || clearing(xx, yy)) {
            continue;
          }
          if (g.rng.roll(d2 <= 2 ? 80 : 50)) {
            g.set(xx, yy, TileKind::Tree);
          }
        }
      }
    }
    // A few lone trees in the open.
    for (int i = 0; i < 12; ++i) {
      const int tx = g.rng.range(0, m.width - 1);
      const int ty = g.rng.range(0, m.height - 1);
      if (g.free(tx, ty) && !g.in_deploy(tx, ty) && !clearing(tx, ty)) {
        g.set(tx, ty, TileKind::Tree);
      }
    }
  } else if (terrain == Terrain::Mountain) {
    // Rock outcrops: a solid core of two or three tiles with scree spilling
    // around it, and pines in the sheltered ground between them.
    for (int i = 0; i < 11; ++i) {
      const int cx = g.rng.range(2, m.width - 3);
      const int cy = g.rng.range(2, m.height - 3);
      const bool along_x = g.rng.roll(50);
      const int len = g.rng.range(2, 3);
      for (int k = 0; k < len; ++k) {
        const int xx = cx + (along_x ? k : 0);
        const int yy = cy + (along_x ? 0 : k);
        if (g.free(xx, yy) && !g.in_deploy(xx, yy)) {
          g.set(xx, yy, TileKind::Rock);
        }
      }
      for (int j = 0; j < 10; ++j) {
        const float fx = static_cast<float>(cx) + 0.5f + (g.rng.unit() - 0.5f) * 4.f;
        const float fy = static_cast<float>(cy) + 0.5f + (g.rng.unit() - 0.5f) * 4.f;
        if (g.free(static_cast<int>(fx), static_cast<int>(fy))) {
          g.decor(fx, fy, j % 3 == 0 ? k_decor_boulder : k_decor_pebbles);
        }
      }
    }
    for (int i = 0; i < 26; ++i) {
      const int tx = g.rng.range(0, m.width - 1);
      const int ty = g.rng.range(0, m.height - 1);
      if (g.free(tx, ty) && !g.in_deploy(tx, ty) && !(tx >= 3 && tx <= 13 && ty >= m.height - 11)) {
        g.set(tx, ty, TileKind::Tree);
      }
    }
  } else {
    for (int i = 0; i < 6; ++i) {
      const int ly = g.rng.range(3, m.height - 4);
      const int lx = g.rng.range(1, m.width - 8);
      g.line(lx, ly, lx + g.rng.range(4, 8), ly, TileKind::LowWall, 20);
    }
  }
  const TileKind props[] = {TileKind::Sandbags, TileKind::Crate,
                            TileKind::Wreck, TileKind::Rock};
  scatter_cover(g, 14, props, 4);
  for (int i = 0; i < 4; ++i) {
    const int cx = g.rng.range(5, m.width - 6);
    const int cy = g.rng.range(5, m.height - 6);
    if (g.free(cx, cy)) {
      emplacement(g, cx, cy, i % 2 == 0);
    }
  }
  const std::uint8_t dec = terrain == Terrain::Forest ? k_decor_bush
                           : terrain == Terrain::Mountain ? k_decor_dry_grass
                           : terrain == Terrain::Jungle ? k_decor_fern
                           : terrain == Terrain::Arctic ? k_decor_boulder
                           : terrain == Terrain::Plains ? k_decor_green_grass
                           : terrain == Terrain::Coast ? k_decor_dry_grass
                                                       : k_decor_scrub;
  for (int i = 0; i < 110; ++i) {
    const float fx = g.rng.unit() * static_cast<float>(m.width);
    const float fy = g.rng.unit() * static_cast<float>(m.height);
    if (g.free(static_cast<int>(fx), static_cast<int>(fy))) {
      g.decor(fx, fy, i % 4 == 0 ? k_decor_debris : dec);
    }
  }
  // Ground cover: grass tufts and undergrowth so green ground never reads as
  // a flat colour.
  if (terrain == Terrain::Forest || terrain == Terrain::Jungle || terrain == Terrain::Plains) {
    const int n = terrain == Terrain::Jungle ? 320 : 220;
    for (int i = 0; i < n; ++i) {
      const float fx = g.rng.unit() * static_cast<float>(m.width);
      const float fy = g.rng.unit() * static_cast<float>(m.height);
      if (!g.free(static_cast<int>(fx), static_cast<int>(fy))) {
        continue;
      }
      std::uint8_t t = k_decor_green_grass;
      if (terrain == Terrain::Jungle) {
        t = i % 3 == 0 ? k_decor_fern : i % 7 == 0 ? k_decor_bush : k_decor_green_grass;
      } else if (i % 9 == 0) {
        t = k_decor_bush;
      }
      g.decor(fx, fy, t);
    }
  }
  if (terrain == Terrain::Mountain) {
    // Vehicle ruts pressed into the gravel.
    for (int i = 0; i < 14; ++i) {
      g.decor(g.rng.unit() * static_cast<float>(m.width), g.rng.unit() * static_cast<float>(m.height),
              k_decor_tire_tracks);
    }
  }
  if (terrain == Terrain::Plains) {
    for (int i = 0; i < 12; ++i) {
      const float fx = g.rng.unit() * static_cast<float>(m.width);
      const float fy = g.rng.unit() * static_cast<float>(m.height);
      if (g.free(static_cast<int>(fx), static_cast<int>(fy)) && !g.in_deploy(static_cast<int>(fx), static_cast<int>(fy))) {
        g.decor(fx, fy, g.rng.roll(50) ? k_decor_broadleaf : k_decor_bush);
      }
    }
  }
  if (terrain == Terrain::Desert || terrain == Terrain::Coast) {
    for (int i = 0; i < 6; ++i) {
      const float fx = g.rng.unit() * static_cast<float>(m.width);
      const float fy = g.rng.unit() * static_cast<float>(m.height);
      g.decor(fx, fy, k_decor_palm);
    }
  }
}


// Industrial outskirts (temperate city): a rail line with a boxcar, brick
// warehouses, a ruined factory hall held by the defenders, precast concrete
// fences, an asphalt road, trenches and chain-link fences.
void gen_industrial(Gen& g) {
  BattleMap& m = g.m;
  const int w = m.width;
  const int h = m.height;
  // Asphalt road down the east side.
  const int road_x = w - 5;
  for (int y = 0; y < h; ++y) {
    g.set(road_x, y, TileKind::Road);
    g.set(road_x + 1, y, TileKind::Road);
  }
  // Rail line across the sector, north of the attacker's deployment.
  const int rail_y = h - 13;
  for (int x = -6; x < w + 6; ++x) {
    if (x < 0 || x >= w || m.at({x, rail_y}).kind != TileKind::Road) {
      g.decor_aligned(static_cast<float>(x) + 0.5f, static_cast<float>(rail_y) + 0.5f,
                      k_decor_rail, false);
    }
  }
  // A boxcar standing on the rails.
  {
    const int bx = g.rng.range(2, 5);
    for (int k = 0; k < 3; ++k) {
      g.set(bx + k, rail_y, TileKind::Container);
      m.at({bx + k, rail_y}).variant = static_cast<std::uint8_t>(k_variant_boxcar | k);
    }
  }
  // Brick warehouses north of the line.
  if (g.area_free(4, rail_y - 5, 5, 3, 0)) {
    g.building(4, rail_y - 5, 5, 3, 2);
  }
  if (g.area_free(1, 2, 4, 3, 0)) {
    g.building(1, 2, 4, 3, 1);
  }
  if (g.area_free(6, 1, 3, 2, 0)) {
    g.building(6, 1, 3, 2, 1);
  }
  // Ruined factory hall: brick walls with blown-out gaps, rubble inside.
  {
    const int fx = 12, fy = 5, fw = 6, fh = 5;
    for (int x = fx; x < fx + fw; ++x) {
      for (int y = fy; y < fy + fh; ++y) {
        const bool edge = x == fx || y == fy || x == fx + fw - 1 || y == fy + fh - 1;
        if (!g.free(x, y)) {
          continue;
        }
        if (edge) {
          if (g.rng.roll(22)) {
            continue;  // breach
          }
          g.set(x, y, g.rng.roll(35) ? TileKind::LowWall : TileKind::Wall);
        } else if (g.rng.roll(25)) {
          g.set(x, y, TileKind::Rubble);
        }
      }
    }
    // Defenders' MG nest and crates inside the hall.
    if (g.free(fx + 2, fy + 2)) g.set(fx + 2, fy + 2, TileKind::Sandbags);
    if (g.free(fx + 3, fy + 2)) g.set(fx + 3, fy + 2, TileKind::Sandbags);
    if (g.free(fx + 4, fy + 1)) g.set(fx + 4, fy + 1, TileKind::Crate);
  }
  // Precast concrete fence panels along the west side and across the middle.
  for (int y = h - 11; y < h - 1; ++y) {
    if (g.free(1, y) && !g.rng.roll(12)) {
      g.set(1, y, TileKind::Wall);
      m.at({1, y}).variant |= k_variant_concrete;
    }
  }
  for (int x = 8; x < 13; ++x) {
    const int y = h - 15;
    if (g.free(x, y) && !g.rng.roll(20)) {
      g.set(x, y, TileKind::Wall);
      m.at({x, y}).variant |= k_variant_concrete;
    }
  }
  // Jersey barriers and a short brick wall by the attacker's line.
  g.line(13, h - 12, 15, h - 12, TileKind::Barrier, 0);
  g.line(6, h - 8, 7, h - 8, TileKind::LowWall, 0);
  // Trench lines: the attacker's on the south-east, an allied one west of the boxcar.
  g.line(14, h - 7, 17, h - 7, TileKind::Sandbags, 0);
  g.line(14, h - 6, 14, h - 4, TileKind::Sandbags, 0);
  g.line(0, rail_y - 2, 3, rail_y - 2, TileKind::Sandbags, 10);
  // Cover props.
  const TileKind props[] = {TileKind::Crate, TileKind::Barrels, TileKind::Barrier,
                            TileKind::Crate, TileKind::Wreck};
  scatter_cover(g, 16, props, 5);
  // Chain-link fence along the south and the far east verge.
  for (int x = 0; x < 13; ++x) {
    g.decor_aligned(static_cast<float>(x) + 0.5f, static_cast<float>(h) - 0.3f, k_decor_fence, false);
  }
  for (int y = 0; y < h; y += 1) {
    g.decor_aligned(static_cast<float>(w) - 0.6f, static_cast<float>(y) + 0.5f, k_decor_fence, true);
  }
  // Utility poles along the road, trees and grass.
  for (int y = 1; y < h; y += 5) {
    g.decor(static_cast<float>(road_x) - 0.3f, static_cast<float>(y), k_decor_pole);
  }
  for (int i = 0; i < 10; ++i) {
    const float fx = g.rng.unit() * static_cast<float>(w);
    const float fy = g.rng.unit() * static_cast<float>(h);
    if (g.free(static_cast<int>(fx), static_cast<int>(fy)) &&
        !g.in_deploy(static_cast<int>(fx), static_cast<int>(fy)) && (fx < 3.f || fy < 3.f || fx > w - 7.f)) {
      g.decor(fx, fy, g.rng.roll(60) ? k_decor_broadleaf : k_decor_bush);
    }
  }
  for (int i = 0; i < 220; ++i) {
    const float fx = g.rng.unit() * static_cast<float>(w);
    const float fy = g.rng.unit() * static_cast<float>(h);
    if (g.free(static_cast<int>(fx), static_cast<int>(fy))) {
      g.decor(fx, fy, i % 9 == 0 ? k_decor_debris : k_decor_green_grass);
    }
  }
}

// Coast: sea along the west edge, a beach, whitewashed houses and dunes.
void gen_coast(Gen& g) {
  BattleMap& m = g.m;
  for (int y = 0; y < m.height; ++y) {
    const int shore = 4 + static_cast<int>(std::lround(std::sin(static_cast<float>(y) * 0.45f) * 1.2f));
    for (int x = 0; x <= shore; ++x) {
      g.set(x, y, TileKind::Water);
    }
  }
  gen_open(g, Terrain::Coast);
  for (int i = 0; i < 40; ++i) {
    const float fx = 5.5f + g.rng.unit() * 3.f;
    const float fy = g.rng.unit() * static_cast<float>(m.height);
    if (g.free(static_cast<int>(fx), static_cast<int>(fy))) {
      g.decor(fx, fy, k_decor_reeds);
    }
  }
}

}  // namespace


namespace {

// Infantry moves over open ground and climbs low cover (battle.cpp passable).
bool infantry_passable(TileKind k) {
  return tile_walkable(k) || k == TileKind::Sandbags || k == TileKind::LowWall ||
         k == TileKind::Barrier || k == TileKind::Crate || k == TileKind::Barrels;
}

// Tiles a path may be cut through to join a closed pocket to the map: trees
// are felled, rocks and wrecks cleared, a wall breached. Buildings,
// containers and water are never cut.
bool cuttable(TileKind k) {
  return k == TileKind::Tree || k == TileKind::Rock || k == TileKind::Wall ||
         k == TileKind::Wreck;
}

// Joins every closed pocket of open ground to the largest one, cutting the
// fewest tiles, so no squad spawns or ends up somewhere it can never leave
// (fix log item 24). Deterministic: scans in tile order.
void connect_pockets(BattleMap& m) {
  const int n = m.width * m.height;
  for (int pass = 0; pass < 64; ++pass) {
    std::vector<int> comp(static_cast<std::size_t>(n), -1);
    std::vector<int> sizes;
    for (int i = 0; i < n; ++i) {
      if (comp[i] >= 0 || !infantry_passable(m.tiles[i].kind)) continue;
      const int id = static_cast<int>(sizes.size());
      int size = 0;
      std::vector<int> stack{i};
      comp[i] = id;
      while (!stack.empty()) {
        const int c = stack.back();
        stack.pop_back();
        ++size;
        const int x = c % m.width, y = c / m.width;
        const int nb[4][2] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
        for (const auto& q : nb) {
          if (q[0] < 0 || q[1] < 0 || q[0] >= m.width || q[1] >= m.height) continue;
          const int qi = q[1] * m.width + q[0];
          if (comp[qi] < 0 && infantry_passable(m.tiles[qi].kind)) {
            comp[qi] = id;
            stack.push_back(qi);
          }
        }
      }
      sizes.push_back(size);
    }
    if (sizes.size() <= 1) return;
    const int main_id = static_cast<int>(std::max_element(sizes.begin(), sizes.end()) - sizes.begin());
    // The first pocket that isn't the main area: 0-1 search to the main area.
    int pocket = -1;
    for (int c = 0; c < static_cast<int>(sizes.size()); ++c) {
      if (c != main_id) { pocket = c; break; }
    }
    std::vector<int> dist(static_cast<std::size_t>(n), 1 << 30);
    std::vector<int> prev(static_cast<std::size_t>(n), -1);
    std::deque<int> dq;
    for (int i = 0; i < n; ++i) {
      if (comp[i] == pocket) { dist[i] = 0; dq.push_back(i); }
    }
    int goal = -1;
    while (!dq.empty()) {
      const int c = dq.front();
      dq.pop_front();
      if (comp[c] == main_id) { goal = c; break; }
      const int x = c % m.width, y = c / m.width;
      const int nb[4][2] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
      for (const auto& q : nb) {
        if (q[0] < 0 || q[1] < 0 || q[0] >= m.width || q[1] >= m.height) continue;
        const int qi = q[1] * m.width + q[0];
        const TileKind k = m.tiles[qi].kind;
        const bool open = infantry_passable(k);
        if (!open && !cuttable(k)) continue;
        const int nd = dist[c] + (open ? 0 : 1);
        if (nd < dist[qi]) {
          dist[qi] = nd;
          prev[qi] = c;
          if (open) dq.push_front(qi); else dq.push_back(qi);
        }
      }
    }
    if (goal < 0) {
      // Sealed by buildings or water: fill the pocket instead.
      for (int i = 0; i < n; ++i) {
        if (comp[i] == pocket) m.tiles[i].kind = TileKind::Rock;
      }
      continue;
    }
    for (int c = goal; c >= 0; c = prev[c]) {
      auto& t = m.tiles[c];
      if (!infantry_passable(t.kind)) {
        t.kind = t.kind == TileKind::Wall ? TileKind::Rubble : TileKind::Ground;
        t.height = 0;
      }
    }
  }
}

}  // namespace

BattleMap generate_map(Terrain terrain, std::uint64_t seed, int width,
                       int height) {
  BattleMap m;
  m.width = std::max(width, 16);
  m.height = std::max(height, 16);
  m.terrain = terrain;
  m.tiles.assign(static_cast<std::size_t>(m.width * m.height), Tile{});
  Gen g{m, Rng{seed ^ 0x7AC71CA1ULL}};
  for (auto& t : m.tiles) {
    t.variant = static_cast<std::uint8_t>(g.rng.range(0, 255));
  }
  switch (terrain) {
    case Terrain::Urban: gen_urban(g); break;
    case Terrain::Industrial: gen_industrial(g); break;
    case Terrain::Coast: gen_coast(g); break;
    default: gen_open(g, terrain); break;
  }
  connect_pockets(m);
  // Control points: the sector's middle, plus two flanking objectives.
  const Point picks[] = {{m.width / 2, m.height / 2},
                         {m.width / 3, m.height / 3},
                         {2 * m.width / 3, 2 * m.height / 3}};
  const char* names_urban[] = {"CROSSROADS", "NORTH COMPOUND", "SOUTH MARKET"};
  const char* names_industrial[] = {"RAIL CROSSING", "FACTORY HALL", "LOADING YARD"};
  const char* names_open[] = {"CROSSROADS", "NORTH FARM", "SOUTH TREELINE"};
  const char* names_coast[] = {"BEACH ROAD", "HARBOUR HOUSES", "DUNE LINE"};
  const char* const* names = terrain == Terrain::Urban || terrain == Terrain::Desert ? names_urban
                           : terrain == Terrain::Industrial ? names_industrial
                           : terrain == Terrain::Coast ? names_coast : names_open;
  for (int i = 0; i < 3; ++i) {
    Point p = picks[i];
    // Nudge onto a walkable tile.
    for (int r = 0; r < 6; ++r) {
      bool found = false;
      for (int dy = -r; dy <= r && !found; ++dy) {
        for (int dx = -r; dx <= r && !found; ++dx) {
          const Point q{p.x + dx, p.y + dy};
          if (m.in_bounds(q) && tile_walkable(m.at(q).kind)) {
            p = q;
            found = true;
          }
        }
      }
      if (found) {
        break;
      }
    }
    m.control_points.push_back({p, names[i]});
  }
  return m;
}

}  // namespace gsg::tactical
