#pragma once

#include "gsg/terrain/dds.hpp"
#include "gsg/terrain/props.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace gsg::terrain {

/// Earth radius in metres; the globe is drawn with radius 1.
inline constexpr double k_earth_radius_m = 6371000.0;

struct LatLon {
  double lat = 0.0;
  double lon = 0.0;
};

/// One operational sector inside a theater (e.g. "A-1"). Convex polygon.
struct Sector {
  std::string name;          ///< Column letter + row number, e.g. "B-4"
  std::vector<LatLon> ring;  ///< Counter-clockwise, not closed
  LatLon label;              ///< Where the name is drawn (centroid)
  std::string subtitle;      ///< e.g. "Airport", "River Crossing" (may be empty)
  /// Border edges to draw when they differ from `ring` (a sector fitted to
  /// a state outline can be several loops, or stop at the coast).
  std::vector<std::array<LatLon, 2>> outline;
  /// Set when the sector was fitted to admin outlines: `sea` then says for
  /// sure whether it is open water (the coarse world mask can be offset).
  bool fitted = false;
  bool sea = false;
};

/// Name of an admin area drawn on the sector map (see gsg/terrain/admin.hpp).
struct AreaLabel {
  std::string name;
  LatLon label;
};

/// High-detail regional pack (Sentinel-2 imagery + 30 m elevation).
struct Theater {
  std::string id;
  std::string name;
  LatLon center;
  double west = 0.0;
  double south = 0.0;
  double east = 0.0;
  double north = 0.0;
  Texture color;   ///< BC1, mips
  Texture height;  ///< R16, metres + 32768
  std::vector<Sector> sectors;
  bool synthetic = false;  ///< Built at run time (gsg/terrain/synth.hpp)
  /// State / province borders across the sector frame (fit_sectors_to_admin).
  std::vector<std::array<LatLon, 2>> admin_edges;
  /// State / province names to draw on the sector map.
  std::vector<AreaLabel> areas;
  /// Buildings and trees standing on the map (scatter_props; may be empty).
  std::vector<Prop> props;

  [[nodiscard]] bool contains(double lat, double lon) const noexcept {
    return lat >= south && lat <= north && lon >= west && lon <= east;
  }
  /// Metres at (lat, lon), bilinear. Caller checks `contains`.
  [[nodiscard]] float height_m(double lat, double lon) const noexcept;
};

/// Whole-globe colour + elevation, and every theater pack.
class TerrainSet {
public:
  /// Load `<root>/world/*.dds` and theaters listed in
  /// `<root>/theaters/theaters.txt`. Returns false if the world textures are
  /// missing; theaters that fail to load are skipped and noted in `error`.
  [[nodiscard]] bool load(const std::string& root, std::string& error);

  [[nodiscard]] bool loaded() const noexcept { return !world_color_.empty(); }

  [[nodiscard]] const Texture& world_color() const noexcept { return world_color_; }
  [[nodiscard]] const Texture& world_terrain() const noexcept { return world_terrain_; }
  [[nodiscard]] const std::vector<Theater>& theaters() const noexcept { return theaters_; }
  [[nodiscard]] std::vector<Theater>& mutable_theaters() noexcept { return theaters_; }

  /// Ground height in metres (sea floor negative), theater data when inside.
  [[nodiscard]] float height_m(double lat, double lon) const noexcept;
  /// World elevation only (ignores theater packs), metres.
  [[nodiscard]] float world_height_m(double lat, double lon) const noexcept;
  /// Water fraction 0..1 from the world mask.
  [[nodiscard]] float water(double lat, double lon) const noexcept;
  /// Height drawn on screen, in globe units (radius 1): land and lake
  /// surfaces are lifted, the sea stays at radius 1.
  [[nodiscard]] float displacement_units(double lat, double lon,
                                         float exaggeration) const noexcept;

  [[nodiscard]] const Theater* theater_at(double lat, double lon) const noexcept;
  /// Nearest theater whose centre is within `max_deg` (great-circle degrees).
  [[nodiscard]] const Theater* nearest_theater(double lat, double lon,
                                               double max_deg) const noexcept;

  /// Add a theater directly (tests, tools).
  void add_theater(Theater t) { theaters_.push_back(std::move(t)); }

private:
  Texture world_color_;
  Texture world_terrain_;
  int elev_w_ = 0;
  int elev_h_ = 0;
  std::vector<std::uint8_t> elev_code_;
  std::vector<std::uint8_t> water_;
  std::vector<Theater> theaters_;
};

/// Elevation code (world terrain R channel) to metres. Matches the HLSL.
[[nodiscard]] float decode_elevation(float code_0_255) noexcept;

/// Build the sector grid for a theater: `cols` x `rows` irregular convex
/// cells (jittered Voronoi), named "A-1" (west column, north row) onward.
/// Deterministic per theater id.
[[nodiscard]] std::vector<Sector> make_sectors(const Theater& t, int cols,
                                               int rows);

/// Index of the sector containing (lat, lon), or -1.
[[nodiscard]] int sector_at(const std::vector<Sector>& sectors, double lat,
                            double lon) noexcept;

}  // namespace gsg::terrain
