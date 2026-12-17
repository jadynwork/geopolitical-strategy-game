#pragma once

#include "gsg/ui/types.hpp"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gsg::ui {

/// Pixel position of one sample on a line graph.
struct GraphPoint {
  int x = 0;
  int y = 0;
};

/// Pure geometry for a line graph over `plot`. Nothing is drawn here.
struct LineGraph {
  /// One point per sample, oldest first. Left edge is the oldest sample and
  /// right edge the newest. Empty when there are no samples or `plot` has no
  /// area.
  std::vector<GraphPoint> points;
  /// Range of the finite samples, for axis captions. 0 when there are none.
  double min_value = 0.0;
  double max_value = 0.0;
};

/// Map `samples` (oldest first) into `plot` (inclusive pixel edges).
///
/// - One sample: placed at the right edge, vertically centred.
/// - Constant series (min == max): every point at the vertical centre.
/// - Non-finite samples (NaN, inf): placed on the bottom edge and left out of
///   the min/max range.
/// - A 1px-wide or 1px-tall `plot` collapses that axis to one pixel. Nothing
///   divides by zero.
[[nodiscard]] LineGraph layout_line_graph(std::span<const double> samples,
                                          Rect plot);

/// A metric's panel caption and its line graph, from one call.
struct LabeledSeries {
  /// `name` alone when there are no samples. Otherwise `name` followed by the
  /// low and high of the samples, each with `decimals` digits after the point,
  /// for example "Treasury  lo 90.0  hi 112.5".
  std::string caption;
  LineGraph graph;
};

/// Caption and geometry for one metric's samples (oldest first) in `plot`.
/// `decimals` is clamped to 0..6. Pure: nothing is drawn or allocated beyond
/// the returned strings and points.
[[nodiscard]] LabeledSeries make_labeled_series(std::string_view name,
                                                std::span<const double> samples,
                                                Rect plot, int decimals);

}  // namespace gsg::ui
