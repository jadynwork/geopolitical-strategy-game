#include "gsg/text/font.hpp"
#include "gsg/text/raster.hpp"

#include <iostream>
#include <string>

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

void test_glyph_dimensions() {
  using namespace gsg::text;
  expect(k_glyph_width == 5, "glyph width is 5");
  expect(k_glyph_height == 7, "glyph height is 7");
  expect(k_glyph_advance == 6, "glyph advance is 6");

  const auto space = lookup_glyph(' ');
  expect(space.has_value(), "space glyph exists");
  if (space) {
    bool any = false;
    for (auto row : space->rows) {
      any = any || (row != 0);
    }
    expect(!any, "space has empty ink");
  }

  const auto a = lookup_glyph('A');
  expect(a.has_value(), "A glyph exists");
  if (a) {
    expect(static_cast<int>(a->rows.size()) == k_glyph_height,
           "A has 7 rows");
    bool any = false;
    for (auto row : a->rows) {
      any = any || (row != 0);
    }
    expect(any, "A has nonzero ink");
  }

  expect(!lookup_glyph('\n').has_value(), "newline is not printable ASCII");
  expect(!lookup_glyph(static_cast<char>(0x80)).has_value(),
         "high byte is not printable ASCII");
}

void test_measure_short_string() {
  using namespace gsg::text;
  const auto empty = measure("");
  expect(empty.width == 0 && empty.height == 0, "empty string metrics");

  const auto hi = measure("Hi");
  expect(hi.height == k_glyph_height, "Hi height matches glyph height");
  expect(hi.width == 2 * k_glyph_advance, "Hi width is 2 advances");

  const auto hello = measure("Hello");
  expect(hello.width == 5 * k_glyph_advance, "Hello width is 5 advances");
}

void test_rasterize_nonzero_coverage() {
  using namespace gsg::text;
  CoverageBuffer buf(64, 16, 0);
  rasterize("A", buf, 0, 0, 255);

  int nonzero = 0;
  for (auto p : buf.pixels) {
    if (p != 0) {
      ++nonzero;
    }
  }
  expect(nonzero > 0, "rasterized A produces nonzero coverage");

  CoverageBuffer space_buf(64, 16, 0);
  rasterize(" ", space_buf, 0, 0, 255);
  int space_ink = 0;
  for (auto p : space_buf.pixels) {
    if (p != 0) {
      ++space_ink;
    }
  }
  expect(space_ink == 0, "space rasterizes to zero coverage");
}

void test_clipping_stays_inside() {
  using namespace gsg::text;
  constexpr int w = 8;
  constexpr int h = 4;
  CoverageBuffer buf(w, h, 0);

  // Would extend past every edge if unclipped.
  rasterize("####", buf, -3, -2, 200);
  rasterize("Hi", buf, w - 2, h - 2, 200);

  expect(static_cast<int>(buf.pixels.size()) == w * h,
         "buffer size unchanged after clipped rasterize");

  bool in_range = true;
  for (auto p : buf.pixels) {
    if (p != 0 && p != 200) {
      in_range = false;
    }
  }
  expect(in_range, "only intended coverage values written");

  // Guard test: fill a larger pattern conceptually by ensuring we never
  // index out of range (would be UB / ASan). Also verify edge pixels can
  // receive ink when origin is partially on-screen.
  CoverageBuffer edge(4, 4, 0);
  rasterize("A", edge, -2, -2, 255);
  int edge_ink = 0;
  for (auto p : edge.pixels) {
    if (p != 0) {
      ++edge_ink;
    }
  }
  expect(edge_ink > 0, "partially visible glyph still writes in-bounds ink");
  expect(static_cast<int>(edge.pixels.size()) == 16,
         "edge buffer size stays 16");
}

}  // namespace

int main() {
  test_glyph_dimensions();
  test_measure_short_string();
  test_rasterize_nonzero_coverage();
  test_clipping_stays_inside();

  if (g_failed != 0) {
    std::cerr << g_failed << " assertion(s) failed\n";
    return 1;
  }
  std::cout << "all text tests passed\n";
  return 0;
}
