#include "gsg/tactical/battle.hpp"

#include <algorithm>
#include <cmath>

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
    b.style = static_cast<std::uint8_t>(rng.range(0, 3));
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
  // Mud-brick compounds: a building plus a courtyard wall.
  int tries = 0;
  while (tries < 260 && m.buildings.size() < 11) {
    ++tries;
    const int w = g.rng.range(2, 4);
    const int h = g.rng.range(2, 4);
    const int x = g.rng.range(1, m.width - w - 1);
    const int y = g.rng.range(1, m.height - h - 1);
    if (!g.area_free(x, y, w, h, 1)) {
      continue;
    }
    bool deploy = false;
    for (int yy = y - 1; yy <= y + h; ++yy) {
      for (int xx = x - 1; xx <= x + w; ++xx) {
        deploy = deploy || g.in_deploy(xx, yy);
      }
    }
    if (deploy) {
      continue;
    }
    g.building(x, y, w, h, g.rng.roll(30) ? 2 : 1);
    // Courtyard wall along one side, with a gap, two tiles out.
    if (g.rng.roll(60)) {
      const int side = g.rng.range(0, 3);
      const bool low = g.rng.roll(55);
      const TileKind wall = low ? TileKind::LowWall : TileKind::Wall;
      switch (side) {
        case 0:
          g.line(x - 1, y + h + 1, x + w, y + h + 1, wall, 25);
          break;
        case 1:
          g.line(x - 1, y - 2, x + w, y - 2, wall, 25);
          break;
        case 2:
          g.line(x - 2, y - 1, x - 2, y + h, wall, 25);
          break;
        default:
          g.line(x + w + 1, y - 1, x + w + 1, y + h, wall, 25);
          break;
      }
    }
  }
  // Forward positions: the attacker's sandbag line and the defenders' nests.
  g.line(4, m.height - 12, 8, m.height - 12, TileKind::Sandbags, 15);
  g.line(10, m.height - 9, 10, m.height - 6, TileKind::LowWall, 10);
  emplacement(g, m.width - 7, 7, true);
  emplacement(g, m.width - 4, 10, true);
  // Ruined compound walls across the middle of the sector.
  for (int i = 0; i < 6; ++i) {
    const int x = g.rng.range(4, m.width - 8);
    const int y = g.rng.range(4, m.height - 8);
    const int len = g.rng.range(3, 6);
    const TileKind k = g.rng.roll(65) ? TileKind::LowWall : TileKind::Wall;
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
  scatter_cover(g, 30, props, 6);
  // One or two shipping containers.
  for (int tries = 0, placed = 0; tries < 60 && placed < 2; ++tries) {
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
  if (terrain == Terrain::Forest) {
    for (int i = 0; i < 120; ++i) {
      const int tx = g.rng.range(0, m.width - 1);
      const int ty = g.rng.range(0, m.height - 1);
      if (g.free(tx, ty) && !g.in_deploy(tx, ty)) {
        g.set(tx, ty, TileKind::Tree);
      }
    }
  } else if (terrain == Terrain::Mountain) {
    for (int i = 0; i < 18; ++i) {
      const int cx = g.rng.range(2, m.width - 3);
      const int cy = g.rng.range(2, m.height - 3);
      const int r = g.rng.range(1, 2);
      for (int yy = cy - r; yy <= cy + r; ++yy) {
        for (int xx = cx - r; xx <= cx + r; ++xx) {
          if (g.free(xx, yy) && !g.in_deploy(xx, yy) && g.rng.roll(70)) {
            g.set(xx, yy, TileKind::Rock);
          }
        }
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
  const std::uint8_t dec = terrain == Terrain::Forest ? k_decor_pine
                           : terrain == Terrain::Mountain ? k_decor_boulder
                                                          : k_decor_scrub;
  for (int i = 0; i < 110; ++i) {
    const float fx = g.rng.unit() * static_cast<float>(m.width);
    const float fy = g.rng.unit() * static_cast<float>(m.height);
    if (g.free(static_cast<int>(fx), static_cast<int>(fy))) {
      g.decor(fx, fy, i % 4 == 0 ? k_decor_debris : dec);
    }
  }
  if (terrain == Terrain::Desert) {
    for (int i = 0; i < 6; ++i) {
      const float fx = g.rng.unit() * static_cast<float>(m.width);
      const float fy = g.rng.unit() * static_cast<float>(m.height);
      g.decor(fx, fy, k_decor_palm);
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
  if (terrain == Terrain::Urban) {
    gen_urban(g);
  } else {
    gen_open(g, terrain);
  }
  // Control points: the sector's middle, plus two flanking objectives.
  const Point picks[] = {{m.width / 2, m.height / 2},
                         {m.width / 3, m.height / 3},
                         {2 * m.width / 3, 2 * m.height / 3}};
  const char* names[] = {"CROSSROADS", "NORTH COMPOUND", "SOUTH MARKET"};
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
