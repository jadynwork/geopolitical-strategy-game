#pragma once

// The generated battlefield: what stands where, on whole tiles. Tiles are how
// the generator lays out walls and houses; units don't move on them (see
// ground.hpp).

#include "gsg/tactical/engagement.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gsg::tactical {

struct Point {
  int x = 0;
  int y = 0;
  friend bool operator==(Point a, Point b) noexcept {
    return a.x == b.x && a.y == b.y;
  }
  friend bool operator!=(Point a, Point b) noexcept { return !(a == b); }
};

enum class Cover : std::uint8_t { None = 0, Half = 1, Full = 2 };

/// What stands on a tile. Obstacles give cover to units next to them.
enum class TileKind : std::uint8_t {
  Ground,
  Road,
  Rubble,      ///< walkable, from destroyed cover
  Building,    ///< blocks movement and sight; full cover
  Wall,        ///< compound wall; blocks sight; full cover
  LowWall,     ///< half cover, does not block sight
  Sandbags,    ///< half cover; grenades destroy it
  Crate,       ///< half cover; grenades destroy it
  Barrels,     ///< half cover; grenades destroy it
  Container,   ///< shipping container: full cover, blocks sight
  Barrier,     ///< concrete jersey barrier: half cover
  Wreck,       ///< burnt-out car: half cover
  Tree,        ///< palm or tree: half cover
  Rock,        ///< full cover, blocks sight
  Water,       ///< impassable, no cover
};

/// Desert-type biomes (technicals and wheeled APCs rather than tracked IFVs).
[[nodiscard]] bool arid_terrain(Terrain t) noexcept;

[[nodiscard]] bool tile_walkable(TileKind kind) noexcept;
[[nodiscard]] bool tile_blocks_sight(TileKind kind) noexcept;
[[nodiscard]] Cover tile_cover(TileKind kind) noexcept;
[[nodiscard]] bool tile_destructible(TileKind kind) noexcept;

struct Tile {
  TileKind kind = TileKind::Ground;
  std::uint8_t height = 0;   ///< building floors (visual), 0 otherwise
  std::uint8_t variant = 0;  ///< visual variety
  std::int16_t building = -1;  ///< index into BattleMap::buildings
};

/// A rectangular building footprint (for the renderer).
struct BuildingInfo {
  int x = 0, y = 0, w = 1, h = 1;
  int floors = 1;
  std::uint8_t style = 0;
};

/// A sector objective; held by whoever stands near it unopposed.
struct ControlPoint {
  Point at;
  std::string name;
};

struct BattleMap {
  int width = 0;
  int height = 0;
  Terrain terrain = Terrain::Urban;
  std::vector<Tile> tiles;
  std::vector<BuildingInfo> buildings;
  std::vector<ControlPoint> control_points;
  /// Decoration only (no rules effect): palms, scrub, debris. Tile coords
  /// scaled by 4 (sub-tile placement), kind in `type`.
  struct Decor {
    int x4 = 0, y4 = 0;
    std::uint8_t type = 0;
    std::uint8_t variant = 0;
  };
  std::vector<Decor> decor;

  [[nodiscard]] bool in_bounds(Point p) const noexcept {
    return p.x >= 0 && p.y >= 0 && p.x < width && p.y < height;
  }
  [[nodiscard]] const Tile& at(Point p) const { return tiles[idx(p)]; }
  [[nodiscard]] Tile& at(Point p) { return tiles[idx(p)]; }
  [[nodiscard]] std::size_t idx(Point p) const noexcept {
    return static_cast<std::size_t>(p.y * width + p.x);
  }
};

/// Which neighbours continue a run of the same kind (walls join houses too):
/// bit 1 = +x, 2 = -x, 4 = +y, 8 = -y. Decides the shape an obstacle is
/// drawn with and the space it takes up.
[[nodiscard]] int connect_bits(const BattleMap& map, Point p, TileKind kind) noexcept;

/// Build the battlefield for a terrain family. Deterministic from `seed`.
[[nodiscard]] BattleMap generate_map(Terrain terrain, std::uint64_t seed,
                                     int width = 24, int height = 24);

}  // namespace gsg::tactical
