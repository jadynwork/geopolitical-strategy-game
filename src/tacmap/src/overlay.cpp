#include "gsg/tacmap/overlay.hpp"

#include <algorithm>
#include <string>
#include <vector>
#include <cmath>

namespace gsg::tacmap {

namespace {

constexpr Rgba k_plate{12, 24, 34, 222};
constexpr Rgba k_plate_enemy{30, 14, 16, 225};
constexpr Rgba k_white{238, 244, 248, 255};
constexpr Rgba k_sub{176, 196, 206, 255};
constexpr Rgba k_cyan{94, 214, 236, 255};
constexpr Rgba k_amber{226, 178, 74, 255};
constexpr Rgba k_red{236, 84, 78, 255};

constexpr int k_title_px = 21;
constexpr int k_sub_px = 18;
constexpr int k_body_px = 17;

float lerp(float a, float b, float t) { return a + (b - a) * t; }

void draw_region(Canvas& cv, const RegionHighlight& r) {
  const Rgba c = side_color(r.side);
  if (r.front) {
    // Front line: faint wash, heavy glowing edge, barbs pointing outward.
    std::vector<Polygon> polys(r.rings.begin(), r.rings.end());
    cv.fill(polys, with_alpha(c, 0.10f));
    for (const auto& ring : r.rings) {
      if (ring.size() < 3) continue;
      Pt centre{0.f, 0.f};
      for (const auto& q : ring) centre = centre + q;
      centre = centre * (1.f / static_cast<float>(ring.size()));
      cv.glow_stroke(ring, 4.f, c, 10.f, true);
      cv.stroke(ring, 3.6f, mix(c, k_white, 0.12f), true);
      for (std::size_t i = 0; i < ring.size(); ++i) {
        const Pt a = ring[i];
        const Pt b = ring[(i + 1) % ring.size()];
        const float len = std::hypot(b.x - a.x, b.y - a.y);
        if (len < 1.f) continue;
        const Pt d{(b.x - a.x) / len, (b.y - a.y) / len};
        Pt n{-d.y, d.x};
        const Pt mid{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
        if ((mid.x - centre.x) * n.x + (mid.y - centre.y) * n.y < 0.f) n = n * -1.f;
        for (float t = 9.f; t < len - 4.f; t += 15.f) {
          const Pt q{a.x + d.x * t, a.y + d.y * t};
          cv.stroke({q, q + n * 9.f + d * 3.f}, 2.2f, with_alpha(mix(c, k_white, 0.1f), 0.85f));
        }
      }
    }
    return;
  }
  if (r.filled) {
    std::vector<Polygon> polys(r.rings.begin(), r.rings.end());
    cv.fill(polys, with_alpha(c, 0.20f));
  }
  for (const auto& ring : r.rings) {
    if (ring.size() < 3) continue;
    cv.glow_stroke(ring, 3.f, c, 7.f, true);
    cv.stroke(ring, 2.6f, with_alpha(mix(c, k_white, 0.15f), 0.95f), true);
  }
}

void draw_label(Canvas& cv, const MapLabel& l) {
  if (l.tag) {
    const std::string t = upper(l.text);
    const float w = static_cast<float>(Canvas::text_width(t, k_title_px)) + 26.f;
    const float h = static_cast<float>(Canvas::line_height(k_title_px)) + 8.f;
    // Slanted dark plate like a sector tag.
    cv.fill(Polygon{{l.at.x, l.at.y}, {l.at.x + w, l.at.y}, {l.at.x + w - 10.f, l.at.y + h},
                    {l.at.x - 10.f, l.at.y + h}},
            Rgba{14, 24, 34, 220});
    cv.text(t, l.at.x + 6.f, l.at.y + 4.f, k_title_px, k_white);
    return;
  }
  const int tw = Canvas::text_width(l.text, k_title_px + 1);
  cv.text(l.text, l.at.x - tw * 0.5f, l.at.y, k_title_px + 1, k_white);
  if (!l.sub.empty()) {
    const int sw = Canvas::text_width(l.sub, k_sub_px, text::Face::Mono);
    cv.text(l.sub, l.at.x - sw * 0.5f, l.at.y + Canvas::line_height(k_title_px + 1) - 2.f,
            k_sub_px, k_white, text::Face::Mono);
  }
}

void draw_path(Canvas& cv, const MovePath& p, float time_s) {
  if (p.points.size() < 2) return;
  const auto pts = smooth_path(p.points, 10);
  const Rgba c = side_color(p.side);
  // Stop the line short of the arrow tip.
  std::vector<Pt> body = pts;
  const Pt tip = pts.back();
  float back = 0.f;
  Pt from = tip;
  for (std::size_t i = pts.size() - 1; i > 0; --i) {
    back += std::hypot(pts[i].x - pts[i - 1].x, pts[i].y - pts[i - 1].y);
    from = pts[i - 1];
    if (back > 26.f) break;
  }
  while (body.size() > 2 && std::hypot(body.back().x - tip.x, body.back().y - tip.y) < 16.f) {
    body.pop_back();
  }
  if (p.selected) {
    cv.glow_stroke(body, 7.f, c, 9.f);
    cv.dashed(body, 7.f, 24.f, 13.f, mix(c, k_white, 0.25f), -time_s * 30.f);
    cv.arrow_head(from, tip, 30.f, 16.f, with_alpha(c, 0.35f));
    cv.arrow_head(from, tip, 26.f, 13.f, mix(c, k_white, 0.25f));
  } else {
    cv.glow_stroke(body, 4.f, c, 6.f);
    cv.stroke(body, 4.f, with_alpha(mix(c, k_white, 0.2f), 0.92f));
    cv.arrow_head(from, tip, 22.f, 11.f, mix(c, k_white, 0.2f));
    // Waypoint dots past the arrow, like a planned leg.
    if (p.points.size() > 2 && !p.attack) {
      for (std::size_t i = 1; i + 1 < p.points.size(); ++i) {
        cv.circle(p.points[i], 5.5f, with_alpha(c, 0.5f));
        cv.circle(p.points[i], 3.5f, mix(c, k_white, 0.4f));
      }
    }
  }
}

struct Placed {
  RectF badge;   // shield + plate
  Pt shield_c;
  float shield_h;
  RectF plate;
  RectF order_box;
  bool has_order;
};

std::vector<std::string> marker_title_lines(const CompanyMarker& m) {
  std::vector<std::string> lines{upper(m.title)};
  if (m.selected) lines.emplace_back("(SELECTED)");
  return lines;
}

Placed layout_marker(const CompanyMarker& m, float detail, float dx, float dy, bool flip = false,
                     bool flags = false) {
  Placed p{};
  const bool full = detail >= 0.6f;
  p.shield_h = flags ? (full ? 42.f : 28.f) : (full ? 62.f : 36.f);
  const float lift = full ? (flags ? 80.f : 84.f) : 42.f;
  const float sw = flags ? p.shield_h * 1.3f : p.shield_h * 0.86f;
  // Flags hang right of their pole, which stands on the ground point.
  p.shield_c = {m.ground.x + dx + (flags ? sw * 0.5f : 0.f), m.ground.y - lift + dy};
  float plate_w = 0.f;
  float plate_h = 0.f;
  if (detail >= 0.35f) {
    const auto lines = marker_title_lines(m);
    for (const auto& l : lines) plate_w = std::max(plate_w, static_cast<float>(Canvas::text_width(l, k_title_px)));
    const bool show_sub = full && !m.subtitle.empty() && !m.selected;
    if (show_sub) {
      plate_w = std::max(plate_w, static_cast<float>(Canvas::text_width(m.subtitle, k_sub_px, text::Face::Mono)));
    }
    plate_w += 16.f;
    plate_h = static_cast<float>(lines.size() + (show_sub ? 1 : 0)) *
                  (Canvas::line_height(k_title_px) - 1.f) + 8.f;
    if (m.strength01 >= 0.f && full) plate_h += 6.f;
  }
  // Plate right of the shield, or left of it when `flip` (near a panel).
  p.plate = {flip ? p.shield_c.x - sw * 0.5f - 4.f - plate_w : p.shield_c.x + sw * 0.5f + 4.f,
             p.shield_c.y - p.shield_h * 0.5f + 2.f, plate_w, plate_h};
  const float extra = plate_w > 0.f ? plate_w + 6.f : 0.f;
  p.badge = {p.shield_c.x - sw * 0.5f - 4.f - (flip ? extra : 0.f), p.shield_c.y - p.shield_h * 0.5f - 4.f,
             sw + 8.f + extra, std::max(p.shield_h + 8.f, plate_h + 8.f)};
  p.has_order = m.selected && !m.order_lines.empty() && full;
  if (p.has_order) {
    float w = 0.f;
    for (const auto& l : m.order_lines) {
      w = std::max(w, static_cast<float>(Canvas::text_width(l, k_body_px, text::Face::Mono)));
    }
    const float h = m.order_lines.size() * (Canvas::line_height(k_body_px, text::Face::Mono) - 1.f) + 12.f;
    p.order_box = {p.plate.x, p.plate.y + p.plate.h + 6.f, w + 20.f, h};
  }
  return p;
}

void draw_marker(Canvas& cv, const CompanyMarker& m, const Placed& p, float detail, float time_s,
                 bool flags = false) {
  const Rgba c = side_color(m.side);
  const bool full = detail >= 0.6f;
  const bool lit = m.selected || m.hovered;
  // Ground ring + miniature.
  if (full) {
    const float rx = m.selected ? 40.f : 34.f;
    const float ry = rx * 0.42f;
    const float pulse = m.selected ? 0.5f + 0.5f * std::sin(time_s * 3.f) : 0.f;
    cv.ellipse(m.ground, rx + 6.f, ry + 3.f, with_alpha(c, 0.10f + 0.08f * pulse));
    cv.ellipse_ring(m.ground, rx + 4.f, ry + 2.f, 5.f, with_alpha(c, 0.18f));
    cv.ellipse_ring(m.ground, rx, ry, 2.6f, with_alpha(mix(c, k_white, 0.2f), 0.95f));
    if (m.selected) {
      // Broken outer ring segments of a selected unit.
      for (int i = 0; i < 4; ++i) {
        const float a0 = 0.3f + i * 1.5708f;
        cv.ellipse_arc(m.ground, rx + 10.f, ry + 6.f, a0, a0 + 0.9f, 3.f, with_alpha(c, 0.9f));
      }
    }
    draw_miniature(cv, m.miniature, {m.ground.x, m.ground.y + 4.f}, m.miniature == Miniature::Soldier ? 70.f : 68.f, c,
                   m.side == Side::Enemy);
    if (flags) {
      // Flag pole from the flag's hoist down to the ground ring.
      const float sw = p.shield_h * 1.3f;
      const Pt top{p.shield_c.x - sw * 0.5f, p.shield_c.y - p.shield_h * 0.5f - 4.f};
      cv.stroke({top, {m.ground.x, m.ground.y - 2.f}}, 5.f, Rgba{0, 0, 0, 90});
      cv.stroke({top, {m.ground.x, m.ground.y - 2.f}}, 2.6f, mix(c, k_white, 0.55f));
    } else {
      // Tether from badge to ground.
      cv.stroke({{p.shield_c.x, p.shield_c.y + p.shield_h * 0.5f + 2.f}, {m.ground.x, m.ground.y - 30.f}},
                1.2f, with_alpha(c, 0.45f));
    }
  } else {
    cv.circle(m.ground, 4.f, with_alpha(c, 0.9f));
    cv.ring(m.ground, 7.f, 1.6f, with_alpha(c, 0.6f));
  }
  if (flags) {
    const float sw = p.shield_h * 1.3f;
    if (!full) {
      cv.stroke({{p.shield_c.x - sw * 0.5f, p.shield_c.y - p.shield_h * 0.5f - 3.f}, m.ground}, 2.f,
                mix(c, k_white, 0.5f));
    }
    draw_flag_badge(cv, {p.shield_c.x - sw * 0.5f, p.shield_c.y - p.shield_h * 0.5f}, p.shield_h, m.glyph, c, lit);
  } else {
    draw_shield_badge(cv, p.shield_c, p.shield_h, m.glyph, c, lit);
  }
  if (m.needs_rest) {
    // Medical cross on the badge's lower left corner, shown at every zoom.
    const float r = full ? 9.f : 7.f;
    const float half_w = (flags ? p.shield_h * 1.3f : p.shield_h * 0.86f) * 0.5f;
    const Pt at{p.shield_c.x - half_w + r * 0.4f, p.shield_c.y + p.shield_h * 0.5f - r * 0.6f};
    const Rgba dark{30, 22, 8, 255};
    cv.circle(at, r + 1.5f, dark);
    cv.circle(at, r, k_amber);
    cv.rect({at.x - r * 0.6f, at.y - r * 0.2f, r * 1.2f, r * 0.4f}, dark);
    cv.rect({at.x - r * 0.2f, at.y - r * 0.6f, r * 0.4f, r * 1.2f}, dark);
  }
  if (p.plate.w <= 0.f) return;
  const bool enemy = m.side == Side::Enemy;
  if (flags) {
    // Region view: light translucent tag with a thin edge (Kupyansk style).
    cv.rect(p.plate, enemy ? Rgba{34, 12, 14, 196} : Rgba{10, 20, 28, 196});
    cv.rect_outline(p.plate, 1.f, with_alpha(c, lit ? 0.8f : 0.35f));
  } else {
    cv.panel(p.plate, enemy ? k_plate_enemy : k_plate, with_alpha(c, lit ? 0.95f : 0.7f), lit ? 4.f : 0.f);
  }
  float y = p.plate.y + 4.f;
  const float lh = Canvas::line_height(k_title_px) - 1.f;
  for (const auto& l : marker_title_lines(m)) {
    const bool sel_line = l == "(SELECTED)";
    cv.text(l, p.plate.x + 8.f, y, k_title_px,
            sel_line ? mix(c, k_white, 0.3f)
                     : (enemy ? (flags ? mix(c, k_white, 0.25f) : Rgba{250, 226, 222, 255})
                              : (flags ? mix(c, k_white, 0.55f) : k_white)),
            sel_line ? text::Face::Mono : text::Face::MonoBold);
    y += lh;
  }
  if (full && !m.subtitle.empty() && !m.selected) {
    cv.text(m.subtitle, p.plate.x + 8.f, y, k_sub_px, enemy ? k_red : m.needs_rest ? k_amber : k_sub,
            enemy ? text::Face::MonoBold : text::Face::Mono);
    y += lh;
  }
  if (m.strength01 >= 0.f && full) {
    const RectF bar{p.plate.x + 8.f, p.plate.y + p.plate.h - 7.f, p.plate.w - 16.f, 3.f};
    cv.rect(bar, Rgba{40, 56, 66, 220});
    cv.rect({bar.x, bar.y, bar.w * std::clamp(m.strength01, 0.f, 1.f), bar.h},
            m.strength01 > 0.5f ? with_alpha(c, 0.9f) : k_amber);
  }
  if (p.has_order) {
    if (flags) {
      cv.rect(p.order_box, Rgba{10, 20, 28, 196});
    } else {
      cv.panel(p.order_box, Rgba{10, 22, 30, 225}, with_alpha(c, 0.55f));
    }
    float oy = p.order_box.y + 6.f;
    for (const auto& l : m.order_lines) {
      cv.text(l, p.order_box.x + 10.f, oy, k_body_px, Rgba{190, 236, 246, 255}, text::Face::Mono);
      oy += Canvas::line_height(k_body_px, text::Face::Mono) - 1.f;
    }
  }
}

RectF contact_box(const ContactMarker& k, bool flags = false) {
  if (flags) {
    const float lh = Canvas::line_height(k_sub_px) - 1.f;
    const float w = std::max(Canvas::text_width(k.line1, k_sub_px, text::Face::MonoBold),
                             Canvas::text_width(k.line2, k_sub_px, text::Face::MonoBold)) + 16.f;
    return {k.at.x - 24.f, k.at.y + 100.f, w, lh * 2.f + 10.f};
  }
  const float w = std::max(Canvas::text_width(k.line1, k_title_px),
                           Canvas::text_width(k.line2, k_sub_px)) + 24.f;
  const float lh = Canvas::line_height(k_title_px) - 1.f;
  return {k.at.x - w * 0.5f, k.at.y + 34.f, w, lh * 2.f + 10.f};
}

void draw_target_contact(Canvas& cv, const ContactMarker& k, float time_s) {
  // Target reticle with a muzzle burst (region view).
  const float pulse = 0.5f + 0.5f * std::sin(time_s * 4.f);
  const Rgba hot{255, 96, 70, 255};
  for (int i = 0; i < 10; ++i) {
    const float a = i * 0.628f + 0.3f;
    const float r1 = (i % 2 == 0 ? 34.f : 24.f) + 5.f * pulse;
    const Pt d{std::cos(a), std::sin(a)};
    const Pt n{-d.y, d.x};
    const Pt c{k.at.x + 14.f, k.at.y - 16.f};
    cv.fill(Polygon{c + n * 5.f, c + d * r1, c - n * 5.f}, with_alpha(Rgba{255, 190, 90, 255}, 0.75f));
  }
  cv.circle({k.at.x + 14.f, k.at.y - 16.f}, 9.f, Rgba{255, 236, 190, 230});
  cv.ring(k.at, 22.f, 3.f, hot);
  cv.ring(k.at, 12.f, 2.f, with_alpha(hot, 0.8f));
  for (int i = 0; i < 4; ++i) {
    const float a = i * 1.5708f;
    const Pt d{std::cos(a), std::sin(a)};
    cv.stroke({k.at + d * 14.f, k.at + d * 32.f}, 2.6f, hot);
  }
  if (k.line1.empty()) return;
  const float lh = Canvas::line_height(k_sub_px) - 1.f;
  const RectF box = contact_box(k, true);
  cv.rect(box, Rgba{14, 12, 14, 170});
  const Rgba red{255, 92, 84, 255};
  cv.text(k.line1, box.x + 8.f, box.y + 5.f, k_sub_px, red, text::Face::MonoBold);
  cv.text(k.line2, box.x + 8.f, box.y + 5.f + lh, k_sub_px, red, text::Face::MonoBold);
}

void draw_contact(Canvas& cv, const ContactMarker& k, float time_s) {
  const float pulse = 0.5f + 0.5f * std::sin(time_s * 4.f);
  // Burst behind the swords.
  for (int i = 0; i < 8; ++i) {
    const float a = i * 0.785398f + 0.2f;
    const float r0 = 14.f;
    const float r1 = 30.f + 6.f * pulse;
    const Pt d{std::cos(a), std::sin(a)};
    const Pt n{-d.y, d.x};
    cv.fill(Polygon{k.at + d * r0 + n * 5.f, k.at + d * r1, k.at + d * r0 - n * 5.f},
            with_alpha(Rgba{255, 120, 90, 255}, 0.55f));
  }
  cv.circle(k.at, 20.f, with_alpha(k_red, 0.35f));
  draw_glyph(cv, Glyph::Swords, k.at, 46.f, Rgba{0, 0, 0, 120});
  draw_glyph(cv, Glyph::Swords, {k.at.x - 1.f, k.at.y - 1.f}, 46.f, k_white);
  if (k.line1.empty()) return;
  const float lh = Canvas::line_height(k_title_px) - 1.f;
  const RectF box = contact_box(k);
  cv.panel(box, Rgba{12, 18, 24, 230}, Rgba{220, 228, 232, 200});
  cv.text(k.line1, k.at.x - Canvas::text_width(k.line1, k_title_px) * 0.5f, box.y + 5.f, k_title_px, k_white);
  cv.text(k.line2, k.at.x - Canvas::text_width(k.line2, k_sub_px) * 0.5f, box.y + 5.f + lh, k_sub_px, k_white);
}

} // namespace

Rgba side_color(Side side) noexcept {
  switch (side) {
  case Side::Own: return k_cyan;
  case Side::Allied: return Rgba{120, 220, 150, 255};
  case Side::Enemy: return k_red;
  case Side::Neutral: return Rgba{170, 178, 186, 255};
  }
  return k_cyan;
}

std::vector<MarkerHit> paint_overlay(draw::Image& image, const OverlayScene& s) {
  Canvas cv(image);
  for (const auto& r : s.regions) draw_region(cv, r);
  if (s.detail >= 0.45f) {
    for (const auto& l : s.labels) draw_label(cv, l);
  }
  for (const auto& p : s.paths) draw_path(cv, p, s.time_s);

  // Lay out badges: selected first, then by screen y, nudging overlaps.
  std::vector<std::size_t> order(s.companies.size());
  for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
    if (s.companies[a].selected != s.companies[b].selected) return s.companies[a].selected;
    // Hostiles in contact next, so they stay beside the fight.
    const bool fa = s.companies[a].in_combat && s.companies[a].side == Side::Enemy;
    const bool fb = s.companies[b].in_combat && s.companies[b].side == Side::Enemy;
    if (fa != fb) return fa;
    return s.companies[a].ground.y < s.companies[b].ground.y;
  });
  std::vector<Placed> placed(s.companies.size());
  std::vector<RectF> taken;
  for (const auto& r : s.keep_clear) taken.push_back(r);
  const float img_w = static_cast<float>(image.width());
  const float img_h = static_cast<float>(image.height());
  auto off_screen = [&](const RectF& r) {
    return r.x < 4.f || r.y < 4.f || r.x + r.w > img_w - 4.f || r.y + r.h > img_h - 4.f;
  };
  // Contact markers keep their place; badges move around them.
  for (const auto& k : s.contacts) {
    taken.push_back({k.at.x - 32.f, k.at.y - 32.f, 64.f, 64.f});
    if (!k.line1.empty()) taken.push_back(contact_box(k, s.flags));
  }
  const float step = s.detail >= 0.6f ? 34.f : 24.f;
  // Candidate offsets, nearest first: up, sideways, then down.
  constexpr float k_dirs[][2] = {{0.f, -1.f}, {1.5f, 0.f}, {-1.5f, 0.f}, {1.f, -1.f},
                                 {-1.f, -1.f}, {0.f, 1.f}, {1.f, 1.f}, {-1.f, 1.f}};
  for (const auto i : order) {
    const auto& m = s.companies[i];
    const Placed first = layout_marker(m, s.detail, 0.f, 0.f, false, s.flags);
    Placed best = first;
    bool found = false;
    // Strict pass first (clear of everything); if the spot is crowded, a
    // second pass only keeps off the panels and the screen edges.
    for (const bool strict : {true, false}) {
      const std::vector<RectF>& avoid = strict ? taken : s.keep_clear;
      for (int ring = 0; ring < 7 && !found; ++ring) {
        for (const auto& d : k_dirs) {
          const float r = step * static_cast<float>(ring);
          for (const bool flip : {false, true}) {
            Placed p = layout_marker(m, s.detail, d[0] * r, d[1] * r, flip, s.flags);
            bool clash = off_screen(p.badge) || (p.has_order && off_screen(p.order_box));
            for (const auto& t : avoid) {
              if (clash) break;
              if (t.overlaps(p.badge) || (p.has_order && t.overlaps(p.order_box))) clash = true;
            }
            // Keep off the other companies' miniatures (full detail).
            for (std::size_t j = 0; strict && j < s.companies.size() && !clash && s.detail >= 0.6f; ++j) {
              if (j == i) continue;
              const Pt g = s.companies[j].ground;
              const RectF mini{g.x - 34.f, g.y - 50.f, 68.f, 66.f};
              clash = mini.overlaps(p.badge) || (p.has_order && mini.overlaps(p.order_box));
            }
            if (!clash) {
              best = p;
              found = true;
              break;
            }
          }
          if (found) break;
          if (ring == 0) break;
        }
      }
      if (found) break;
    }
    taken.push_back(best.badge);
    if (best.has_order) taken.push_back(best.order_box);
    placed[i] = best;
  }
  std::vector<MarkerHit> hits;
  // Draw back to front: unselected first.
  for (auto it = order.rbegin(); it != order.rend(); ++it) {
    draw_marker(cv, s.companies[*it], placed[*it], s.detail, s.time_s, s.flags);
    hits.push_back({s.companies[*it].id, placed[*it].badge});
  }
  for (auto k : s.contacts) {
    // Slide the label left out from under a panel.
    for (const auto& r : s.keep_clear) {
      const RectF b = contact_box(k, s.flags);
      if (b.overlaps(r) && b.x < r.x) k.at.x -= (b.x + b.w) - r.x + 8.f;
    }
    if (s.flags) {
      draw_target_contact(cv, k, s.time_s);
    } else {
      draw_contact(cv, k, s.time_s);
    }
  }
  if (s.hint.visible && !s.hint.text.empty()) {
    const float w = Canvas::text_width(s.hint.text, k_sub_px, text::Face::Mono) + 16.f;
    const RectF r{s.hint.at.x - w - 6.f, s.hint.at.y - 34.f, w, Canvas::line_height(k_sub_px) + 6.f};
    cv.panel(r, Rgba{10, 24, 32, 220}, k_cyan);
    cv.text(s.hint.text, r.x + 8.f, r.y + 3.f, k_sub_px, Rgba{200, 240, 250, 255}, text::Face::Mono);
  }
  // Hits: front-most last, so callers search from the back.
  return hits;
}

// ---------------------------------------------------------------- panels

std::vector<std::string> wrap_text(std::string_view text, float width, int px) {
  std::vector<std::string> lines;
  std::string cur;
  std::size_t pos = 0;
  while (pos < text.size()) {
    auto sp = text.find(' ', pos);
    if (sp == std::string_view::npos) sp = text.size();
    const std::string word(text.substr(pos, sp - pos));
    const std::string trial = cur.empty() ? word : cur + " " + word;
    if (!cur.empty() && Canvas::text_width(trial, px, text::Face::Mono) > width) {
      lines.push_back(cur);
      cur = word;
    } else {
      cur = trial;
    }
    pos = sp + 1;
  }
  if (!cur.empty()) lines.push_back(cur);
  return lines;
}

float engagement_panel_height(const EngagementPanelView& v) {
  const float lh1 = Canvas::line_height(24) - 2.f;
  const float lb = Canvas::line_height(k_body_px, text::Face::Mono) - 1.f;
  float h = 18.f + lh1 * 2.f + 24.f + 62.f + 16.f + 62.f + 16.f;
  h += v.intro.size() * (lb + 1.f) + 12.f;
  h += 50.f + v.fight_lines.size() * (lb + 1.f) + 14.f;
  h += 50.f + v.auto_lines.size() * (lb + 1.f) + 14.f;
  h += 18.f + v.feedback_lines.size() * lb + 16.f;
  return h;
}

std::vector<ButtonHit> paint_engagement_panel(draw::Image& image, RectF a,
                                              const EngagementPanelView& v) {
  Canvas cv(image);
  std::vector<ButtonHit> hits;
  a.h = std::min(a.h, engagement_panel_height(v));
  cv.panel(a, Rgba{12, 22, 30, 255}, Rgba{70, 104, 120, 230}, 3.f);
  const float pad = 20.f;
  float y = a.y + 18.f;
  const float x = a.x + pad;
  const float w = a.w - pad * 2.f;
  const int h1 = 24;
  const float lh1 = Canvas::line_height(h1) - 2.f;
  cv.text(v.title, x, y, h1, k_white);
  y += lh1;
  cv.text(v.subtitle, x, y, h1, k_white);
  y += lh1 + 10.f;
  cv.rect({x, y, w, 1.f}, Rgba{70, 96, 110, 200});
  y += 14.f;
  auto force = [&](const ForceLine& f) {
    const Rgba c = side_color(f.side);
    if (v.flags) {
      draw_flag_badge(cv, {x + 2.f, y + 8.f}, 34.f, f.glyph, c, false);
      cv.text(f.name, x + 62.f, y, 22, mix(c, k_white, 0.25f));
    } else {
      draw_shield_badge(cv, {x + 24.f, y + 26.f}, 52.f, f.glyph, c, false);
      cv.text(f.name, x + 62.f, y, 22, k_white);
    }
    cv.text(f.detail, x + 62.f, y + 28.f, 18, f.side == Side::Enemy ? k_red : k_sub,
            text::Face::Mono);
    y += 62.f;
  };
  force(v.attacker);
  // "VS" rule.
  cv.rect({x + 56.f, y + 6.f, w * 0.30f, 1.f}, Rgba{70, 96, 110, 200});
  cv.text("VS", x + w * 0.5f - 2.f, y - 4.f, 17, k_sub, text::Face::Mono, false);
  cv.rect({x + w * 0.62f, y + 6.f, w * 0.38f, 1.f}, Rgba{70, 96, 110, 200});
  y += 16.f;
  force(v.defender);
  cv.rect({x, y, w, 1.f}, Rgba{70, 96, 110, 200});
  y += 16.f;
  const float lb = Canvas::line_height(k_body_px, text::Face::Mono) - 1.f;
  for (const auto& l : v.intro) {
    cv.text(l, x, y, k_body_px + 1, Rgba{214, 224, 230, 255}, text::Face::Mono);
    y += lb + 1.f;
  }
  y += 12.f;
  auto button = [&](int id, Rgba accent, Rgba fill, Glyph glyph, const std::string& title,
                    const std::vector<std::string>& lines, bool enabled) {
    const float bh = 50.f + lines.size() * (lb + 1.f);
    const RectF r{x, y, w, bh};
    const bool hov = v.hovered_button == id && enabled;
    cv.panel(r, hov ? mix(fill, accent, 0.18f) : fill, with_alpha(accent, enabled ? 1.f : 0.35f),
             hov ? 6.f : 2.f);
    cv.rect_outline({r.x + 3.f, r.y + 3.f, r.w - 6.f, r.h - 6.f}, 1.f, with_alpha(accent, 0.35f));
    draw_glyph(cv, glyph, {r.x + 38.f, r.y + 38.f}, 40.f, with_alpha(accent, enabled ? 1.f : 0.4f));
    cv.text(title, r.x + 76.f, r.y + 12.f, 22, with_alpha(accent, enabled ? 1.f : 0.5f));
    float ly = r.y + 44.f;
    for (const auto& l : lines) {
      cv.text(l, r.x + 76.f, ly, k_body_px, with_alpha(Rgba{214, 226, 232, 255}, enabled ? 1.f : 0.5f),
              text::Face::Mono);
      ly += lb + 1.f;
    }
    hits.push_back({id, r});
    y += bh + 14.f;
  };
  button(k_button_fight, k_cyan, Rgba{14, 40, 52, 235}, Glyph::Grid, "[ FIGHT MANUALLY ]", v.fight_lines,
         v.fight_available);
  button(k_button_auto, k_amber, Rgba{44, 36, 20, 235}, Glyph::Swords, "[ AUTO-RESOLVE ]", v.auto_lines, true);
  y += 4.f;
  cv.rect({x, y, w, 1.f}, Rgba{70, 96, 110, 200});
  y += 14.f;
  for (const auto& l : v.feedback_lines) {
    cv.text(l, x, y, k_body_px, Rgba{190, 206, 214, 255}, text::Face::Mono);
    y += lb;
  }
  return hits;
}

std::vector<ButtonHit> paint_command_bar(draw::Image& image, Pt bl, const CommandBarView& v) {
  Canvas cv(image);
  std::vector<ButtonHit> hits;
  const int px = 19;
  const float bh = Canvas::line_height(px) + 16.f;
  float total = 14.f;
  std::vector<float> widths;
  for (const auto& b : v.buttons) {
    widths.push_back(Canvas::text_width(b, px, text::Face::Mono) + 22.f);
    total += widths.back() + 12.f;
  }
  const RectF bar{bl.x, bl.y - bh - 14.f, total, bh + 14.f};
  cv.panel(bar, Rgba{12, 22, 30, 225}, Rgba{70, 104, 120, 220});
  float x = bar.x + 10.f;
  for (std::size_t i = 0; i < v.buttons.size(); ++i) {
    const bool enabled = v.enabled.empty() || (i < v.enabled.size() && v.enabled[i]);
    const bool active = static_cast<int>(i) == v.active;
    const bool hov = static_cast<int>(i) == v.hovered && enabled;
    const RectF r{x, bar.y + 7.f, widths[i], bh};
    const Rgba edge = active ? k_cyan : (hov ? mix(k_cyan, k_white, 0.2f) : Rgba{88, 116, 130, 230});
    cv.panel(r, active ? Rgba{18, 52, 66, 240} : (hov ? Rgba{22, 40, 50, 240} : Rgba{16, 28, 36, 235}),
             edge, active ? 4.f : 0.f);
    cv.text(v.buttons[i], r.x + 11.f, r.y + 7.f, px,
            enabled ? (active ? Rgba{210, 246, 255, 255} : Rgba{214, 224, 230, 255})
                    : Rgba{110, 122, 130, 255},
            text::Face::Mono);
    hits.push_back({static_cast<int>(i), r});
    x += widths[i] + 12.f;
  }
  return hits;
}

float card_height(const CardView& v) {
  const float lh = Canvas::line_height(k_body_px, text::Face::Mono) + 6.f;
  float h = 18.f + (Canvas::line_height(18) - 2.f) * (v.subtitle.empty() ? 1.f : 2.f) + 16.f;
  h += v.rows.size() * lh + 8.f;
  for (const auto& r : v.rows) {
    if (!r.sub.empty()) h += lh - 6.f;
  }
  h += v.footer.size() * (lh - 4.f);
  if (!v.action.empty()) h += 52.f;
  return h + 12.f;
}

std::vector<ButtonHit> paint_card(draw::Image& image, RectF a, const CardView& v) {
  Canvas cv(image);
  std::vector<ButtonHit> hits;
  a.h = card_height(v);
  cv.panel(a, Rgba{12, 22, 30, 255}, Rgba{70, 104, 120, 230}, 3.f);
  const float x = a.x + 16.f;
  const float w = a.w - 32.f;
  float y = a.y + 14.f;
  cv.text(v.title, x, y, 18, k_white);
  y += Canvas::line_height(18) - 2.f;
  if (!v.subtitle.empty()) {
    cv.text(v.subtitle, x, y, 15, k_sub, text::Face::Mono);
    y += Canvas::line_height(18) - 2.f;
  }
  y += 6.f;
  cv.rect({x, y, w, 1.f}, Rgba{70, 96, 110, 200});
  y += 10.f;
  const float lh = Canvas::line_height(k_body_px, text::Face::Mono) + 6.f;
  for (const auto& row : v.rows) {
    float tx = x;
    if (row.has_glyph) {
      draw_glyph(cv, row.glyph, {x + 10.f, y + lh * 0.5f - 2.f}, 20.f, row.left_color);
      tx += 26.f;
    }
    cv.text(row.left, tx, y, row.header ? 16 : k_body_px, row.left_color,
            row.header ? text::Face::MonoBold : text::Face::Mono);
    float right_edge = x + w;
    auto row_button = [&](const std::string& label, int id, bool enabled) {
      const float bw = Canvas::text_width(label, k_body_px, text::Face::Mono) + 14.f;
      const RectF r{right_edge - bw, y - 2.f, bw, lh - 4.f};
      const bool hov = v.hovered == id && enabled;
      cv.panel(r, hov ? Rgba{24, 60, 74, 240} : Rgba{16, 30, 40, 235},
               enabled ? k_cyan : Rgba{70, 84, 92, 255});
      cv.text(label, r.x + 7.f, r.y + 1.f, k_body_px,
              enabled ? Rgba{210, 244, 252, 255} : Rgba{110, 122, 130, 255}, text::Face::Mono);
      if (enabled) hits.push_back({id, r});
      right_edge = r.x - 6.f;
    };
    if (!row.button.empty()) row_button(row.button, row.button_id, row.button_enabled);
    if (!row.button2.empty()) row_button(row.button2, row.button2_id, row.button2_enabled);
    if (!row.button.empty()) right_edge -= 4.f;
    if (!row.right.empty()) {
      const float rw = Canvas::text_width(row.right, k_body_px, text::Face::Mono);
      cv.text(row.right, right_edge - rw, y, k_body_px, Rgba{220, 230, 236, 255}, text::Face::Mono);
    }
    y += lh;
    if (!row.sub.empty()) {
      cv.text(row.sub, tx, y - 5.f, k_body_px - 2, row.sub_color, text::Face::Mono);
      y += lh - 6.f;
    }
  }
  y += 4.f;
  for (std::size_t i = 0; i < v.footer.size(); ++i) {
    const Rgba c = i < v.footer_colors.size() ? v.footer_colors[i] : Rgba{170, 186, 196, 255};
    cv.text(v.footer[i], x, y, k_body_px - 1, c, text::Face::Mono);
    y += lh - 4.f;
  }
  if (!v.action.empty()) {
    y += 6.f;
    const RectF r{x, y, w, 38.f};
    const bool hov = v.hovered == v.action_id && v.action_enabled;
    cv.panel(r, hov ? Rgba{22, 66, 82, 245} : Rgba{14, 44, 56, 240},
             v.action_enabled ? k_cyan : Rgba{70, 84, 92, 255}, hov ? 5.f : 2.f);
    const float tw = Canvas::text_width(v.action, 18);
    cv.text(v.action, r.x + (r.w - tw) * 0.5f, r.y + 9.f, 18,
            v.action_enabled ? Rgba{214, 248, 255, 255} : Rgba{110, 122, 130, 255});
    if (v.action_enabled) hits.push_back({v.action_id, r});
  }
  (void)lerp;
  return hits;
}

} // namespace gsg::tacmap
