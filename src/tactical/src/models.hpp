#pragma once

// Procedural 3D models for the battlefield: soldiers, vehicles and props.
// Built in code from the shapes in raster.hpp and shape.hpp; all original, no
// imported art.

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
  bool opfor = false;      ///< opposing regulars wear cooler, darker kit
  bool close_up = true;    ///< full detail; false for battle distance
};

struct SoldierPose {
  float crouch = 0.f;  ///< 0 standing .. 1 kneeling
  float walk = 0.f;    ///< phase of the running stride (radians)
  float run = 0.f;     ///< 0 on the spot .. 1 running
  float aim = 1.f;     ///< 1 = weapon at the shoulder, 0 = held ready
  float recoil = 0.f;  ///< 1 just after a shot
  float dead = 0.f;    ///< 0 alive .. 1 lying on the ground
  bool mounted = false;  ///< stands behind a gun on a post, no weapon of their own
};

/// Soldier facing +x, feet at the origin, about 1 unit tall.
void build_soldier(Mesh& out, const SoldierLook& look, const SoldierPose& pose);
/// Height of the muzzle above the feet.
[[nodiscard]] float soldier_muzzle_height(float crouch);

enum class VehicleKind : std::uint8_t { Bmp, Btr, Tank, Pickup };

struct VehicleLook {
  VehicleKind kind = VehicleKind::Bmp;
  Camo camo = Camo::Woodland;
  bool opfor = false;
  bool insurgent = false;  ///< pickup in the colours of irregulars
  bool destroyed = false;
  std::uint32_t seed = 0;
  float turret = 0.f;      ///< turret turned from straight ahead (radians)
  float recoil = 0.f;      ///< 1 just after a shot
  bool close_up = true;    ///< full detail; false for battle distance
};

/// Vehicle facing +x, about 2.6 units long (the pickup 2.1).
void build_vehicle(Mesh& out, const VehicleLook& look);
/// Where the main gun ends, in the vehicle's own space.
[[nodiscard]] V3 vehicle_muzzle(VehicleKind kind, float turret);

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
