#include "gsg/tacmap/overlay.hpp"

#include <algorithm>
#include <string>
#include <vector>
#include <cmath>

namespace gsg::tacmap {

namespace {

constexpr Rgba k_white{238, 244, 248, 255};
constexpr Rgba k_sub{176, 196, 206, 255};
constexpr Rgba k_cyan{94, 214, 236, 255};
constexpr Rgba k_amber{226, 178, 74, 255};
constexpr Rgba k_red{236, 84, 78, 255};

constexpr int k_title_px = 21;
constexpr int k_sub_px = 18;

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
  RectF badge;     // everything drawn for the badge, for clicks and overlaps
  Pt shield_c;
  float shield_h;
  RectF counter;   // men and strength, under the badge
  RectF plate;     // name, only while selected or hovered
};

constexpr int k_name_px = 20;
constexpr int k_status_px = 17;
constexpr int k_count_px = 15;

Placed layout_marker(const CompanyMarker& m, float detail, float dx, float dy, bool flip = false,
                     bool flags = false) {
  Placed p{};
  const bool full = detail >= 0.6f;
  const bool lit = m.selected || m.hovered;
  p.shield_h = flags ? (full ? 42.f : 28.f) : (full ? 62.f : 36.f);
  const float lift = full ? (flags ? 92.f : 96.f) : 42.f;
  const float sw = flags ? p.shield_h * 1.3f : p.shield_h * 0.86f;
  // Flags hang right of their pole, which stands on the ground point.
  p.shield_c = {m.ground.x + dx + (flags ? sw * 0.5f : 0.f), m.ground.y - lift + dy};
  const float left = p.shield_c.x - sw * 0.5f;
  const float top = p.shield_c.y - p.shield_h * 0.5f;
  if (full && m.men > 0) {
    p.counter = {left, top + p.shield_h + 3.f, sw,
                 static_cast<float>(Canvas::line_height(k_count_px, text::Face::Ui)) + (m.strength01 >= 0.f ? 5.f : 1.f)};
  }
  if (lit && detail >= 0.2f) {
    float w = static_cast<float>(Canvas::text_width(m.title, k_name_px, text::Face::Ui)) + 1.f;
    float h = static_cast<float>(Canvas::line_height(k_name_px, text::Face::Ui)) + 8.f;
    // A selected company's status is in the unit bar already.
    if (m.hovered && !m.selected && !m.status.empty()) {
      w = std::max(w, static_cast<float>(Canvas::text_width(m.status, k_status_px, text::Face::Ui)));
      h += static_cast<float>(Canvas::line_height(k_status_px, text::Face::Ui));
    }
    w += 18.f;
    // Beside the badge: right of it, or left when `flip` (near a panel).
    p.plate = {flip ? left - 6.f - w : left + sw + 6.f, top, w, h};
  }
  const float x0 = p.plate.w > 0.f ? std::min(left, p.plate.x) : left;
  const float x1 = p.plate.w > 0.f ? std::max(left + sw, p.plate.x + p.plate.w) : left + sw;
  const float y1 = std::max({top + p.shield_h, p.counter.y + p.counter.h, p.plate.y + p.plate.h});
  p.badge = {x0 - 4.f, top - 4.f, x1 - x0 + 8.f, y1 - top + 8.f};
  return p;
}

/// Small amber disc with a cross (needs rest) or an exclamation mark (short
/// of supply), so a problem shows without any text.
void draw_alert(Canvas& cv, Pt at, float r, bool cross) {
  const Rgba dark{30, 22, 8, 255};
  cv.circle(at, r + 1.5f, dark);
  cv.circle(at, r, k_amber);
  if (cross) {
    cv.rect({at.x - r * 0.6f, at.y - r * 0.2f, r * 1.2f, r * 0.4f}, dark);
    cv.rect({at.x - r * 0.2f, at.y - r * 0.6f, r * 0.4f, r * 1.2f}, dark);
  } else {
    cv.rect({at.x - r * 0.17f, at.y - r * 0.62f, r * 0.34f, r * 0.75f}, dark);
    cv.circle({at.x, at.y + r * 0.45f}, r * 0.19f, dark);
  }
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
  const float half_w = (flags ? p.shield_h * 1.3f : p.shield_h * 0.86f) * 0.5f;
  {
    // Alerts sit on the badge's top corners, shown at every zoom.
    const float r = full ? 9.f : 7.f;
    const float top = p.shield_c.y - p.shield_h * 0.5f + r * 0.2f;
    if (m.needs_rest) draw_alert(cv, {p.shield_c.x + half_w - r * 0.2f, top}, r, true);
    if (m.low_supply) {
      draw_alert(cv, {p.shield_c.x + half_w - r * 0.2f - (m.needs_rest ? r * 2.4f : 0.f), top}, r, false);
    }
  }
  const Rgba ink = mix(c, k_white, 0.6f);
  if (p.counter.w > 0.f) {
    cv.rect(p.counter, m.side == Side::Enemy ? Rgba{34, 12, 14, 226} : Rgba{10, 20, 28, 226});
    const std::string men = std::to_string(m.men);
    const float tw = static_cast<float>(Canvas::text_width(men, k_count_px, text::Face::Ui));
    cv.text(men, p.counter.x + (p.counter.w - tw) * 0.5f, p.counter.y, k_count_px, k_white, text::Face::Ui, false);
    if (m.strength01 >= 0.f) {
      const RectF bar{p.counter.x, p.counter.y + p.counter.h - 4.f, p.counter.w, 4.f};
      cv.rect(bar, Rgba{40, 56, 66, 255});
      cv.rect({bar.x, bar.y, bar.w * std::clamp(m.strength01, 0.f, 1.f), bar.h}, m.strength01 > 0.5f ? c : k_amber);
    }
  }
  if (p.plate.w <= 0.f) return;
  cv.rect(p.plate, m.side == Side::Enemy ? Rgba{34, 12, 14, 232} : Rgba{10, 20, 28, 232});
  cv.rect_outline(p.plate, 1.f, with_alpha(c, 0.8f));
  cv.text(m.title, p.plate.x + 9.f, p.plate.y + 4.f, k_name_px, ink, text::Face::Ui, false);
  cv.text(m.title, p.plate.x + 10.f, p.plate.y + 4.f, k_name_px, ink, text::Face::Ui, false);
  if (m.hovered && !m.selected && !m.status.empty()) {
    cv.text(m.status, p.plate.x + 9.f,
            p.plate.y + 4.f + static_cast<float>(Canvas::line_height(k_name_px, text::Face::Ui)), k_status_px,
            m.needs_rest || m.low_supply ? k_amber : k_sub, text::Face::Ui, false);
  }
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
      auto clashes = [&](const Placed& p) {
        if (off_screen(p.badge)) return true;
        for (const auto& t : avoid) {
          if (t.overlaps(p.badge)) return true;
        }
        // Keep off the other companies' miniatures (full detail).
        for (std::size_t j = 0; strict && j < s.companies.size() && s.detail >= 0.6f; ++j) {
          if (j == i) continue;
          const Pt g = s.companies[j].ground;
          if (RectF{g.x - 34.f, g.y - 50.f, 68.f, 66.f}.overlaps(p.badge)) return true;
        }
        return false;
      };
      // A taller pole first: upright flags read better than slanted ones.
      for (int up = 0; up < 5 && !found; ++up) {
        for (const bool flip : {false, true}) {
          const Placed p = layout_marker(m, s.detail, 0.f, -step * static_cast<float>(up), flip, s.flags);
          if (!clashes(p)) {
            best = p;
            found = true;
            break;
          }
        }
      }
      for (int ring = 1; ring < 7 && !found; ++ring) {
        for (const auto& d : k_dirs) {
          const float r = step * static_cast<float>(ring);
          for (const bool flip : {false, true}) {
            const Placed p = layout_marker(m, s.detail, d[0] * r, d[1] * r, flip, s.flags);
            if (!clashes(p)) {
              best = p;
              found = true;
              break;
            }
          }
          if (found) break;
        }
      }
      if (found) break;
    }
    taken.push_back(best.badge);
    placed[i] = best;
  }
  std::vector<MarkerHit> hits;
  // Draw back to front: unselected first.
  for (auto it = order.rbegin(); it != order.rend(); ++it) {
    draw_marker(cv, s.companies[*it], placed[*it], s.detail, s.time_s, s.flags);
    hits.push_back({s.companies[*it].id, placed[*it].badge});
  }
  for (const auto& k : s.contacts) {
    if (s.flags) {
      draw_target_contact(cv, k, s.time_s);
    } else {
      draw_contact(cv, k, s.time_s);
    }
  }
  if (s.hint.visible && !s.hint.text.empty()) {
    const float w = static_cast<float>(Canvas::text_width(s.hint.text, k_status_px, text::Face::Ui)) + 18.f;
    const float h = static_cast<float>(Canvas::line_height(k_status_px, text::Face::Ui)) + 8.f;
    const RectF r{s.hint.at.x + 18.f, s.hint.at.y + 14.f, w, h};
    cv.panel(r, Rgba{10, 24, 32, 232}, k_cyan);
    cv.text(s.hint.text, r.x + 9.f, r.y + 4.f, k_status_px, k_white, text::Face::Ui, false);
  }
  // Hits: front-most last, so callers search from the back.
  return hits;
}

} // namespace gsg::tacmap
