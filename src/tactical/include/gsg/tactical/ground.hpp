#pragma once

// The ground units move over: obstacle footprints, clearance, sight lines and
// cover, all in continuous world units. The map generator still lays a
// battlefield out on whole tiles, but nothing here snaps to them: a unit
// stands anywhere it fits, and walls, trunks and sandbags take up the space
// they are drawn with.

#include "gsg/tactical/map.hpp"

#include <cmath>
#include <cstdint>
#include <vector>

namespace gsg::tactical {

/// A position on the battlefield. One unit is about 1.5 m.
struct Pos {
  float x = 0.f;
  float y = 0.f;
  friend bool operator==(Pos a, Pos b) noexcept { return a.x == b.x && a.y == b.y; }
  friend bool operator!=(Pos a, Pos b) noexcept { return !(a == b); }
};
inline Pos operator+(Pos a, Pos b) noexcept { return {a.x + b.x, a.y + b.y}; }
inline Pos operator-(Pos a, Pos b) noexcept { return {a.x - b.x, a.y - b.y}; }
inline Pos operator*(Pos a, float s) noexcept { return {a.x * s, a.y * s}; }
[[nodiscard]] inline float dist(Pos a, Pos b) noexcept {
  const float dx = a.x - b.x;
  const float dy = a.y - b.y;
  return std::sqrt(dx * dx + dy * dy);
}
[[nodiscard]] inline Pos center_of(Point p) noexcept {
  return {static_cast<float>(p.x) + 0.5f, static_cast<float>(p.y) + 0.5f};
}
[[nodiscard]] inline Point tile_of(Pos p) noexcept {
  return {static_cast<int>(std::floor(p.x)), static_cast<int>(std::floor(p.y))};
}

inline constexpr float k_metres_per_unit = 1.5f;
/// Room an infantryman needs around the spot they stand on.
inline constexpr float k_infantry_radius = 0.30f;
inline constexpr float k_vehicle_radius = 0.62f;
/// An obstacle this close (to its nearest face) shelters a soldier.
inline constexpr float k_cover_reach = 0.75f;

/// Footprint of one obstacle, axis aligned.
struct Obstacle {
  float x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f;
  Cover cover = Cover::None;
  bool blocks_sight = false;
  bool low = false;  ///< infantry can climb over it
  [[nodiscard]] Pos nearest(Pos p) const noexcept {
    return {p.x < x0 ? x0 : p.x > x1 ? x1 : p.x, p.y < y0 ? y0 : p.y > y1 ? y1 : p.y};
  }
};

class Ground {
public:
  /// Fine cells per unit in the rasters below. Never visible to the player.
  static constexpr int k_res = 3;

  void build(const BattleMap& map);

  [[nodiscard]] const std::vector<Obstacle>& obstacles() const noexcept { return obstacles_; }
  [[nodiscard]] int cells_w() const noexcept { return cw_; }
  [[nodiscard]] int cells_h() const noexcept { return ch_; }
  [[nodiscard]] Pos cell_center(int i) const noexcept {
    constexpr float k = 1.f / static_cast<float>(k_res);
    return {(static_cast<float>(i % cw_) + 0.5f) * k, (static_cast<float>(i / cw_) + 0.5f) * k};
  }
  [[nodiscard]] int cell_of(Pos p) const noexcept;

  /// Distance from each cell to the nearest obstacle or map edge (capped at
  /// k_clear_cap), counting everything / only what infantry cannot climb.
  static constexpr float k_clear_cap = 2.f;
  [[nodiscard]] const std::vector<float>& clearance_cells() const noexcept { return clear_all_; }
  [[nodiscard]] const std::vector<float>& hard_clearance_cells() const noexcept {
    return clear_hard_;
  }

  /// Exact distance from `p` to the nearest obstacle or map edge, up to `cap`.
  [[nodiscard]] float clearance(Pos p, float cap = k_clear_cap) const noexcept;
  /// Nothing tall between two soldiers. Counts a body as visible when its
  /// middle or either shoulder is in view, so someone at a corner can see and
  /// be seen past it. Symmetric.
  [[nodiscard]] bool line_of_sight(Pos a, Pos b) const noexcept;
  /// Cover someone at `defender` has against fire from `attacker`.
  [[nodiscard]] Cover cover_against(Pos defender, Pos attacker) const noexcept;
  /// Best cover within reach of `p`, from any direction.
  [[nodiscard]] Cover best_cover_at(Pos p) const noexcept;
  /// If `p` is near something that gives cover, the spot right up against it
  /// (for a body of `radius`); otherwise `p`. `pull` is how far it reaches.
  [[nodiscard]] Pos snap_to_cover(Pos p, float radius, float pull = 0.5f) const noexcept;
  /// 1 on top of something low enough to climb, easing to 0 beside it.
  [[nodiscard]] float climb01(Pos p) const noexcept;
  /// Spots against the faces of every obstacle where infantry fits.
  [[nodiscard]] const std::vector<Pos>& cover_spots() const noexcept { return cover_spots_; }

private:
  [[nodiscard]] bool ray_clear(Pos a, Pos b) const noexcept;
  template <class F>
  void near(Pos p, int reach, F&& f) const;

  int w_ = 0, h_ = 0, cw_ = 0, ch_ = 0;
  std::vector<Obstacle> obstacles_;
  std::vector<std::int32_t> first_;     ///< per tile + 1: range in obstacles_
  std::vector<std::uint8_t> sight_;     ///< per tile: holds a sight blocker
  std::vector<float> clear_all_;
  std::vector<float> clear_hard_;
  std::vector<Pos> cover_spots_;
};

}  // namespace gsg::tactical
