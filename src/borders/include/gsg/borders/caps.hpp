#pragma once

#include "gsg/borders/borders.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace gsg::borders {

// Unit-sphere direction matching the globe convention:
//   x = cos(lat)*cos(lon), y = sin(lat), z = cos(lat)*sin(lon)
struct Vec3 {
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
};

struct BoundingCap {
  Vec3 center{};       // unit direction
  double angle_rad = 0.0;  // half-angle; every ring vertex is within this of center
};

// Identifies one ring in a Dataset / LOD pack (same walk order as caps).
struct RingId {
  std::string iso;
  bool is_adm1 = false;
  std::string region_id;   // empty when !is_adm1
  std::uint32_t ring_index = 0;  // within country.rings or region.rings
};

// Sidecar bounding caps for every ring of one LOD level.
// File: ring_caps.gsbc next to that level's manifest (see CAPS.md).
class RingCapIndex {
 public:
  static RingCapIndex load(const std::string& path);

  // data_dir + level 0/1/2 → ring_caps.gsbc beside that level's packs.
  static RingCapIndex load_lod(const std::string& data_dir, int level);

  int level() const { return level_; }
  const std::string& snapshot() const { return snapshot_; }
  std::size_t size() const { return caps_.size(); }

  const BoundingCap& cap_at(std::size_t i) const { return caps_.at(i); }
  RingId id_at(std::size_t i) const;

  // View direction is from sphere center toward the camera (unit).
  // horizon_angle_rad is the half-angle of the visible spherical cap
  // (acos(radius / eye_distance) for a unit globe).
  // Includes caps that intersect the visible region (far-side-only excluded;
  // horizon-crossing included).
  std::vector<std::uint32_t> query_visible(Vec3 view_dir,
                                           double horizon_angle_rad) const;

  // True if a unit direction lies inside the visible cone.
  static bool direction_visible(Vec3 view_dir, double horizon_angle_rad,
                                Vec3 point_dir);

  // True if the bounding cap can intersect the visible cone.
  static bool cap_may_be_visible(Vec3 view_dir, double horizon_angle_rad,
                                 const BoundingCap& cap);

 private:
  int level_ = 0;
  std::string snapshot_;
  std::vector<BoundingCap> caps_;
  std::vector<RingId> ids_;
};

Vec3 lat_lon_to_unit(double lat_deg, double lon_deg);
BoundingCap compute_ring_cap(const Ring& ring);

// Build sidecar bytes / write file for a loaded dataset at the given LOD level.
void write_ring_caps(const Dataset& dataset, int level,
                     const std::string& out_path);

}  // namespace gsg::borders
