// CPU tests for the tactical map overlay (no fonts needed: the bitmap face
// stands in when no TrueType file is loaded).

#include "gsg/tacmap/overlay.hpp"
#include "gsg/tacmap/panels.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <utility>
#include <vector>

namespace {
int g_failed = 0;
#define EXPECT(cond)                                                          \
  do {                                                                        \
    if (!(cond)) {                                                            \
      std::fprintf(stderr, "%s:%d: expectation failed: %s\n", __FILE__,      \
                   __LINE__, #cond);                                          \
      ++g_failed;                                                             \
    }                                                                         \
  } while (0)

using namespace gsg::tacmap;

int count_changed(const gsg::draw::Image& a, gsg::draw::Rgba bg) {
  int n = 0;
  for (int y = 0; y < a.height(); ++y) {
    for (int x = 0; x < a.width(); ++x) {
      if (a.get(x, y) != bg) ++n;
    }
  }
  return n;
}

void test_fill_is_antialiased_and_clipped() {
  gsg::draw::Image img(40, 40, {0, 0, 0, 255});
  Canvas cv(img);
  cv.fill(Polygon{{-10, -10}, {20.5f, -10}, {20.5f, 20}, {-10, 20}}, {255, 255, 255, 255});
  EXPECT(img.get(5, 5).r == 255);
  EXPECT(img.get(20, 5).r > 100 && img.get(20, 5).r < 160); // half-covered column
  EXPECT(img.get(30, 5).r == 0);
}

void test_alpha_over_transparent_keeps_colour() {
  gsg::draw::Image img(10, 10, {0, 0, 0, 0});
  Canvas cv(img);
  cv.rect({0, 0, 10, 10}, {200, 100, 50, 128});
  const auto p = img.get(5, 5);
  EXPECT(p.r == 200 && p.g == 100 && p.b == 50);
  EXPECT(p.a > 120 && p.a < 136);
}

/// How much of each pixel the contours cover, trying every edge on every
/// sub-row.
std::vector<float> plain_coverage(const std::vector<Polygon>& contours, int w, int h) {
  std::vector<float> out(static_cast<std::size_t>(w * h), 0.f);
  std::vector<std::pair<float, int>> cross;
  for (int s = 0; s < h * 4; ++s) {
    const float y = (static_cast<float>(s) + 0.5f) / 4.f;
    cross.clear();
    for (const auto& c : contours) {
      for (std::size_t i = 0; i < c.size(); ++i) {
        const Pt a = c[i];
        const Pt b = c[(i + 1) % c.size()];
        if ((a.y <= y) == (b.y <= y)) continue;
        cross.push_back({a.x + (b.x - a.x) * (y - a.y) / (b.y - a.y), a.y < b.y ? 1 : -1});
      }
    }
    std::sort(cross.begin(), cross.end());
    int wind = 0;
    for (std::size_t i = 0; i + 1 < cross.size(); ++i) {
      wind += cross[i].second;
      if (wind == 0) continue;
      for (int x = 0; x < w; ++x) {
        const float from = std::max(cross[i].first, static_cast<float>(x));
        const float to = std::min(cross[i + 1].first, static_cast<float>(x + 1));
        if (to > from) out[static_cast<std::size_t>(s / 4 * w + x)] += (to - from) / 4.f;
      }
    }
  }
  return out;
}

void test_fill_matches_a_plain_scan() {
  constexpr int w = 150;
  constexpr int h = 110;
  std::mt19937 random(11);
  const auto between = [&](float lo, float hi) {
    return std::uniform_real_distribution<float>(lo, hi)(random);
  };
  const auto blob = [&](Pt c, float r, int n) {
    Polygon p;
    for (int i = 0; i < n; ++i) {
      const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(n);
      const float reach = r * between(0.4f, 1.f);
      p.push_back({c.x + reach * std::cos(a), c.y + reach * std::sin(a)});
    }
    return p;
  };
  int worst = 0;
  for (int k = 0; k < 120; ++k) {
    std::vector<Polygon> contours;
    if (k % 3 == 0) {
      // One ragged outline, often running far off the image, with a hole.
      const Pt c{between(-40.f, 190.f), between(-40.f, 150.f)};
      contours.push_back(blob(c, between(20.f, 400.f), 300));
      contours.push_back(blob(c, between(5.f, 60.f), 40));
      std::reverse(contours.back().begin(), contours.back().end());
    } else if (k % 3 == 1) {
      // Many small ones over one another, some of them out of the image.
      for (int i = 0; i < 80; ++i) {
        contours.push_back(blob({between(-60.f, 210.f), between(-60.f, 170.f)}, between(0.5f, 14.f), 9));
      }
    } else {
      // Lines all over the place.
      Polygon p;
      for (int i = 0; i < 25; ++i) p.push_back({between(-300.f, 450.f), between(-300.f, 400.f)});
      contours.push_back(p);
    }
    gsg::draw::Image img(w, h, {0, 0, 0, 255});
    Canvas(img).fill(contours, {255, 255, 255, 255});
    const auto covered = plain_coverage(contours, w, h);
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        const float v = std::min(1.f, covered[static_cast<std::size_t>(y * w + x)]);
        worst = std::max(worst, std::abs(static_cast<int>(img.get(x, y).r) -
                                         static_cast<int>(std::lround(v * 255.f))));
      }
    }
  }
  EXPECT(worst <= 1);
}

void test_glow_fades_away_from_the_line() {
  gsg::draw::Image img(160, 60, {0, 0, 0, 255});
  Canvas cv(img);
  // Points on the way and the same point twice do not make it brighter.
  cv.glow_stroke({{20, 30}, {60, 30}, {60, 30}, {90, 30}, {140, 30}}, 3.f, {255, 255, 255, 255}, 8.f);
  const int middle = img.get(75, 30).r;
  EXPECT(middle > 100 && middle < 130);
  for (int x = 30; x < 130; ++x) EXPECT(img.get(x, 30).r == middle);
  for (int y = 30; y < 50; ++y) {
    EXPECT(img.get(75, y + 1).r <= img.get(75, y).r);
    EXPECT(img.get(75, y).r == img.get(75, 59 - y).r);
  }
  EXPECT(img.get(75, 37).r > 0 && img.get(75, 41).r == 0);
  EXPECT(img.get(12, 30).r > 0 && img.get(9, 30).r == 0); // round ends
  // The far side of a closed line glows too, and lines off the image do not
  // wrap around.
  gsg::draw::Image open(100, 100, {0, 0, 0, 0});
  gsg::draw::Image closed(100, 100, {0, 0, 0, 0});
  const std::vector<Pt> corner{{20, 20}, {80, 20}, {80, 80}, {-500, 80}};
  Canvas(open).glow_stroke(corner, 2.f, {200, 80, 80, 255}, 6.f);
  Canvas(closed).glow_stroke(corner, 2.f, {200, 80, 80, 255}, 6.f, true);
  EXPECT(open.get(50, 20).a > 0 && open.get(10, 80).a > 0 && open.get(50, 50).a == 0);
  EXPECT(open.get(3, 22).a == 0 && closed.get(3, 22).a > 0);
}

void test_dashed_line_has_gaps() {
  gsg::draw::Image img(200, 20, {0, 0, 0, 255});
  Canvas cv(img);
  cv.dashed({{0, 10}, {200, 10}}, 4.f, 20.f, 20.f, {255, 255, 255, 255});
  EXPECT(img.get(10, 10).r == 255);
  EXPECT(img.get(30, 10).r == 0);
  EXPECT(img.get(50, 10).r == 255);
}

void test_overlay_draws_and_returns_hits() {
  gsg::draw::Image img(800, 600, {0, 0, 0, 0});
  OverlayScene s;
  CompanyMarker m;
  m.id = 7;
  m.ground = {400, 400};
  m.title = "1st Armored Company";
  m.men = 102;
  m.strength01 = 0.8f;
  m.glyph = Glyph::Armored;
  m.miniature = Miniature::Tank;
  s.companies.push_back(m);
  CompanyMarker e = m;
  e.id = 8;
  e.side = Side::Enemy;
  e.ground = {410, 405}; // overlapping: must be nudged
  s.companies.push_back(e);
  MovePath p;
  p.selected = true;
  p.points = {{100, 100}, {300, 200}, {400, 400}};
  s.paths.push_back(p);
  const auto hits = paint_overlay(img, s);
  EXPECT(hits.size() == 2);
  EXPECT(!hits[0].rect.overlaps(hits[1].rect));
  EXPECT(count_changed(img, {0, 0, 0, 0}) > 2000);
}

void test_needs_rest_marks_the_badge() {
  auto paint = [](bool tired, float detail) {
    gsg::draw::Image img(800, 600, {0, 0, 0, 0});
    OverlayScene s;
    s.detail = detail;
    CompanyMarker m;
    m.ground = {400, 400};
    m.title = "1st Armored Company";
    m.needs_rest = tired;
    s.companies.push_back(m);
    (void)paint_overlay(img, s);
    return img;
  };
  for (const float detail : {0.2f, 1.f}) {
    const auto fresh = paint(false, detail);
    const auto tired = paint(true, detail);
    EXPECT(!std::equal(fresh.bytes().begin(), fresh.bytes().end(), tired.bytes().begin()));
  }
}

void test_names_show_only_when_lit() {
  auto badge = [](bool selected, bool hovered) {
    gsg::draw::Image img(800, 600, {0, 0, 0, 0});
    OverlayScene s;
    CompanyMarker m;
    m.ground = {400, 400};
    m.title = "1st Armored Company";
    m.status = "Moving to Kidal, 3 days";
    m.men = 102;
    m.selected = selected;
    m.hovered = hovered;
    s.companies.push_back(m);
    return paint_overlay(img, s).front().rect;
  };
  const auto plain = badge(false, false);
  EXPECT(badge(true, false).w > plain.w + 40.f);
  EXPECT(badge(false, true).w > plain.w + 40.f);
}

void test_panels_return_buttons() {
  gsg::draw::Image img(1000, 900, {0, 0, 0, 255});
  BattlePanelView v;
  v.title = "Defend Gao";
  v.verdict = "Even fight";
  v.stake = "Win to keep Gao";
  const RectF area{500, 20, 460, battle_panel_height(v)};
  const auto hits = paint_battle_panel(img, area, v);
  EXPECT(hits.size() == 2);
  EXPECT(hits[0].id == k_button_fight && hits[1].id == k_button_auto);
  EXPECT(hits[1].rect.y > hits[0].rect.y);
  EXPECT(hits[1].rect.y + hits[1].rect.h < area.y + area.h);

  BuildPanelView card;
  card.title = "Raise a company";
  BuildRow row;
  row.name = "Rifles";
  row.count = 0;
  row.minus_id = 10;
  row.minus_enabled = false;
  row.plus_id = 11;
  row.attack01 = 0.5f;
  row.defense01 = 0.5f;
  card.rows.push_back(row);
  card.tiles = {{"30", "men"}};
  card.action = "Raise";
  card.action_id = 99;
  card.action_note = "Then $3M a year to keep";
  const float h = build_panel_height(card);
  const auto c = paint_build_panel(img, {20, 20, 380, h}, card);
  // The disabled minus gives no hit.
  EXPECT(c.size() == 2);
  EXPECT(c[0].id == 11 && c[1].id == 99);
  EXPECT(c[1].rect.y + c[1].rect.h < 20.f + h);
}

void test_unit_bar_fits_720p() {
  gsg::draw::Image img(1280, 720, {0, 0, 0, 255});
  UnitBarView v;
  v.unit = UnitSummary{};
  for (int i = 0; i < 7; ++i) v.buttons.push_back({100 + i, Glyph::Move, "Reinforce", "M", false});
  const auto r = unit_bar_rect(v, 1280.f, 720.f);
  EXPECT(r.x >= 0.f && r.x + r.w <= 1280.f);
  const auto hits = paint_unit_bar(img, v);
  EXPECT(hits.size() == 7);
  for (const auto& h : hits) EXPECT(h.rect.x >= r.x && h.rect.x + h.rect.w <= r.x + r.w);
}

} // namespace

int main() {
  test_fill_is_antialiased_and_clipped();
  test_alpha_over_transparent_keeps_colour();
  test_fill_matches_a_plain_scan();
  test_glow_fades_away_from_the_line();
  test_dashed_line_has_gaps();
  test_overlay_draws_and_returns_hits();
  test_needs_rest_marks_the_badge();
  test_panels_return_buttons();
  test_names_show_only_when_lit();
  test_unit_bar_fits_720p();
  if (g_failed) {
    std::fprintf(stderr, "%d expectation(s) failed\n", g_failed);
    return 1;
  }
  std::puts("tacmap tests passed");
  return 0;
}
