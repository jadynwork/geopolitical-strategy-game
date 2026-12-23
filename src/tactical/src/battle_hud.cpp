#include "battle_hud.hpp"

#include <algorithm>
#include <cmath>

namespace gsg::tactical::hud {

namespace {

constexpr Rgba k_card{12, 22, 30, 236};
constexpr Rgba k_edge{70, 104, 120, 230};
constexpr Rgba k_rule{70, 96, 110, 160};
constexpr Rgba k_well{24, 38, 48, 255};
constexpr Rgba k_track{44, 60, 70, 255};

constexpr int k_px_title = 26;
constexpr int k_px_body = 19;
constexpr int k_px_small = 16;
constexpr float k_margin = 12.f;

struct RectF {
  float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
};

Rgba mix(Rgba a, Rgba b, float t) {
  const auto m = [t](std::uint8_t p, std::uint8_t q) {
    return static_cast<std::uint8_t>(std::lround(static_cast<float>(p) + (static_cast<float>(q) - static_cast<float>(p)) * t));
  };
  return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), m(a.a, b.a)};
}

Rgba fade(Rgba c, float t) {
  c.a = static_cast<std::uint8_t>(std::lround(static_cast<float>(c.a) * std::clamp(t, 0.f, 1.f)));
  return c;
}

/// Draws in layout units.
struct Pen {
  Image& img;
  TextCache& cache;
  float s;

  [[nodiscard]] int at(float v) const { return static_cast<int>(std::lround(v * s)); }
  [[nodiscard]] int px(int size) const { return std::max(8, at(static_cast<float>(size))); }
  [[nodiscard]] float w() const { return static_cast<float>(img.width()) / s; }
  [[nodiscard]] float h() const { return static_cast<float>(img.height()) / s; }
  // Edges are rounded, not sizes, so neighbours never gap or overlap.
  [[nodiscard]] RectI box(RectF r) const {
    const int x0 = at(r.x), y0 = at(r.y);
    return {x0, y0, at(r.x + r.w) - x0, at(r.y + r.h) - y0};
  }
  [[nodiscard]] int hair() const { return std::max(1, static_cast<int>(s + 0.25f)); }

  void rect(RectF r, Rgba c) const { fill(img, box(r), c); }
  void outline(RectF r, Rgba c, float t = 1.f) const {
    frame(img, box(r), c, std::max(1, static_cast<int>(t * s + 0.25f)));
  }
  void panel(RectF r, Rgba fill_c = k_card, Rgba edge_c = k_edge) const {
    rect(r, fill_c);
    outline(r, edge_c);
  }
  void bar(RectF r, float share, Rgba c) const {
    rect(r, k_track);
    rect({r.x, r.y, r.w * std::clamp(share, 0.f, 1.f), r.h}, c);
  }
  void icon(Icon which, float cx, float cy, float size, Rgba c) const {
    hud::icon(img, which, at(cx - size * 0.5f), at(cy - size * 0.5f), at(size), c);
  }

  [[nodiscard]] float width(std::string_view t, int size) const {
    return static_cast<float>(cache.width(t, px(size))) / s;
  }
  [[nodiscard]] float line(int size) const { return static_cast<float>(cache.height(px(size))) / s; }
  void put(std::string_view t, float x, float y, int size, Rgba c, bool bold = false) const {
    cache.draw(img, at(x), at(y), t, px(size), c, bold);
  }
  void put_right(std::string_view t, float right, float y, int size, Rgba c, bool bold = false) const {
    put(t, right - width(t, size), y, size, c, bold);
  }
  void put_centered(std::string_view t, float cx, float y, int size, Rgba c, bool bold = false) const {
    put(t, cx - width(t, size) * 0.5f, y, size, c, bold);
  }
  /// `t` cut with "..." so it fits `room`.
  [[nodiscard]] std::string fit(std::string_view t, float room, int size) const {
    if (width(t, size) <= room) {
      return std::string(t);
    }
    std::string cut(t);
    while (!cut.empty() && width(cut + "...", size) > room) {
      // Whole UTF-8 characters only.
      while (cut.size() > 1 && (static_cast<unsigned char>(cut.back()) & 0xC0u) == 0x80u) {
        cut.pop_back();
      }
      cut.pop_back();
    }
    while (!cut.empty() && cut.back() == ' ') {
      cut.pop_back();
    }
    return cut + "...";
  }
};

Rgba health_color(float share) {
  return share > 0.66f ? tone::good : share > 0.33f ? tone::warn : tone::bad;
}

void portrait(const Pen& pen, const Image* p, RectF r, float light, bool grey) {
  if (p != nullptr) {
    picture(pen.img, pen.box(r), *p, light, grey);
  } else {
    pen.rect(r, k_well);
  }
}

constexpr float k_order_w = 80.f;
constexpr float k_order_h = 68.f;
constexpr float k_order_gap = 4.f;
constexpr float k_unit_w = 272.f;
constexpr float k_end_w = 104.f;
constexpr float k_bar_pad = 8.f;
constexpr float k_bar_h = k_order_h + 2.f * k_bar_pad;

}  // namespace

std::string plain_name(std::string_view s) {
  std::string out;
  std::size_t i = 0;
  while (i < s.size()) {
    std::size_t end = s.find(' ', i);
    end = end == std::string_view::npos ? s.size() : end;
    std::string word(s.substr(i, end - i));
    const bool keep = std::any_of(word.begin(), word.end(), [](char c) { return c >= '0' && c <= '9'; }) ||
                      word == "APC" || word == "IFV";
    if (!keep) {
      bool first = true;
      for (char& c : word) {
        const bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        if (c >= 'A' && c <= 'Z' && !first) {
          c = static_cast<char>(c - 'A' + 'a');
        }
        // A letter after a hyphen or an apostrophe starts a name part.
        first = letter ? false : c == '-' || c == '\'';
      }
    }
    if (!out.empty()) {
      out += ' ';
    }
    out += word;
    i = end + 1;
  }
  return out;
}

// ------------------------------------------------------------- top of screen

std::vector<Hit> paint_top(Image& img, TextCache& text, const TopView& v, float scale,
                           int mouse_x, int mouse_y, std::vector<RectI>& covered) {
  const Pen pen{img, text, scale};
  std::vector<Hit> hits;
  const float mid = pen.w() * 0.5f;

  // Where this is, at the left.
  {
    const float room = std::max(120.f, mid - 270.f - 2.f * k_margin - 24.f);
    const std::string title = pen.fit(v.title, room, 22);
    const float w = std::max(pen.width(title, 22), pen.width(v.subtitle, k_px_small)) + 26.f;
    const RectF r{k_margin, k_margin, w, 56.f};
    pen.panel(r);
    pen.put(title, r.x + 12.f, r.y + 5.f, 22, tone::bright, true);
    pen.put(v.subtitle, r.x + 12.f, r.y + 31.f, k_px_small, tone::quiet);
    covered.push_back(pen.box(r));
  }

  // The menu, at the right.
  {
    const RectF r{pen.w() - k_margin - 48.f, k_margin, 48.f, 48.f};
    const RectI hit = pen.box(r);
    const bool hot = hit.contains(mouse_x, mouse_y);
    pen.panel(r, hot ? Rgba{26, 44, 56, 246} : k_card, hot ? tone::own : k_edge);
    for (int i = 0; i < 3; ++i) {
      pen.rect({r.x + 14.f, r.y + 15.f + 8.f * static_cast<float>(i), 20.f, 2.5f},
               hot ? tone::own : tone::bright);
    }
    hits.push_back({k_hit_menu, hit});
    covered.push_back(hit);
  }

  // The two sides facing each other, and whose turn it is.
  if (v.patrol) {
    const float w = pen.width(v.turn, 22) + 40.f;
    const RectF r{mid - w * 0.5f, k_margin, w, 40.f};
    pen.panel(r);
    pen.put_centered(v.turn, mid, r.y + 7.f, 22, v.turn_color, true);
    covered.push_back(pen.box(r));
    return hits;
  }
  constexpr float k_half = 262.f;
  const RectF r{mid - k_half, k_margin, 2.f * k_half, 66.f};
  pen.panel(r);
  covered.push_back(pen.box(r));
  // Whose turn: the words, and the same colour along the panel's top edge.
  pen.rect({r.x, r.y, r.w, 3.f}, v.turn_color);
  pen.put_centered(v.turn, mid, r.y + 9.f, k_px_body, v.turn_color, true);
  const float turn_half = std::max(56.f, pen.width(v.turn, k_px_body) * 0.5f + 10.f);
  const float by = r.y + 42.f;
  constexpr float k_bar_t = 12.f;
  constexpr float k_figure_w = 48.f;
  const float bar_w = k_half - k_figure_w - 8.f;
  auto side = [&](const SideView& sv, bool mine) {
    const Rgba c = mine ? tone::own : tone::foe;
    const std::string name = pen.fit(sv.name, k_half - turn_half - 16.f, k_px_small);
    const std::string left = std::to_string(sv.left);
    const float share = std::clamp(sv.share01, 0.f, 1.f);
    const float mark = std::clamp(sv.break01, 0.f, 1.f) * bar_w;
    const float in = 5.f;  // gap to the middle
    if (mine) {
      pen.put(name, r.x + 14.f, r.y + 11.f, k_px_small, mix(c, tone::bright, 0.35f));
      pen.put(left, r.x + 14.f, by + k_bar_t * 0.5f - pen.line(22) * 0.5f, 22, tone::bright, true);
      const float x1 = mid - in;
      pen.rect({x1 - bar_w, by, bar_w, k_bar_t}, k_track);
      pen.rect({x1 - bar_w * share, by, bar_w * share, k_bar_t}, c);
      pen.rect({x1 - mark - 1.f, by - 3.f, 2.f, k_bar_t + 6.f}, tone::bright);
    } else {
      const float right = r.x + r.w - 14.f;
      pen.put_right(name, right, r.y + 11.f, k_px_small, mix(c, tone::bright, 0.35f));
      pen.put_right(left, right, by + k_bar_t * 0.5f - pen.line(22) * 0.5f, 22, tone::bright, true);
      const float x0 = mid + in;
      pen.rect({x0, by, bar_w, k_bar_t}, k_track);
      pen.rect({x0, by, bar_w * share, k_bar_t}, c);
      pen.rect({x0 + mark - 1.f, by - 3.f, 2.f, k_bar_t + 6.f}, tone::bright);
    }
  };
  side(v.mine, true);
  side(v.theirs, false);
  // What the mark on a bar means, while the pointer is over the panel.
  if (pen.box(r).contains(mouse_x, mouse_y)) {
    const std::string note = "A side runs when its bar falls to the mark";
    const float w = pen.width(note, k_px_small) + 24.f;
    const RectF n{mid - w * 0.5f, r.y + r.h + 6.f, w, 30.f};
    pen.panel(n);
    pen.put_centered(note, mid, n.y + 5.f, k_px_small, tone::bright);
    covered.push_back(pen.box(n));
  }
  return hits;
}

// --------------------------------------------------------------------- squad

std::vector<Hit> paint_squad(Image& img, TextCache& text, const std::vector<SquadTile>& tiles,
                             float scale, int mouse_x, int mouse_y, std::vector<RectI>& covered) {
  const Pen pen{img, text, scale};
  std::vector<Hit> hits;
  if (tiles.empty()) {
    return hits;
  }
  constexpr float k_gap = 5.f;
  constexpr float k_health = 5.f;
  const float n = static_cast<float>(tiles.size());
  const float top = k_margin + 56.f + 12.f;
  const float bottom = pen.h() - k_margin - k_bar_h - 12.f;
  const float size = std::clamp((bottom - top + k_gap) / n - k_gap - k_health, 30.f, 54.f);
  const float step = size + k_health + k_gap;
  float y = top + std::max(0.f, (bottom - top - (n * step - k_gap)) * 0.5f);
  for (const auto& t : tiles) {
    const RectF face{k_margin, y, size, size};
    const RectF whole{k_margin, y, size, size + k_health};
    const RectI hit = pen.box(whole);
    const bool hot = hit.contains(mouse_x, mouse_y);
    const bool spent = !t.down && t.max_actions > 0 && t.actions <= 0;
    portrait(pen, t.portrait, face, t.down ? 0.4f : spent && !t.selected ? 0.5f : 1.f, t.down);
    if (t.down) {
      const RectI b = pen.box(face);
      const float in = static_cast<float>(b.w) * 0.28f;
      const float x0 = static_cast<float>(b.x) + in, x1 = static_cast<float>(b.x + b.w) - in;
      const float y0 = static_cast<float>(b.y) + in, y1 = static_cast<float>(b.y + b.h) - in;
      line(img, x0, y0, x1, y1, tone::foe, 3.f * scale);
      line(img, x0, y1, x1, y0, tone::foe, 3.f * scale);
      pen.rect({face.x, face.y + size, size, k_health}, k_track);
    } else {
      pen.bar({face.x, face.y + size, size, k_health}, t.health01, health_color(t.health01));
      // One pip for each action left.
      for (int i = 0; i < t.max_actions; ++i) {
        const RectF pip{face.x + size - 11.f - 10.f * static_cast<float>(t.max_actions - 1 - i), face.y + size - 11.f, 7.f, 7.f};
        pen.rect({pip.x - 1.f, pip.y - 1.f, pip.w + 2.f, pip.h + 2.f}, Rgba{8, 14, 20, 200});
        pen.rect(pip, i < t.actions ? tone::own : Rgba{70, 84, 94, 255});
      }
      // What the soldier is for, and whether they are on watch.
      if (t.special) {
        pen.rect({face.x + 1.f, face.y + 1.f, 19.f, 19.f}, Rgba{8, 14, 20, 190});
        pen.icon(t.badge, face.x + 10.5f, face.y + 10.5f, 14.f, tone::bright);
      }
      if (t.watching) {
        pen.rect({face.x + size - 21.f, face.y + 1.f, 20.f, 19.f}, Rgba{8, 14, 20, 190});
        pen.icon(Icon::Eye, face.x + size - 11.f, face.y + 10.5f, 16.f, tone::own);
      }
    }
    pen.outline(whole, t.selected ? tone::own : hot && !t.down ? mix(k_edge, tone::own, 0.7f) : Rgba{40, 58, 70, 255},
                t.selected ? 2.f : 1.f);
    covered.push_back(hit);
    if (t.selected) {
      // A notch that points at the battlefield.
      const float cy = (whole.y + whole.h * 0.5f) * scale;
      const float x = (whole.x + whole.w) * scale;
      const float pts[] = {x, cy - 6.f * scale, x + 7.f * scale, cy, x, cy + 6.f * scale};
      polygon(img, pts, 3, tone::own);
    }
    if (hot) {
      const float w = pen.width(t.name, k_px_small) + 20.f;
      const RectF tag{whole.x + whole.w + 12.f, whole.y + (whole.h - 28.f) * 0.5f, w, 28.f};
      pen.panel(tag);
      pen.put(t.name, tag.x + 10.f, tag.y + 4.f, k_px_small, tone::bright);
      covered.push_back(pen.box(tag));
    }
    hits.push_back({t.id, hit});
    y += step;
  }
  return hits;
}

// ----------------------------------------------------------------- order bar

std::vector<Hit> paint_order_bar(Image& img, TextCache& text, const OrderBarView& v, float scale,
                                 int mouse_x, int mouse_y, std::vector<RectI>& covered) {
  const Pen pen{img, text, scale};
  std::vector<Hit> hits;
  const float n = static_cast<float>(v.orders.size());
  const float orders_w = n * k_order_w + std::max(0.f, n - 1.f) * k_order_gap;
  const float w = 2.f * k_bar_pad + k_unit_w + orders_w + 12.f + k_end_w;
  const RectF r{std::max(4.f, (pen.w() - w) * 0.5f), pen.h() - k_margin - k_bar_h, w, k_bar_h};
  pen.panel(r, Rgba{12, 22, 30, 246});
  covered.push_back(pen.box(r));
  float x = r.x + k_bar_pad;
  const float y = r.y + k_bar_pad;

  // Who is selected.
  {
    const UnitView& u = v.unit;
    const RectF face{x, y, 58.f, 58.f};
    portrait(pen, u.portrait, face, 1.f, false);
    pen.outline({face.x, face.y, face.w, face.h + 10.f}, k_edge);
    pen.bar({face.x + 2.f, face.y + face.h + 2.f, face.w - 4.f, 6.f}, u.health01, health_color(u.health01));
    const float tx = x + 70.f;
    const float room = k_unit_w - 70.f - 12.f;
    pen.put(pen.fit(u.name, room, k_px_body), tx, y - 1.f, k_px_body, tone::bright, true);
    pen.put(pen.fit(u.status, room, k_px_small), tx, y + 24.f, k_px_small, u.status_color);
    pen.put(pen.fit(u.left, room, k_px_small), tx, y + 46.f, k_px_small, u.left_color);
    x += k_unit_w;
    pen.rect({x - 6.f, y + 4.f, 1.f, k_order_h - 8.f}, k_rule);
  }
  for (const auto& b : v.orders) {
    const RectF c{x, y, k_order_w, k_order_h};
    const RectI hit = pen.box(c);
    const bool hot = b.enabled && hit.contains(mouse_x, mouse_y);
    if (b.active || hot) {
      pen.panel(c, b.active ? Rgba{18, 62, 78, 255} : Rgba{26, 44, 56, 255},
                b.active ? tone::own : fade(tone::own, 0.5f));
    }
    const Rgba ink = !b.enabled ? tone::off : b.active || hot ? tone::bright : Rgba{206, 220, 228, 255};
    pen.icon(b.icon, c.x + c.w * 0.5f, c.y + 25.f, 30.f,
             !b.enabled ? Rgba{84, 98, 108, 255} : b.active || hot ? tone::own : ink);
    pen.put_centered(b.label, c.x + c.w * 0.5f, c.y + c.h - pen.line(k_px_small) - 3.f, k_px_small, ink);
    pen.put(b.key, c.x + 6.f, c.y + 3.f, 13, b.enabled ? Rgba{130, 148, 158, 255} : Rgba{80, 94, 102, 255});
    if (b.enabled) {
      hits.push_back({b.id, hit});
    }
    x += k_order_w + k_order_gap;
  }
  // The one main button.
  {
    const OrderButton& b = v.end_turn;
    const RectF c{r.x + r.w - k_bar_pad - k_end_w, y, k_end_w, k_order_h};
    const RectI hit = pen.box(c);
    const bool hot = b.enabled && hit.contains(mouse_x, mouse_y);
    const Rgba fill_c = !b.enabled   ? k_well
                        : hot        ? Rgba{30, 104, 126, 255}
                        : b.active   ? Rgba{24, 92, 112, 255}
                                     : Rgba{16, 46, 58, 255};
    pen.panel(c, fill_c, b.enabled ? fade(tone::own, b.active || hot ? 1.f : 0.45f) : Rgba{60, 74, 82, 255});
    if (b.active) {
      pen.outline(c, tone::own, 2.f);
    }
    const Rgba ink = b.enabled ? tone::bright : tone::off;
    pen.icon(b.icon, c.x + c.w * 0.5f, c.y + 24.f, 26.f, ink);
    pen.put_centered(b.label, c.x + c.w * 0.5f, c.y + c.h - pen.line(k_px_small) - 3.f, k_px_small, ink, true);
    pen.put(b.key, c.x + 6.f, c.y + 3.f, 13, b.enabled ? Rgba{150, 190, 204, 255} : tone::off);
    if (b.enabled) {
      hits.push_back({b.id, hit});
    }
  }
  return hits;
}

// ------------------------------------------------------------------ messages

void paint_hint(Image& img, TextCache& text, std::string_view message, Rgba color, float scale) {
  if (message.empty()) {
    return;
  }
  const Pen pen{img, text, scale};
  const std::string t = pen.fit(message, pen.w() - 60.f, k_px_body);
  const float w = pen.width(t, k_px_body) + 32.f;
  const float h = pen.line(k_px_body) + 12.f;
  const float y = pen.h() - k_margin - k_bar_h - 10.f - h;
  pen.rect({(pen.w() - w) * 0.5f, y, w, h}, Rgba{12, 22, 30, 226});
  pen.put_centered(t, pen.w() * 0.5f, y + 6.f, k_px_body, color);
}

void paint_turn_banner(Image& img, TextCache& text, std::string_view words, Rgba color,
                       float show01, float scale) {
  if (show01 <= 0.f) {
    return;
  }
  const Pen pen{img, text, scale};
  constexpr float k_band = 84.f;
  const float y = pen.h() * 0.3f;
  pen.rect({0.f, y, pen.w(), k_band}, fade(Rgba{8, 16, 22, 190}, show01));
  pen.rect({0.f, y, pen.w(), 2.f}, fade(color, show01));
  pen.rect({0.f, y + k_band - 2.f, pen.w(), 2.f}, fade(color, show01));
  pen.put_centered(words, pen.w() * 0.5f, y + (k_band - pen.line(44)) * 0.5f, 44, fade(color, show01), true);
}

namespace {
struct TipLayout {
  float lead = 0.f;  ///< width of the figure or the icon
  float w = 0.f;
  float h = 0.f;
};
TipLayout lay_out(const Pen& pen, const TipView& v) {
  TipLayout l;
  l.lead = v.figure.empty() ? 26.f : pen.width(v.figure, k_px_title);
  const float words = std::max(pen.width(v.title, k_px_body), v.note.empty() ? 0.f : pen.width(v.note, k_px_small));
  l.w = 12.f + l.lead + 12.f + words + 14.f;
  l.h = v.note.empty() ? 40.f : 54.f;
  return l;
}
}  // namespace

RectI tip_size(TextCache& text, const TipView& v, float scale) {
  Image none(1, 1);
  const Pen pen{none, text, scale};
  const TipLayout l = lay_out(pen, v);
  return {0, 0, pen.at(l.w), pen.at(l.h)};
}

void paint_tip(Image& img, TextCache& text, const TipView& v, int x, int y, float scale) {
  const Pen pen{img, text, scale};
  const TipLayout l = lay_out(pen, v);
  const RectF r{static_cast<float>(x) / scale, static_cast<float>(y) / scale, l.w, l.h};
  pen.panel(r, k_card, fade(v.color, 0.8f));
  if (v.figure.empty()) {
    pen.icon(v.icon, r.x + 12.f + l.lead * 0.5f, r.y + l.h * 0.5f, 26.f, v.color);
  } else {
    pen.put(v.figure, r.x + 12.f, r.y + (l.h - pen.line(k_px_title)) * 0.5f, k_px_title, v.color, true);
  }
  const float tx = r.x + 12.f + l.lead + 12.f;
  if (v.note.empty()) {
    pen.put(v.title, tx, r.y + (l.h - pen.line(k_px_body)) * 0.5f, k_px_body, tone::bright, true);
  } else {
    pen.put(v.title, tx, r.y + 4.f, k_px_body, tone::bright, true);
    pen.put(v.note, tx, r.y + 28.f, k_px_small, tone::quiet);
  }
}

// --------------------------------------------------------------------- cards

std::vector<Hit> paint_card(Image& img, TextCache& text, const CardView& v, float scale,
                            int mouse_x, int mouse_y) {
  const Pen pen{img, text, scale};
  std::vector<Hit> hits;
  pen.rect({0.f, 0.f, pen.w(), pen.h()}, Rgba{4, 10, 14, 130});
  constexpr float k_pad = 24.f;
  constexpr float k_title = 38.f;
  const float title_h = pen.line(static_cast<int>(k_title));
  const float button_h = 48.f;
  const float noted_h = 62.f;
  const bool kit = v.mine.vehicles > 0 || v.theirs.vehicles > 0;
  const float side_h = v.sides ? 122.f + (kit ? 24.f : 0.f) : 0.f;
  float h = k_pad + title_h + (v.subtitle.empty() ? 0.f : 28.f) + 18.f + side_h;
  for (const auto& b : v.buttons) {
    h += (b.note.empty() ? button_h : noted_h) + 10.f;
  }
  h += k_pad - 10.f;
  const float w = v.sides ? 480.f : 380.f;
  const RectF r{(pen.w() - w) * 0.5f, (pen.h() - h) * 0.5f, w, h};
  pen.panel(r, Rgba{12, 22, 30, 250});
  pen.rect({r.x, r.y, r.w, 4.f}, v.color);
  const float mid = r.x + r.w * 0.5f;
  float y = r.y + k_pad;
  pen.put_centered(v.title, mid, y, static_cast<int>(k_title), v.color, true);
  y += title_h;
  if (!v.subtitle.empty()) {
    pen.put_centered(pen.fit(v.subtitle, w - 2.f * k_pad, k_px_body), mid, y, k_px_body, tone::bright);
    y += 28.f;
  }
  y += 18.f;
  if (v.sides) {
    const float half = (w - 2.f * k_pad - 12.f) * 0.5f;
    auto side = [&](const ResultSide& sd, float x, Rgba c) {
      const RectF box{x, y, half, side_h - 18.f};
      pen.rect(box, k_well);
      pen.rect({box.x, box.y, box.w, 3.f}, c);
      const float cx = x + half * 0.5f;
      pen.put_centered(pen.fit(sd.name, half - 16.f, k_px_small), cx, y + 9.f, k_px_small, mix(c, tone::bright, 0.35f));
      const float lx = x + half * 0.28f, rx = x + half * 0.72f;
      pen.put_centered(std::to_string(sd.killed), lx, y + 34.f, k_px_title, tone::bright, true);
      pen.put_centered("killed", lx, y + 68.f, k_px_small, tone::quiet);
      pen.put_centered(std::to_string(sd.wounded), rx, y + 34.f, k_px_title, tone::bright, true);
      pen.put_centered("wounded", rx, y + 68.f, k_px_small, tone::quiet);
      if (kit) {
        const std::string n = sd.vehicles == 1 ? "1 vehicle lost" : std::to_string(sd.vehicles) + " vehicles lost";
        pen.put_centered(n, cx, y + 96.f, k_px_small, tone::quiet);
      }
    };
    side(v.mine, r.x + k_pad, tone::own);
    side(v.theirs, r.x + k_pad + half + 12.f, tone::foe);
    y += side_h;
  }
  for (const auto& b : v.buttons) {
    const RectF c{r.x + k_pad, y, w - 2.f * k_pad, b.note.empty() ? button_h : noted_h};
    const RectI hit = pen.box(c);
    const bool hot = hit.contains(mouse_x, mouse_y);
    pen.panel(c, b.main ? (hot ? Rgba{30, 104, 126, 255} : Rgba{20, 78, 96, 255}) : hot ? Rgba{26, 48, 60, 255} : k_well,
              b.main || hot ? tone::own : k_edge);
    if (b.note.empty()) {
      pen.put_centered(b.label, mid, c.y + (c.h - pen.line(22)) * 0.5f, 22, tone::bright, true);
    } else {
      pen.put_centered(b.label, mid, c.y + 7.f, 22, tone::bright, true);
      pen.put_centered(b.note, mid, c.y + 35.f, k_px_small, tone::quiet);
    }
    hits.push_back({b.id, hit});
    y += c.h + 10.f;
  }
  return hits;
}

}  // namespace gsg::tactical::hud
