#include "gsg/ui/line_graph.hpp"
#include "gsg/ui/sample_history.hpp"

#include <cstddef>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace {

int g_failed = 0;

void expect(bool cond, const std::string& label) {
  if (!cond) {
    std::cerr << "FAIL: " << label << '\n';
    ++g_failed;
  } else {
    std::cout << "ok: " << label << '\n';
  }
}

[[nodiscard]] bool same_values(const std::vector<double>& got,
                               const std::vector<double>& want) {
  return got == want;
}

void test_history_starts_empty() {
  gsg::ui::SampleHistory h(5);
  expect(h.capacity() == 5, "capacity as requested");
  expect(h.size() == 0 && h.empty(), "new history is empty");
  expect(!h.at(0).has_value(), "at(0) empty on new history");
  expect(h.oldest_to_newest().empty(), "oldest_to_newest empty on new history");
}

void test_history_partial_fill_in_order() {
  gsg::ui::SampleHistory h(5);
  h.push(1.0);
  h.push(2.0);
  h.push(3.0);
  expect(h.size() == 3 && !h.empty(), "size counts pushes below capacity");
  expect(same_values(h.oldest_to_newest(), {1.0, 2.0, 3.0}),
         "partial fill reads oldest to newest");
  expect(h.at(0) == 1.0 && h.at(2) == 3.0, "at() indexes oldest first");
  expect(!h.at(3).has_value(), "at(size) is empty");
}

void test_history_exact_capacity() {
  gsg::ui::SampleHistory h(3);
  h.push(1.0);
  h.push(2.0);
  h.push(3.0);
  expect(h.size() == 3, "full at exact capacity");
  expect(same_values(h.oldest_to_newest(), {1.0, 2.0, 3.0}),
         "exact capacity keeps every sample in order");
}

void test_history_wraps_and_drops_oldest() {
  gsg::ui::SampleHistory h(5);
  for (int i = 1; i <= 7; ++i) {
    h.push(static_cast<double>(i));
  }
  expect(h.size() == 5, "size stays at capacity after overflow");
  expect(h.capacity() == 5, "capacity unchanged after overflow");
  expect(same_values(h.oldest_to_newest(), {3.0, 4.0, 5.0, 6.0, 7.0}),
         "overflow keeps the newest five, oldest first");
  expect(h.at(0) == 3.0 && h.at(4) == 7.0, "at() follows the wrapped order");
  expect(!h.at(5).has_value(), "at(capacity) is empty when full");
}

void test_history_many_wraps() {
  gsg::ui::SampleHistory h(4);
  for (int i = 0; i < 103; ++i) {
    h.push(static_cast<double>(i));
  }
  expect(same_values(h.oldest_to_newest(), {99.0, 100.0, 101.0, 102.0}),
         "after many wraps the last four remain in order");
}

void test_history_zero_capacity_raised_to_one() {
  gsg::ui::SampleHistory h(0);
  expect(h.capacity() == 1, "capacity 0 is raised to 1");
  h.push(1.0);
  h.push(2.0);
  expect(same_values(h.oldest_to_newest(), {2.0}),
         "capacity 1 keeps only the newest sample");
}

void test_history_clear_restarts() {
  gsg::ui::SampleHistory h(3);
  h.push(1.0);
  h.push(2.0);
  h.push(3.0);
  h.push(4.0);
  h.clear();
  expect(h.size() == 0 && h.empty(), "clear empties the history");
  expect(h.capacity() == 3, "clear keeps capacity");
  h.push(9.0);
  expect(same_values(h.oldest_to_newest(), {9.0}),
         "pushes after clear start a fresh series");
}

void test_graph_empty_inputs() {
  const gsg::ui::LineGraph none =
      gsg::ui::layout_line_graph(std::vector<double>{}, {0, 0, 100, 50});
  expect(none.points.empty(), "no samples gives no points");

  const std::vector<double> one{1.0, 2.0};
  expect(gsg::ui::layout_line_graph(one, {0, 0, 0, 50}).points.empty(),
         "zero-width plot gives no points");
  expect(gsg::ui::layout_line_graph(one, {0, 0, 100, 0}).points.empty(),
         "zero-height plot gives no points");
  expect(gsg::ui::layout_line_graph(one, {0, 0, -5, 50}).points.empty(),
         "negative-width plot gives no points");
}

void test_graph_single_point() {
  const std::vector<double> one{42.0};
  const gsg::ui::Rect plot{10, 20, 100, 41};
  const auto g = gsg::ui::layout_line_graph(one, plot);
  expect(g.points.size() == 1, "one sample gives one point");
  expect(g.points[0].x == plot.x + plot.width - 1,
         "single point sits on the right (newest) edge");
  expect(g.points[0].y == plot.y + 20, "single point is vertically centred");
  expect(g.min_value == 42.0 && g.max_value == 42.0,
         "single sample range is the sample");
}

void test_graph_constant_series_no_divide() {
  const std::vector<double> flat{5.0, 5.0, 5.0, 5.0};
  const gsg::ui::Rect plot{0, 0, 100, 51};
  const auto g = gsg::ui::layout_line_graph(flat, plot);
  expect(g.points.size() == 4, "constant series keeps every sample");
  bool same_y = true;
  for (const auto& p : g.points) {
    same_y = same_y && p.y == 25;
  }
  expect(same_y, "constant series sits at the vertical centre");
  expect(g.points.front().x == 0 && g.points.back().x == 99,
         "constant series still spans left to right");
  expect(g.min_value == 5.0 && g.max_value == 5.0,
         "constant series range is that value");

  const std::vector<double> zeros{0.0, 0.0};
  const auto z = gsg::ui::layout_line_graph(zeros, plot);
  expect(z.points.size() == 2 && z.points[0].y == 25,
         "constant zero series is also centred");
}

void test_graph_min_max_mapping() {
  const std::vector<double> rise{0.0, 10.0};
  const gsg::ui::Rect plot{4, 8, 101, 51};
  const auto g = gsg::ui::layout_line_graph(rise, plot);
  expect(g.points.size() == 2, "two samples give two points");
  expect(g.points[0].x == 4 && g.points[1].x == 104,
         "two points fill the left and right edges");
  expect(g.points[0].y == 8 + 50, "minimum sits on the bottom edge");
  expect(g.points[1].y == 8, "maximum sits on the top edge");
  expect(g.min_value == 0.0 && g.max_value == 10.0, "range reported");
}

void test_graph_x_monotonic_and_in_bounds() {
  std::vector<double> series;
  for (int i = 0; i < 365; ++i) {
    series.push_back(static_cast<double>((i * 37) % 101));
  }
  const gsg::ui::Rect plot{12, 30, 300, 90};
  const auto g = gsg::ui::layout_line_graph(series, plot);
  expect(g.points.size() == series.size(), "one point per sample");

  bool monotonic = true;
  bool in_bounds = true;
  for (std::size_t i = 0; i < g.points.size(); ++i) {
    const auto& p = g.points[i];
    in_bounds = in_bounds && plot.contains(p.x, p.y);
    if (i > 0) {
      monotonic = monotonic && g.points[i - 1].x <= p.x;
    }
  }
  expect(monotonic, "x never decreases from oldest to newest");
  expect(in_bounds, "every point lies inside the plot rectangle");
  expect(g.points.front().x == plot.x && g.points.back().x == plot.x + 299,
         "first and last x are the plot edges");
}

void test_graph_one_pixel_plot_no_divide() {
  const std::vector<double> series{1.0, 9.0, 4.0};
  const gsg::ui::Rect tall{3, 7, 1, 40};
  const auto a = gsg::ui::layout_line_graph(series, tall);
  expect(a.points.size() == 3, "1px-wide plot keeps all points");
  expect(a.points[0].x == 3 && a.points[2].x == 3,
         "1px-wide plot puts every x on the single column");
  // Plot rows 7..46. Values 1, 9, 4 map to the bottom, top, and 5/8 of the
  // way down (lround(0.625 * 39) = 24).
  expect(a.points[0].y == 46 && a.points[1].y == 7 && a.points[2].y == 31,
         "1px-wide plot still maps values vertically");

  const gsg::ui::Rect wide{3, 7, 80, 1};
  const auto b = gsg::ui::layout_line_graph(series, wide);
  expect(b.points.size() == 3 && b.points[0].y == 7 && b.points[1].y == 7,
         "1px-tall plot collapses every point onto one row");
}

void test_graph_non_finite_samples() {
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();
  const std::vector<double> series{1.0, nan, 3.0, inf};
  const gsg::ui::Rect plot{0, 0, 40, 21};
  const auto g = gsg::ui::layout_line_graph(series, plot);
  expect(g.min_value == 1.0 && g.max_value == 3.0,
         "NaN and inf are left out of the range");
  expect(g.points.size() == 4, "non-finite samples keep their slot");
  expect(g.points[1].y == 20 && g.points[3].y == 20,
         "non-finite samples sit on the bottom edge");
  expect(g.points[0].y == 20 && g.points[2].y == 0,
         "finite samples still map against the finite range");

  const std::vector<double> all_nan{nan, nan};
  const auto n = gsg::ui::layout_line_graph(all_nan, plot);
  expect(n.points.size() == 2 && n.points[0].y == 20 && n.min_value == 0.0,
         "all-NaN series draws on the bottom edge with a zero range");
}

void test_labeled_empty_series() {
  const auto s = gsg::ui::make_labeled_series("Population", {},
                                              {0, 0, 100, 50}, 0);
  expect(s.caption == "Population", "empty series captions the name alone");
  expect(s.graph.points.empty(), "empty series has no points");
  expect(s.graph.min_value == 0.0 && s.graph.max_value == 0.0,
         "empty series has zero range");
}

void test_labeled_single_point_series() {
  const std::vector<double> one{0.25};
  const auto s = gsg::ui::make_labeled_series("Approval", one,
                                              {0, 0, 100, 41}, 3);
  expect(s.caption == "Approval  lo 0.250  hi 0.250",
         "single point caption shows the sample as both low and high");
  expect(s.graph.points.size() == 1, "single point series has one point");
  expect(s.graph.points[0].x == 99, "single point sits on the newest edge");
}

void test_labeled_constant_series() {
  const std::vector<double> flat{7.0, 7.0, 7.0};
  const gsg::ui::Rect plot{0, 10, 100, 41};
  const auto s = gsg::ui::make_labeled_series("Budget balance", flat, plot, 1);
  expect(s.caption == "Budget balance  lo 7.0  hi 7.0",
         "constant series caption has equal low and high");
  expect(s.graph.points.size() == 3, "constant series keeps every point");
  bool all_mid = true;
  for (const auto& p : s.graph.points) {
    all_mid = all_mid && p.y == plot.y + 20;
  }
  expect(all_mid, "constant series is drawn on the vertical centre");
}

void test_labeled_range_and_decimals() {
  const std::vector<double> v{-2.5, 10.0, 4.0};
  const auto s = gsg::ui::make_labeled_series("Treasury", v, {0, 0, 50, 20}, 2);
  expect(s.caption == "Treasury  lo -2.50  hi 10.00",
         "caption reports the finite low and high with two decimals");
  const auto clamped =
      gsg::ui::make_labeled_series("X", v, {0, 0, 50, 20}, 99);
  expect(clamped.caption == "X  lo -2.500000  hi 10.000000",
         "decimals above 6 are clamped to 6");
}

}  // namespace

int main() {
  test_history_starts_empty();
  test_history_partial_fill_in_order();
  test_history_exact_capacity();
  test_history_wraps_and_drops_oldest();
  test_history_many_wraps();
  test_history_zero_capacity_raised_to_one();
  test_history_clear_restarts();
  test_graph_empty_inputs();
  test_graph_single_point();
  test_graph_constant_series_no_divide();
  test_graph_min_max_mapping();
  test_graph_x_monotonic_and_in_bounds();
  test_graph_one_pixel_plot_no_divide();
  test_graph_non_finite_samples();
  test_labeled_empty_series();
  test_labeled_single_point_series();
  test_labeled_constant_series();
  test_labeled_range_and_decimals();

  if (g_failed != 0) {
    std::cerr << g_failed << " assertion(s) failed\n";
    return 1;
  }
  std::cout << "all graph tests passed\n";
  return 0;
}
