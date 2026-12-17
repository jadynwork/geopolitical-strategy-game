#include "gsg/ui/line_graph.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>

namespace gsg::ui {

LineGraph layout_line_graph(std::span<const double> samples, Rect plot) {
  LineGraph graph;
  if (samples.empty() || plot.width <= 0 || plot.height <= 0) {
    return graph;
  }

  bool any_finite = false;
  for (const double v : samples) {
    if (!std::isfinite(v)) {
      continue;
    }
    if (!any_finite) {
      graph.min_value = v;
      graph.max_value = v;
      any_finite = true;
    } else {
      graph.min_value = std::min(graph.min_value, v);
      graph.max_value = std::max(graph.max_value, v);
    }
  }

  const int last_x = plot.x + plot.width - 1;
  const int bottom_y = plot.y + plot.height - 1;
  const int mid_y = plot.y + (plot.height - 1) / 2;
  const bool varies = graph.max_value > graph.min_value;
  const std::size_t n = samples.size();

  graph.points.reserve(n);
  for (std::size_t i = 0; i < n; ++i) {
    GraphPoint p;
    if (n == 1) {
      p.x = last_x;
    } else {
      p.x = plot.x + static_cast<int>(
                         (static_cast<std::size_t>(plot.width - 1) * i) /
                         (n - 1));
    }

    const double v = samples[i];
    if (!std::isfinite(v)) {
      p.y = bottom_y;
    } else if (!varies) {
      p.y = mid_y;
    } else {
      // Top of the plot is the maximum, so invert the fraction.
      const double t =
          std::clamp((graph.max_value - v) / (graph.max_value - graph.min_value),
                     0.0, 1.0);
      p.y = plot.y + static_cast<int>(
                         std::lround(t * static_cast<double>(plot.height - 1)));
    }
    graph.points.push_back(p);
  }
  return graph;
}

LabeledSeries make_labeled_series(std::string_view name,
                                  std::span<const double> samples, Rect plot,
                                  int decimals) {
  LabeledSeries out;
  out.graph = layout_line_graph(samples, plot);
  if (samples.empty()) {
    out.caption.assign(name);
    return out;
  }
  const int digits = std::clamp(decimals, 0, 6);
  char range[128];
  std::snprintf(range, sizeof(range), "  lo %.*f  hi %.*f", digits,
                out.graph.min_value, digits, out.graph.max_value);
  out.caption.assign(name);
  out.caption += range;
  return out;
}

}  // namespace gsg::ui
