#pragma once

#include "gsg/globe/border_overlay.hpp"
#include "gsg/globe/ground_view.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg::globe {

/// How far apart two outlines may run and still count as one border, in
/// degrees of latitude (about 11 km). Countries' outlines come from separate
/// surveys, so a border both share is rarely the same line twice.
inline constexpr float k_shared_border_gap_deg = 0.1f;

/// The stretches of `a`'s outline that run along `b`'s, as open lines. Empty
/// when the two do not touch. Points closer than `spacing_deg` to the one
/// before are left out (0 keeps them all).
[[nodiscard]] std::vector<LatLonRing> shared_border(std::span<const LatLonRing> a,
                                                    std::span<const LatLonRing> b,
                                                    float spacing_deg = 0.f,
                                                    float gap_deg = k_shared_border_gap_deg);

class OutlineBlocks;

/// Borders between regions, worked out once per pair. `outlines` holds each
/// region's rings by id and must outlive this. Not for use from several
/// threads at once.
class SharedBorders {
public:
  using Outlines = std::unordered_map<std::string, std::vector<LatLonRing>>;
  using Line = std::vector<std::pair<double, double>>; // latitude, longitude

  explicit SharedBorders(const Outlines& outlines) : outlines_(&outlines) {}

  /// The stretches of the border that may be in view, without detail too fine
  /// to see from the camera's height.
  [[nodiscard]] std::vector<Line> in_view(const std::string& a, const std::string& b,
                                          const GroundView& view);

private:
  /// Some points of one line and a ball around them.
  struct Stretch {
    std::uint32_t line = 0;
    std::uint32_t first = 0;
    std::uint32_t count = 0;
    Vec3 center;
    float radius = 0.f;
  };
  struct Level {
    std::vector<LatLonRing> lines;
    std::vector<Stretch> stretches;
  };
  /// In full, then thinned out more and more for higher up.
  using Border = std::array<std::unique_ptr<const Level>, 4>;

  [[nodiscard]] const Level& level_of(const std::string& a, const std::string& b,
                                      std::size_t level);
  [[nodiscard]] std::shared_ptr<const OutlineBlocks> blocks_of(const std::string& region);

  const Outlines* outlines_;
  std::unordered_map<std::string, std::shared_ptr<const OutlineBlocks>> blocks_;
  std::unordered_map<std::string, Border> borders_;
};

} // namespace gsg::globe
