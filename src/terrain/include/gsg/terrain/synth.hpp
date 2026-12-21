#pragma once

// Sector map for any region: a theater pack synthesized at run time from the
// world colour and elevation, Natural Earth features (rivers, roads, lakes,
// towns, airports) and procedural ground detail (dunes, fields, ridges).
// Regions with a real imagery pack (data/terrain/theaters) use that instead.

#include "gsg/terrain/features.hpp"
#include "gsg/terrain/terrain.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace gsg::terrain {

/// One cell of the global theater grid. Plates (the sector frame, the central
/// two thirds of a pack in each direction) tile the world with no gaps.

struct TheaterCell {
  std::string id;  ///< "cell_<row>_<col>", stable between runs
  int row = 0;
  int col = 0;
  LatLon center;
  double west = 0, south = 0, east = 0, north = 0;  ///< Pack bounds
};

/// Plate edge in degrees of latitude (about 32 km).
inline constexpr double k_cell_plate_deg = 0.288;

/// Cell containing (lat, lon). Cells stop at +-80 degrees latitude.
[[nodiscard]] TheaterCell theater_cell(double lat, double lon) noexcept;

/// Land share of a cell's plate from the world water mask (0..1).
[[nodiscard]] float cell_land_fraction(const TerrainSet& terrain,
                                       const TheaterCell& cell) noexcept;

class AdminSet;

struct SynthOptions {
  int color_px = 3072;   ///< Colour texture edge (RGBA8, full mip chain)
  int height_px = 1024;  ///< Height texture edge (R16, metres + 32768)
  /// Admin areas (gsg/terrain/admin.hpp): when set, their outlines are the
  /// coastline, so sea and land match the borders on the sector map.
  const AdminSet* admin = nullptr;
};

/// Build the theater for a cell. `features` may be null. Deterministic.
[[nodiscard]] Theater synthesize_theater(const TerrainSet& terrain,
                                         const FeatureSet* features,
                                         const TheaterCell& cell,
                                         const SynthOptions& options = {});

/// Land and sea from the border outlines over a lat/lon box, for the globe
/// shader (the world imagery is ~10 km per texel and a few km off the coast
/// in places, so small islands and coastlines need this). RGBA8, `size` x
/// `size`, north row first. R: signed distance to the coast in pixels, 128
/// at the coast, +8 per pixel inland (clamped). G, B, A: a land colour
/// borrowed from the nearest land in the world imagery, for land the world
/// imagery paints as sea.
struct LandPatch {
  double west = 0, south = 0, east = 0, north = 0;
  int size = 0;
  std::vector<std::uint8_t> rgba;
  /// State / province (and coast) outline edges inside the box, thinned to
  /// about a pixel, for the region view's state lines.
  std::vector<std::array<LatLon, 2>> edges;
};

[[nodiscard]] LandPatch make_land_patch(const TerrainSet& terrain, const AdminSet& admin,
                                        double west, double south, double east,
                                        double north, int size = 2048);

/// Give each sector a short subtitle from what lies inside it ("Airport",
/// a town name, "River Crossing", "Highway Junction", "Dunes", ...).
void describe_sectors(Theater& theater, const TerrainSet& terrain,
                      const FeatureSet* features);

}  // namespace gsg::terrain
