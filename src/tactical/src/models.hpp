#pragma once

// Procedural 3D models for the battlefield: soldiers, vehicles and props.
// Built from boxes, beams, cylinders and ellipsoids at load time; all
// original, no imported art.

#include "gsg/tactical/battle.hpp"
#include "raster.hpp"

#include <cstdint>

namespace gsg::tactical::gfx {

enum class Camo : std::uint8_t { Desert, Woodland, Jungle, Snow };

/// Decor types (BattleMap::Decor::type and outskirts dressing).
namespace decor {
inline constexpr std::uint8_t palm = 0, scrub = 1, debris = 2, tyre_tracks = 3, pine = 4,
                              boulder = 5, pebbles = 6, dry_grass = 7, broadleaf = 8, rail = 9,
                              fence = 10, jungle_tree = 11, snow_pine = 12, green_grass = 13,
                              bush = 14, pole = 15, reeds = 16, fern = 17, birch = 18;
}  // namespace decor

/// Look of one battlefield biome: ground, buildings, vegetation, camouflage.
struct BiomeStyle {
  Col ground;            ///< main ground colour
  Col ground_alt;        ///< large-scale variation
  Col mud;               ///< trodden earth near roads and positions
  Col road;
  Mat ground_mat = Mat::Sand;
  bool asphalt = false;  ///< dark paved road with lane marks
  int outskirts_attempts = 90;
  int outskirts_build_pct = 50;
  std::uint8_t style_lo = 0, style_hi = 3;  ///< building styles (see build_building)
  std::uint8_t veg[3] = {decor::scrub, decor::scrub, decor::debris};
  int veg_count = 140;
  Camo camo = Camo::Desert;
  Col sandbag;
  Col sky_tint;          ///< multiplies the sky fill
  float sun = 1.f;       ///< sun strength multiplier
};

[[nodiscard]] const BiomeStyle& biome_style(Terrain terrain);

struct SoldierLook {
  bool militia = false;
  UnitRole role = UnitRole::Rifleman;
  std::uint32_t seed = 0;  ///< skin tone, clothing variety
  Camo camo = Camo::Desert;
};

struct SoldierPose {
  float crouch = 0.f;  ///< 0 standing .. 1 kneeling
  float walk = 0.f;    ///< walk cycle phase (radians), 0 = still
  float aim = 1.f;     ///< 1 = rifle shouldered
  float dead = 0.f;    ///< 0 alive .. 1 lying on the ground
};

/// Soldier facing +x, feet at the origin, about 1 unit tall.
void build_soldier(Mesh& out, const SoldierLook& look, const SoldierPose& pose);

/// Eight-wheeled APC (friendly) facing +x.
void build_apc(Mesh& out, bool destroyed);
/// Tracked infantry fighting vehicle (BMP style) facing +x.
void build_ifv(Mesh& out, bool destroyed);
/// Pickup with a mounted machine gun. `insurgent` paints it rust red.
void build_technical(Mesh& out, bool insurgent, bool destroyed);

/// Static props for one tile, centred at the origin of the tile.
/// `connect` bits: 1 = +x, 2 = -x, 4 = +z, 8 = -z neighbour of the same kind.
void build_prop(Mesh& out, TileKind kind, std::uint8_t variant, int connect,
                Terrain terrain);
/// Building footprint w x d tiles, `floors` high. Styles: 0-3 mud brick,
/// 4 brick warehouse, 5 farmhouse, 6 log cabin, 7 stilt hut, 8 stone hut,
/// 9 concrete block, 10 whitewashed coastal house, 11 ruined brick shell.
void build_building(Mesh& out, int w, int d, int floors, std::uint8_t style,
                    std::uint32_t seed);
/// Decor (palms, scrub, debris, tracks, pines, boulders).
void build_decor(Mesh& out, std::uint8_t type, std::uint8_t variant);

}  // namespace gsg::tactical::gfx
