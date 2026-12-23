#include "gsg/text/font.hpp"
#include "gsg/text/icons.hpp"
#include "gsg/text/raster.hpp"
#include "gsg/text/utf8.hpp"

#include <iostream>
#include <string_view>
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

int glyph_hamming(char a, char b) {
  const auto ga = gsg::text::lookup_glyph(a);
  const auto gb = gsg::text::lookup_glyph(b);
  if (!ga || !gb) {
    return -1;
  }
  int diff = 0;
  for (int row = 0; row < gsg::text::k_glyph_height; ++row) {
    const unsigned bits =
        static_cast<unsigned>(ga->rows[static_cast<std::size_t>(row)]) ^
        static_cast<unsigned>(gb->rows[static_cast<std::size_t>(row)]);
    for (int bit = 0; bit < gsg::text::k_glyph_width; ++bit) {
      if ((bits & (1u << bit)) != 0) {
        ++diff;
      }
    }
  }
  return diff;
}

void test_d_and_g_are_not_zero() {
  expect(glyph_hamming('D', '0') >= 8, "D differs from 0 by at least 8 pixels");
  expect(glyph_hamming('G', '0') >= 5, "G differs from 0");
  expect(glyph_hamming('D', 'O') >= 6, "D differs from O");
  expect(glyph_hamming('G', 'O') >= 4, "G differs from O");

  const auto g = gsg::text::lookup_glyph('G');
  expect(g.has_value(), "G glyph exists");
  if (g) {
    // Rows 1 and 2 (0-based) leave the right two columns empty.
    const unsigned open = static_cast<unsigned>(g->rows[1]) |
                          static_cast<unsigned>(g->rows[2]);
    expect((open & 0x03) == 0, "G stays open on the upper right");
    expect((static_cast<unsigned>(g->rows[3]) & 0x01) != 0,
           "G has a spur on the right");
  }
}

bool same_ink(const gsg::text::CoverageBuffer& a,
              const gsg::text::CoverageBuffer& b) {
  return a.width == b.width && a.height == b.height && a.pixels == b.pixels;
}

gsg::text::CoverageBuffer render(std::string_view text) {
  const auto m = gsg::text::measure(text);
  gsg::text::CoverageBuffer buf(m.width > 0 ? m.width : 1, gsg::text::k_glyph_height, 0);
  gsg::text::rasterize(text, buf, 0, 0, 255);
  return buf;
}

void test_utf8_decode() {
  using namespace gsg::text;
  const std::string name = "Jo\xC3\xA3o Louren\xC3\xA7o";  // João Lourenço
  expect(codepoint_count(name) == 13, "João Lourenço is 13 code points");
  std::size_t pos = 2;
  expect(next_codepoint(name, pos) == U'\u00E3' && pos == 4, "decodes ã as one code point");

  const std::string three = "\xE2\x80\x94";  // em dash
  pos = 0;
  expect(next_codepoint(three, pos) == U'\u2014' && pos == 3, "decodes 3-byte sequence");
  const std::string four = "\xF0\x9F\x8C\x8D";  // U+1F30D
  pos = 0;
  expect(next_codepoint(four, pos) == U'\U0001F30D' && pos == 4, "decodes 4-byte sequence");

  // Ill-formed input: one replacement per bad byte, never a skipped good byte.
  const std::string stray = "a\x80" "b";
  expect(codepoint_count(stray) == 3, "stray continuation byte is one cell");
  const std::string truncated = "\xC3";
  pos = 0;
  expect(next_codepoint(truncated, pos) == k_replacement_char && pos == 1,
         "truncated sequence at end is replaced");
  const std::string cut = "\xC3" "A";
  expect(codepoint_count(cut) == 2, "truncated sequence keeps the next ASCII byte");
  const std::string overlong = "\xC0\xAF";
  pos = 0;
  expect(next_codepoint(overlong, pos) == k_replacement_char, "overlong form is rejected");
  const std::string surrogate = "\xED\xA0\x80";
  pos = 0;
  expect(next_codepoint(surrogate, pos) == k_replacement_char, "UTF-16 surrogate is rejected");
}

void test_prefix_bytes_never_splits() {
  using namespace gsg::text;
  const std::string name = "Jo\xC3\xA3o";  // João: 4 code points, 5 bytes
  expect(prefix_bytes(name, 3) == 4, "prefix of 3 code points keeps whole ã");
  expect(prefix_bytes(name, 2) == 2, "prefix of 2 code points stops before ã");
  expect(prefix_bytes(name, 99) == name.size(), "long limit keeps whole string");
}

void test_to_upper_keeps_accents() {
  using namespace gsg::text;
  expect(to_upper("Sk\xC3\xA5ne l\xC3\xA4n") == "SK\xC3\x85NE L\xC3\x84N", "Skåne län -> SKÅNE LÄN");
  expect(to_upper("\xC5\x82\xC3\xB3" "dzkie") == "\xC5\x81\xC3\x93" "DZKIE", "łódzkie -> ŁÓDZKIE");
  expect(to_upper("Kyiv Oblast") == "KYIV OBLAST", "ASCII upper-cases");
  expect(to_upper("\xC3\xB7") == "\xC3\xB7", "division sign stays");
}

void test_accented_names_render_as_letters() {
  using namespace gsg::text;
  const std::string utf8 = "Jo\xC3\xA3o Louren\xC3\xA7o";
  expect(measure(utf8).width == measure("Joao Lourenco").width,
         "accented name measures one cell per letter");
  expect(same_ink(render(utf8), render("Joao Lourenco")),
         "João Lourenço draws with base letters, not missing boxes");
  expect(same_ink(render("\xC5\xBD" "eljka"), render("Zeljka")), "Ž draws as Z");
  expect(same_ink(render("\xC3\x89variste"), render("Evariste")), "É draws as E");
  expect(same_ink(render("a\xE2\x80\x94" "b"), render("a-b")), "em dash draws as -");

  const auto missing = glyph_or_missing('\x01');
  const auto emoji = glyph_for_codepoint(U'\U0001F30D');
  expect(emoji.rows == missing.rows, "unsupported code point draws one missing box");
  expect(measure("\xF0\x9F\x8C\x8D").width == k_glyph_advance,
         "4-byte code point takes one advance");
}

void test_truetype_face() {
  using namespace gsg::text;
  expect(!load_font_file("does/not/exist.ttf"), "missing font file is rejected");
  expect(!truetype_enabled(), "bitmap face stays active after a failed load");
  expect(measure("Hi").width == 2 * k_glyph_advance, "bitmap measure unchanged");

  if (!load_font_file(GSG_TEXT_TEST_FONT)) {
    std::cout << "skip: TrueType tests (font not found at " << GSG_TEXT_TEST_FONT << ")\n";
    return;
  }
  expect(truetype_enabled(), "TrueType face loads from data/fonts");
  expect(cell_height() > k_glyph_height, "TrueType line box is taller than the bitmap cell");
  expect(cell_advance() > 0, "TrueType average advance is positive");

  const auto hi = measure("Hi");
  expect(hi.height == cell_height(), "measure height is the line box");
  expect(hi.width > 0 && hi.width < 2 * k_glyph_advance * 2, "Hi has a proportional width");
  expect(measure("iiii").width < measure("MMMM").width, "i is narrower than M");
  expect(measure("").width == 0, "empty string measures zero");

  const auto ink_a = render("Hello");
  int nonzero = 0;
  for (auto v : ink_a.pixels) {
    nonzero += v != 0;
  }
  expect(nonzero > 20, "TrueType Hello draws ink");
  expect(!same_ink(render("Joao"), render("Jo\xC3\xA3o")), "accent adds ink above the base letter");
  expect(measure("ab").width > measure("a").width, "longer text measures wider");

  CoverageBuffer small(4, 4, 0);
  rasterize("W", small, -2, -2, 255);
  expect(small.width == 4 && small.height == 4, "clipped TrueType rasterize keeps size");
}

int ink_count_of(const gsg::text::CoverageBuffer& buf) {
  int n = 0;
  for (auto v : buf.pixels) {
    n += v != 0;
  }
  return n;
}

void test_icon_face() {
  using namespace gsg::text;
  const Icon coins = Icon::Coins;
  const Icon factory = Icon::Factory;

  expect(!load_icon_font_file("does/not/exist.ttf"), "missing icon file is rejected");
  expect(!icon_font_enabled(), "icons stay off after a failed load");
  expect(measure_icon(coins, 16).width == 16 && measure_icon(coins, 16).height == 16,
         "without the icon face, measure keeps the em box");
  CoverageBuffer none(16, 16, 0);
  rasterize_icon(coins, 16, none, 0, 0);
  expect(ink_count_of(none) == 0, "without the icon face, nothing is drawn");

  if (!load_icon_font_file(GSG_TEXT_TEST_ICON_FONT)) {
    std::cout << "skip: icon tests (font not found at " << GSG_TEXT_TEST_ICON_FONT << ")\n";
    return;
  }
  expect(icon_font_enabled(), "icon subset loads from data/fonts");

  const Icon all[] = {Icon::Factory,      Icon::Coins,        Icon::Users,
                      Icon::Shield,       Icon::Cash,         Icon::Flag,
                      Icon::Scale,        Icon::Flame,        Icon::GasStation,
                      Icon::Package,      Icon::ArrowsExchange, Icon::TrendingUp,
                      Icon::TrendingDown, Icon::AlertTriangle, Icon::Target,
                      Icon::Tank,         Icon::Truck,        Icon::Squad,
                      Icon::Binoculars,   Icon::Crosshair,    Icon::Rocket,
                      Icon::School,       Icon::Certificate,  Icon::Lock,
                      Icon::Bread,        Icon::Store,        Icon::Clock};
  bool all_ink = true;
  bool all_sized = true;
  for (const Icon icon : all) {
    CoverageBuffer buf(16, 16, 0);
    rasterize_icon(icon, 16, buf, 0, 0);
    const int ink = ink_count_of(buf);
    all_ink = all_ink && ink > 20 && ink < 16 * 16;
    const TextMetrics m = measure_icon(icon, 16);
    all_sized = all_sized && m.height == 16 && m.width > 0;
  }
  expect(all_ink, "every listed icon draws ink inside a 16px box");
  expect(all_sized, "every listed icon measures 16px tall with a positive advance");

  CoverageBuffer a(16, 16, 0);
  CoverageBuffer b(16, 16, 0);
  rasterize_icon(coins, 16, a, 0, 0);
  rasterize_icon(factory, 16, b, 0, 0);
  expect(!same_ink(a, b), "different icons draw different shapes");

  CoverageBuffer big(32, 32, 0);
  rasterize_icon(coins, 16, big, 8, 8);
  int outside = 0;
  for (int y = 0; y < 32; ++y) {
    for (int x = 0; x < 32; ++x) {
      if ((x < 8 || y < 8 || x >= 24 || y >= 24) && big.at(x, y) != 0) {
        ++outside;
      }
    }
  }
  expect(outside == 0 && ink_count_of(big) > 20, "icon at (8,8) stays inside its 16px box");

  CoverageBuffer small(4, 4, 0);
  rasterize_icon(coins, 16, small, -6, -6);
  expect(small.width == 4 && small.height == 4, "clipped icon rasterize keeps size");

  // The text face is separate and still works after the icon face loads.
  if (truetype_enabled()) {
    expect(measure("Hi").width > 0, "text face still measures after icons load");
  }
}

void test_sized_text() {
  using namespace gsg::text;
  if (!truetype_enabled()) {
    std::cout << "skip: sized TrueType tests (no TrueType face)\n";
    return;
  }
  expect(cell_height(0) == cell_height(), "size 0 means the default line box");
  expect(cell_height(26) > cell_height() * 3 / 2, "a 26px line box is clearly taller than the default");
  expect(measure("Hello", 0).width == measure("Hello").width, "size 0 measures the default width");
  expect(measure("Hello", 26).width > measure("Hello").width * 3 / 2,
         "a 26px string measures wider than the default");
  expect(measure("", 26).width == 0, "empty string measures zero at any size");

  CoverageBuffer small_buf(120, 60, 0);
  rasterize("Hi", small_buf, 0, 0, 255);
  CoverageBuffer big_buf(120, 60, 0);
  rasterize("Hi", big_buf, 0, 0, 255, 26);
  expect(ink_count_of(big_buf) > ink_count_of(small_buf) * 2,
         "26px text puts more ink on the page than default text");

  CoverageBuffer clipped(4, 4, 0);
  rasterize("Wg", clipped, -3, -3, 255, 26);
  expect(clipped.width == 4 && clipped.height == 4, "clipped sized rasterize keeps size");
}

}  // namespace

int main() {
  test_glyph_dimensions();
  test_measure_short_string();
  test_rasterize_nonzero_coverage();
  test_clipping_stays_inside();
  test_d_and_g_are_not_zero();
  test_utf8_decode();
  test_prefix_bytes_never_splits();
  test_to_upper_keeps_accents();
  test_accented_names_render_as_letters();
  test_truetype_face();
  test_icon_face();
  test_sized_text();

  if (g_failed != 0) {
    std::cerr << g_failed << " assertion(s) failed\n";
    return 1;
  }
  std::cout << "all text tests passed\n";
  return 0;
}
