#pragma once

// Procedural 3D models for the battlefield: soldiers, vehicles and props.
// Built from boxes, beams, cylinders and ellipsoids at load time; all
// original, no imported art.

#include "gsg/tactical/battle.hpp"
#include "raster.hpp"

#include <cstdint>

namespace gsg::tactical::gfx {

struct SoldierLook {
  bool militia = false;
  UnitRole role = UnitRole::Rifleman;
  std::uint32_t seed = 0;  ///< skin tone, clothing variety
  bool woodland = false;   ///< green woodland camo instead of desert multicam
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
/// Pickup with a mounted machine gun. `insurgent` paints it rust red.
void build_technical(Mesh& out, bool insurgent, bool destroyed);

/// Static props for one tile, centred at the origin of the tile.
/// `connect` bits: 1 = +x, 2 = -x, 4 = +z, 8 = -z neighbour of the same kind.
void build_prop(Mesh& out, TileKind kind, std::uint8_t variant, int connect,
                Terrain terrain);
/// Mud-brick building footprint w x d tiles, `floors` high.
void build_building(Mesh& out, int w, int d, int floors, std::uint8_t style,
                    std::uint32_t seed);
/// Decor (palms, scrub, debris, tracks, pines, boulders).
void build_decor(Mesh& out, std::uint8_t type, std::uint8_t variant);

}  // namespace gsg::tactical::gfx
