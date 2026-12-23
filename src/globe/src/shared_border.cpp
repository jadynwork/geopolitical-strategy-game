#include "gsg/globe/shared_border.hpp"

#include "gsg/globe/map_view.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <tuple>

namespace gsg::globe {
namespace {

constexpr float k_rad = std::numbers::pi_v<float> / 180.f;

/// How much detail to draw from above each height (globe radii): points about
/// one to three pixels apart, and every point close up.
struct Detail {
  float above;
  float spacing_deg;
};
constexpr std::array<Detail, 4> k_details{{{0.f, 0.f}, {0.015f, 0.0015f}, {0.05f, 0.005f}, {0.15f, 0.1f}}};

struct Box {
  float south = 90.f;
  float north = -90.f;
  float west = 180.f;
  float east = -180.f;

  void add(const LatLon& p) {
    south = std::min(south, p.latitude_deg);
    north = std::max(north, p.latitude_deg);
    west = std::min(west, p.longitude_deg);
    east = std::max(east, p.longitude_deg);
  }
  void add(const Box& b) {
    south = std::min(south, b.south);
    north = std::max(north, b.north);
    west = std::min(west, b.west);
    east = std::max(east, b.east);
  }
  [[nodiscard]] Box grown(float lat, float lon) const {
    return {south - lat, north + lat, west - lon, east + lon};
  }
  [[nodiscard]] Box overlap(const Box& b) const {
    return {std::max(south, b.south), std::min(north, b.north), std::max(west, b.west),
            std::min(east, b.east)};
  }
  [[nodiscard]] bool empty() const { return south > north || west > east; }
};

/// The edges from point `first` to point `first + count` of one ring.
struct Block {
  Box box;
  std::uint32_t ring = 0;
  std::uint32_t first = 0;
  std::uint32_t count = 0;
};
constexpr std::size_t k_block_edges = 64;

[[nodiscard]] int floor_int(float v) noexcept {
  const int whole = static_cast<int>(v);
  return v < static_cast<float>(whole) ? whole - 1 : whole;
}

/// A grid of flags over a box of latitude and longitude, with room for one
/// more cell on every side.
class CellFlags {
public:
  CellFlags(const Box& box, float cell_lat, float cell_lon)
      : per_lat_(1.f / cell_lat), per_lon_(1.f / cell_lon), y0_(floor_int(box.south * per_lat_) - 1),
        x0_(floor_int(box.west * per_lon_) - 1),
        rows_(floor_int(box.north * per_lat_) + 2 - y0_),
        columns_(floor_int(box.east * per_lon_) + 2 - x0_),
        flags_(static_cast<std::size_t>(rows_) * static_cast<std::size_t>(columns_), 0) {}

  void set(const Box& b) {
    for_cells(b, [&](std::uint8_t& f) {
      f = 1;
      return false;
    });
  }
  [[nodiscard]] bool any(const Box& b) {
    return for_cells(b, [](const std::uint8_t& f) { return f != 0; });
  }

private:
  template <class Visit> bool for_cells(const Box& b, Visit&& visit) {
    const int y0 = std::max(floor_int(b.south * per_lat_) - y0_, 0);
    const int y1 = std::min(floor_int(b.north * per_lat_) - y0_, rows_ - 1);
    const int x0 = std::max(floor_int(b.west * per_lon_) - x0_, 0);
    const int x1 = std::min(floor_int(b.east * per_lon_) - x0_, columns_ - 1);
    for (int y = y0; y <= y1; ++y) {
      for (int x = x0; x <= x1; ++x) {
        if (visit(flags_[static_cast<std::size_t>(y) * static_cast<std::size_t>(columns_) +
                         static_cast<std::size_t>(x)])) {
          return true;
        }
      }
    }
    return false;
  }

  float per_lat_, per_lon_;
  int y0_, x0_, rows_, columns_;
  std::vector<std::uint8_t> flags_;
};

} // namespace

/// An outline cut into short stretches with a box around each. Outlines run
/// to millions of points and two neighbours meet along a few of them: the
/// boxes rule out the rest without looking at it.
class OutlineBlocks {
public:
  explicit OutlineBlocks(std::span<const LatLonRing> rings) {
    double lat_sum = 0.0;
    std::size_t points = 0;
    for (std::size_t r = 0; r < rings.size(); ++r) {
      const auto& p = rings[r].points;
      for (std::size_t first = 0; first < p.size(); first += k_block_edges) {
        const std::size_t count = std::min(k_block_edges, p.size() - first);
        Block b;
        b.ring = static_cast<std::uint32_t>(r);
        b.first = static_cast<std::uint32_t>(first);
        b.count = static_cast<std::uint32_t>(count);
        for (std::size_t i = first; i < first + count; ++i) {
          b.box.add(p[i]);
          lat_sum += p[i].latitude_deg;
        }
        b.box.add(p[first + count < p.size() ? first + count : 0]);
        box.add(b.box);
        blocks.push_back(b);
      }
      points += p.size();
    }
    if (points > 0) mean_latitude = static_cast<float>(lat_sum / static_cast<double>(points));
  }

  std::vector<Block> blocks; // ring by ring
  Box box;
  float mean_latitude = 0.f;
};

namespace {

/// Marks where one outline passes, in cells that are about square at `lat0`.
class NearGrid {
public:
  /// Only places inside `box` will be asked about.
  NearGrid(float cell_deg, float lon_scale, const Box& box)
      : cell_(cell_deg), lon_scale_(lon_scale) {
    const auto [y0, x0] = cell_of({box.south, box.west});
    const auto [y1, x1] = cell_of({box.north, box.east});
    // One cell around that can still be near, and one more so that marking
    // its neighbours needs no checks.
    y0_ = y0 - 2;
    x0_ = x0 - 2;
    rows_ = y1 - y0 + 5;
    columns_ = x1 - x0 + 5;
    flags_.assign(static_cast<std::size_t>(rows_) * static_cast<std::size_t>(columns_), 0);
  }

  void add_edge(const LatLon& p, const LatLon& q) {
    const float dlon = q.longitude_deg - p.longitude_deg;
    if (std::fabs(dlon) > 180.f) return; // an edge along the date line
    const float dlat = q.latitude_deg - p.latitude_deg;
    const float half = 0.5f * cell_;
    int steps = 1;
    if (std::fabs(dlat) + std::fabs(dlon * lon_scale_) > half) {
      steps = std::max(1, static_cast<int>(std::ceil(std::hypot(dlat, dlon * lon_scale_) / half)));
    }
    for (int i = 0; i <= steps; ++i) {
      const float t = static_cast<float>(i) / static_cast<float>(steps);
      const auto [y, x] = cell_of({p.latitude_deg + dlat * t, p.longitude_deg + dlon * t});
      mark(y - y0_, x - x0_);
    }
  }

  /// Within one to two cells of the outline.
  [[nodiscard]] bool near(const LatLon& p) const {
    const auto [cell_y, cell_x] = cell_of(p);
    const int y = cell_y - y0_;
    const int x = cell_x - x0_;
    return y >= 0 && x >= 0 && y < rows_ && x < columns_ && (flags_[at(y, x)] & k_near) != 0;
  }

private:
  static constexpr std::uint8_t k_passes = 1;
  static constexpr std::uint8_t k_near = 2;

  [[nodiscard]] std::pair<int, int> cell_of(const LatLon& p) const {
    return {floor_int(p.latitude_deg / cell_), floor_int(p.longitude_deg * lon_scale_ / cell_)};
  }
  [[nodiscard]] std::size_t at(int y, int x) const {
    return static_cast<std::size_t>(y) * static_cast<std::size_t>(columns_) +
           static_cast<std::size_t>(x);
  }
  void mark(int y, int x) {
    if (y < 1 || x < 1 || y >= rows_ - 1 || x >= columns_ - 1) return;
    if ((flags_[at(y, x)] & k_passes) != 0) return;
    flags_[at(y, x)] |= k_passes;
    for (int dy = -1; dy <= 1; ++dy) {
      for (int dx = -1; dx <= 1; ++dx) flags_[at(y + dy, x + dx)] |= k_near;
    }
  }

  float cell_;
  float lon_scale_;
  int y0_ = 0;
  int x0_ = 0;
  int rows_ = 0;
  int columns_ = 0;
  std::vector<std::uint8_t> flags_;
};

/// The points of `a`'s outline near `b`'s, as open lines with every point.
[[nodiscard]] std::vector<LatLonRing> trace_border(std::span<const LatLonRing> a,
                                                   const OutlineBlocks& a_blocks,
                                                   std::span<const LatLonRing> b,
                                                   const OutlineBlocks& b_blocks, float gap_deg) {
  std::vector<LatLonRing> out;
  if (a_blocks.blocks.empty() || b_blocks.blocks.empty()) return out;
  // One to two cells reach out to about the gap.
  const float cell = gap_deg / 1.5f;
  const float lon_scale =
      std::max(0.05f, std::cos(b_blocks.mean_latitude * std::numbers::pi_v<float> / 180.f));
  const float reach_lat = 2.01f * cell;
  const float reach_lon = reach_lat / lon_scale;
  const Box meeting = a_blocks.box.grown(reach_lat, reach_lon).overlap(b_blocks.box);
  if (meeting.empty()) return out;

  // The blocks of each outline with the other one in reach, by way of a
  // coarse grid.
  const float coarse_lat = 4.f * cell;
  const float coarse_lon = coarse_lat / lon_scale;
  CellFlags a_passes(meeting, coarse_lat, coarse_lon);
  for (const Block& block : a_blocks.blocks) {
    a_passes.set(block.box.grown(reach_lat, reach_lon));
  }
  CellFlags b_passes(meeting.grown(reach_lat, reach_lon), coarse_lat, coarse_lon);
  NearGrid grid(cell, lon_scale, meeting);
  for (const Block& block : b_blocks.blocks) {
    const Box in_reach = block.box.overlap(meeting);
    if (in_reach.empty() || !a_passes.any(in_reach)) continue;
    b_passes.set(in_reach.grown(reach_lat, reach_lon));
    const auto& points = b[block.ring].points;
    for (std::size_t i = block.first; i < block.first + block.count; ++i) {
      grid.add_edge(points[i], points[i + 1 < points.size() ? i + 1 : 0]);
    }
  }

  // Long straight edges are split, so that a border running along the middle
  // of one is found.
  const float step_deg = 0.5f * gap_deg;
  std::size_t at = 0;
  for (std::size_t r = 0; r < a.size(); ++r) {
    const auto& points = a[r].points;
    const std::size_t from = at;
    while (at < a_blocks.blocks.size() && a_blocks.blocks[at].ring == r) ++at;
    if (points.size() < 2) continue;

    LatLonRing line;
    // A stretch across the ring's first point is one line: its second half
    // waits here for the first.
    std::vector<LatLon> from_start;
    bool left_border = false;
    const auto finish = [&] {
      if (line.points.size() >= 2) out.push_back(std::move(line));
      line = {};
    };
    const auto leave = [&] {
      left_border = true;
      finish();
    };
    const auto visit = [&](const LatLon& p) {
      if (!grid.near(p)) {
        leave();
      } else if (left_border) {
        line.points.push_back(p);
      } else {
        from_start.push_back(p);
      }
    };
    for (std::size_t k = from; k < at; ++k) {
      const Block& block = a_blocks.blocks[k];
      if (!b_passes.any(block.box)) {
        leave();
        continue;
      }
      for (std::size_t i = block.first; i < block.first + block.count; ++i) {
        const LatLon& p = points[i];
        const LatLon& q = points[i + 1 < points.size() ? i + 1 : 0];
        visit(p);
        const float dlat = q.latitude_deg - p.latitude_deg;
        const float dlon = q.longitude_deg - p.longitude_deg;
        if (std::fabs(dlat) + std::fabs(dlon) <= step_deg || std::fabs(dlon) > 180.f) continue;
        const int steps = static_cast<int>(std::ceil(std::hypot(dlat, dlon) / step_deg));
        for (int s = 1; s < steps; ++s) {
          const float t = static_cast<float>(s) / static_cast<float>(steps);
          visit({p.latitude_deg + dlat * t, p.longitude_deg + dlon * t});
        }
      }
    }
    line.points.insert(line.points.end(), from_start.begin(), from_start.end());
    if (!left_border && !from_start.empty()) line.points.push_back(from_start.front()); // all of it
    finish();
  }
  return out;
}

/// The same lines without the points closer than `spacing_deg` to the one
/// before. The ends stay.
[[nodiscard]] std::vector<LatLonRing> thinned(std::span<const LatLonRing> lines,
                                              float spacing_deg) {
  std::vector<LatLonRing> out;
  for (const auto& line : lines) {
    LatLonRing kept;
    for (const LatLon& p : line.points) {
      if (kept.points.empty() ||
          std::hypot(p.latitude_deg - kept.points.back().latitude_deg,
                     p.longitude_deg - kept.points.back().longitude_deg) >= spacing_deg) {
        kept.points.push_back(p);
      }
    }
    if (kept.points.empty()) continue;
    const LatLon& end = line.points.back();
    if (kept.points.back().latitude_deg != end.latitude_deg ||
        kept.points.back().longitude_deg != end.longitude_deg) {
      kept.points.push_back(end);
    }
    if (kept.points.size() >= 2) out.push_back(std::move(kept));
  }
  return out;
}

} // namespace

std::vector<LatLonRing> shared_border(std::span<const LatLonRing> a, std::span<const LatLonRing> b,
                                      float spacing_deg, float gap_deg) {
  auto lines = trace_border(a, OutlineBlocks(a), b, OutlineBlocks(b), gap_deg);
  return spacing_deg > 0.f ? thinned(lines, spacing_deg) : lines;
}

std::shared_ptr<const OutlineBlocks> SharedBorders::blocks_of(const std::string& region) {
  auto& known = blocks_[region];
  if (!known) {
    if (const auto it = outlines_->find(region); it != outlines_->end()) {
      known = std::make_shared<const OutlineBlocks>(it->second);
    }
  }
  return known;
}

const SharedBorders::Level& SharedBorders::level_of(const std::string& a, const std::string& b,
                                                    std::size_t level) {
  static_assert(std::tuple_size_v<Border> == k_details.size());
  Border& border = borders_[a + '|' + b];
  if (border[level]) return *border[level];

  auto made = std::make_unique<Level>();
  if (level == 0) {
    const auto a_blocks = blocks_of(a);
    const auto b_blocks = blocks_of(b);
    if (a_blocks && b_blocks) {
      made->lines = trace_border(outlines_->at(a), *a_blocks, outlines_->at(b), *b_blocks,
                                 k_shared_border_gap_deg);
    }
  } else {
    made->lines = thinned(level_of(a, b, 0).lines, k_details[level].spacing_deg);
  }
  constexpr std::size_t k_stretch_points = 64;
  for (std::size_t l = 0; l < made->lines.size(); ++l) {
    const auto& points = made->lines[l].points;
    // Neighbouring stretches share a point, so the line has no gaps.
    for (std::size_t first = 0; first + 1 < points.size(); first += k_stretch_points) {
      const std::size_t count = std::min(k_stretch_points + 1, points.size() - first);
      Box box;
      for (std::size_t i = first; i < first + count; ++i) box.add(points[i]);
      Stretch s;
      s.line = static_cast<std::uint32_t>(l);
      s.first = static_cast<std::uint32_t>(first);
      s.count = static_cast<std::uint32_t>(count);
      const float lat = 0.5f * (box.south + box.north);
      s.center = lat_lon_to_unit(lat, 0.5f * (box.west + box.east));
      s.radius = 0.5f * k_rad * ((box.north - box.south) + (box.east - box.west) * std::cos(lat * k_rad));
      made->stretches.push_back(s);
    }
  }
  border[level] = std::move(made);
  return *border[level];
}

std::vector<SharedBorders::Line> SharedBorders::in_view(const std::string& a, const std::string& b,
                                                        const GroundView& view) {
  std::size_t detail = k_details.size() - 1;
  while (detail > 0 && view.altitude() <= k_details[detail].above) --detail;
  const Level& level = level_of(a, b, detail);
  std::vector<Line> out;
  const Stretch* before = nullptr;
  for (const Stretch& s : level.stretches) {
    if (!view.may_show(s.center, s.radius)) {
      before = nullptr;
      continue;
    }
    const bool goes_on = before != nullptr && before->line == s.line;
    if (!goes_on) out.emplace_back();
    const auto& points = level.lines[s.line].points;
    for (std::size_t i = s.first + (goes_on ? 1 : 0); i < s.first + s.count; ++i) {
      out.back().emplace_back(points[i].latitude_deg, points[i].longitude_deg);
    }
    before = &s;
  }
  return out;
}

} // namespace gsg::globe
