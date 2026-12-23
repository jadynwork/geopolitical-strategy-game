#include "gsg/tacmap/panels.hpp"

#include <algorithm>
#include <cmath>

namespace gsg::tacmap {

namespace {

constexpr Rgba k_card{12, 22, 30, 246};
constexpr Rgba k_edge{70, 104, 120, 230};
constexpr Rgba k_rule{70, 96, 110, 160};
constexpr Rgba k_well{24, 38, 48, 255};
constexpr Rgba k_bright{238, 244, 248, 255};
constexpr Rgba k_quiet{166, 184, 194, 255};
constexpr Rgba k_off{110, 122, 130, 255};
constexpr Rgba k_own{94, 214, 236, 255};
constexpr Rgba k_foe{236, 84, 78, 255};
constexpr Rgba k_gold{226, 178, 74, 255};

constexpr int k_px_title = 26;
constexpr int k_px_body = 19;
constexpr int k_px_small = 16;
constexpr int k_px_figure = 24;
constexpr float k_pad = 18.f;

constexpr text::Face k_ui = text::Face::Ui;

float width_of(std::string_view s, int px) {
  return static_cast<float>(Canvas::text_width(s, px, k_ui));
}
float line(int px) { return static_cast<float>(Canvas::line_height(px, k_ui)); }

void put(Canvas& cv, std::string_view s, float x, float y, int px, Rgba c) {
  cv.text(s, x, y, px, c, k_ui, false);
}
/// Heavier text: the face has one weight, so it is struck twice.
void put_bold(Canvas& cv, std::string_view s, float x, float y, int px, Rgba c) {
  cv.text(s, x, y, px, c, k_ui, false);
  cv.text(s, x + 1.f, y, px, c, k_ui, false);
}
void put_right(Canvas& cv, std::string_view s, float right, float y, int px, Rgba c) {
  put(cv, s, right - width_of(s, px), y, px, c);
}
void put_centered(Canvas& cv, std::string_view s, float cx, float y, int px, Rgba c, bool bold = false) {
  const float x = cx - width_of(s, px) * 0.5f;
  if (bold) {
    put_bold(cv, s, x, y, px, c);
  } else {
    put(cv, s, x, y, px, c);
  }
}

/// `s` cut with "..." so it fits `width`.
std::string fit(std::string_view s, float width, int px) {
  if (width_of(s, px) <= width) return std::string(s);
  std::string cut(s);
  while (!cut.empty() && width_of(cut + "...", px) > width) {
    // Whole UTF-8 characters only.
    do {
      cut.pop_back();
    } while (!cut.empty() && (static_cast<unsigned char>(cut.back()) & 0x80u) != 0 &&
             (static_cast<unsigned char>(cut.back()) & 0xC0u) != 0xC0u);
    if (!cut.empty() && (static_cast<unsigned char>(cut.back()) & 0xC0u) == 0xC0u) cut.pop_back();
  }
  while (!cut.empty() && cut.back() == ' ') cut.pop_back();
  return cut + "...";
}

void bar(Canvas& cv, RectF r, float share, Rgba color) {
  cv.rect(r, Rgba{44, 60, 70, 255});
  cv.rect({r.x, r.y, r.w * std::clamp(share, 0.f, 1.f), r.h}, color);
}

void small_button(Canvas& cv, RectF r, std::string_view label, bool enabled, bool hovered) {
  cv.panel(r, hovered && enabled ? Rgba{26, 66, 82, 255} : k_well,
           enabled ? with_alpha(k_own, hovered ? 1.f : 0.75f) : Rgba{60, 74, 82, 255});
  put_centered(cv, label, r.x + r.w * 0.5f, r.y + (r.h - line(k_px_body)) * 0.5f, k_px_body,
               enabled ? k_bright : k_off);
}

constexpr float k_tile_h = 58.f;
constexpr float k_action_h = 46.f;

} // namespace

// ------------------------------------------------------------ battle card

namespace {
/// Height of the two facing sides: flags, names, and vehicles if any.
float sides_height(const BattlePanelView& v) {
  const bool kit = v.mine.vehicles > 0 || v.theirs.vehicles > 0;
  return 42.f + 8.f + line(k_px_body) + (kit ? line(k_px_small) : 0.f) + 16.f;
}
} // namespace

float battle_panel_height(const BattlePanelView& v) {
  float h = k_pad + line(k_px_title) + line(k_px_body) + 14.f; // heading
  h += sides_height(v);
  h += 14.f + 6.f + line(k_px_body) + 16.f;                    // balance
  h += 2.f * (66.f + 10.f);
  if (!v.stake.empty()) h += 4.f + line(k_px_small);
  return h + k_pad - 6.f;
}

std::vector<ButtonHit> paint_battle_panel(draw::Image& image, RectF a, const BattlePanelView& v,
                                          float scale) {
  Canvas cv(image, scale);
  std::vector<ButtonHit> hits;
  a.h = battle_panel_height(v);
  cv.panel(a, k_card, k_edge, 3.f);
  const float x = a.x + k_pad;
  const float w = a.w - 2.f * k_pad;
  const float right = x + w;
  float y = a.y + k_pad;
  put_bold(cv, fit(v.title, w, k_px_title), x, y, k_px_title, k_bright);
  y += line(k_px_title);
  put(cv, fit(v.subtitle, w, k_px_body), x, y, k_px_body, k_quiet);
  y += line(k_px_body) + 14.f;

  // The two sides face each other: the player left, the enemy right.
  constexpr float k_flag_h = 42.f;
  constexpr float k_flag_w = k_flag_h * 1.3f;
  const float half = w * 0.5f - 14.f;
  auto side = [&](const BattleSide& s, bool mine) {
    const Rgba c = mine ? k_own : k_foe;
    draw_flag_badge(cv, {mine ? x : right - k_flag_w, y}, k_flag_h, s.glyph, c, false);
    const std::string men = std::to_string(s.men);
    const float men_w = width_of(men, k_px_title) + 6.f;
    const float unit_w = width_of("men", k_px_small);
    const float mx = mine ? x + k_flag_w + 12.f : right - k_flag_w - 12.f - men_w - unit_w;
    const float men_y = y + (k_flag_h - line(k_px_title)) * 0.5f;
    put_bold(cv, men, mx, men_y, k_px_title, k_bright);
    put(cv, "men", mx + men_w, men_y + line(k_px_title) - line(k_px_small) - 3.f, k_px_small, k_quiet);
    const std::string name = fit(s.name, half, k_px_body);
    const std::string kit = s.vehicles > 0 ? std::to_string(s.vehicles) + (s.vehicles == 1 ? " vehicle" : " vehicles") : "";
    const float ny = y + k_flag_h + 8.f;
    if (mine) {
      put(cv, name, x, ny, k_px_body, mix(c, k_bright, 0.35f));
      put(cv, kit, x, ny + line(k_px_body), k_px_small, k_quiet);
    } else {
      put_right(cv, name, right, ny, k_px_body, mix(c, k_bright, 0.35f));
      put_right(cv, kit, right, ny + line(k_px_body), k_px_small, k_quiet);
    }
  };
  side(v.mine, true);
  side(v.theirs, false);
  put_centered(cv, "vs", x + w * 0.5f, y + (k_flag_h - line(k_px_body)) * 0.5f, k_px_body, k_quiet);
  y += sides_height(v);

  // Who is stronger, as one split bar.
  const float cut = std::clamp(v.balance01, 0.04f, 0.96f) * w;
  cv.rect({x, y, cut - 1.5f, 14.f}, k_own);
  cv.rect({x + cut + 1.5f, y, w - cut - 1.5f, 14.f}, k_foe);
  cv.rect({x + w * 0.5f - 0.5f, y - 3.f, 1.f, 20.f}, with_alpha(k_bright, 0.8f));
  y += 14.f + 6.f;
  put_centered(cv, v.verdict, x + w * 0.5f, y, k_px_body,
               v.balance01 > 0.55f ? k_tone_good : v.balance01 < 0.45f ? k_tone_bad : k_tone_warn, true);
  y += line(k_px_body) + 16.f;

  auto button = [&](int id, Rgba accent, Rgba fill, Glyph glyph, std::string_view title, const std::string& note,
                    bool enabled) {
    const RectF r{x, y, w, 66.f};
    const bool hov = v.hovered_button == id && enabled;
    const float on = enabled ? 1.f : 0.4f;
    cv.panel(r, hov ? mix(fill, accent, 0.2f) : fill, with_alpha(accent, on), hov ? 6.f : 2.f);
    draw_glyph(cv, glyph, {r.x + 36.f, r.y + r.h * 0.5f}, 36.f, with_alpha(accent, on));
    put_bold(cv, title, r.x + 70.f, r.y + 9.f, 22, with_alpha(accent, on));
    put(cv, fit(note, r.w - 82.f, k_px_small), r.x + 70.f, r.y + 9.f + line(22), k_px_small,
        with_alpha(k_bright, enabled ? 0.85f : 0.4f));
    hits.push_back({id, r});
    y += r.h + 10.f;
  };
  button(k_button_fight, k_own, Rgba{14, 40, 52, 255}, Glyph::Grid, "Fight it yourself", v.fight_note,
         v.fight_available);
  button(k_button_auto, k_gold, Rgba{44, 36, 20, 255}, Glyph::Swords, "Auto-resolve", v.auto_note, true);
  if (!v.stake.empty()) {
    y += 4.f;
    put_centered(cv, fit(v.stake, w, k_px_small), x + w * 0.5f, y, k_px_small, k_quiet);
  }
  return hits;
}

// ------------------------------------------------------------- build card

float build_panel_height(const BuildPanelView& v) {
  float h = k_pad + line(k_px_title) + line(k_px_small) + 12.f;
  h += static_cast<float>(v.rows.size()) * v.row_h;
  h += 6.f + line(k_px_small) + 10.f; // hint line, always reserved
  if (!v.tiles.empty()) h += k_tile_h + 10.f;
  if (!v.action.empty()) h += k_action_h + 6.f;
  if (!v.action_note.empty()) h += line(k_px_small) + 2.f;
  return h + 10.f;
}

std::vector<ButtonHit> paint_build_panel(draw::Image& image, RectF a, const BuildPanelView& v,
                                         float scale) {
  Canvas cv(image, scale);
  std::vector<ButtonHit> hits;
  a.h = build_panel_height(v);
  cv.panel(a, k_card, k_edge, 3.f);
  const float x = a.x + k_pad;
  const float w = a.w - 2.f * k_pad;
  const float right = x + w;
  float y = a.y + k_pad;

  // Title left, the money to spend right.
  const float money_w = width_of(v.money, k_px_title);
  put_bold(cv, fit(v.title, w - money_w - 16.f, k_px_title), x, y, k_px_title, k_bright);
  put_bold(cv, v.money, right - money_w - 1.f, y, k_px_title, k_gold);
  y += line(k_px_title);
  put(cv, fit(v.subtitle, w - width_of("to spend", k_px_small) - 16.f, k_px_small), x, y, k_px_small, k_quiet);
  put_right(cv, "to spend", right, y, k_px_small, k_quiet);
  y += line(k_px_small) + 12.f;

  std::string hint = v.hint;
  for (const auto& row : v.rows) {
    const RectF rr{a.x + 6.f, y, a.w - 12.f, v.row_h};
    if (rr.contains(v.pointer.x, v.pointer.y)) {
      cv.rect(rr, Rgba{30, 48, 60, 255});
      if (!row.hint.empty()) hint = row.hint;
    }
    const Rgba ink = row.dim ? k_quiet : k_bright;
    draw_glyph(cv, row.glyph, {x + 15.f, y + v.row_h * 0.5f}, 30.f, row.dim ? k_off : k_own);
    float edge = right;
    if (!row.price.empty()) {
      put_right(cv, row.price, edge, y + (v.row_h - line(k_px_body)) * 0.5f, k_px_body, ink);
      edge -= 58.f;
    }
    if (row.plus_id != 0) {
      constexpr float k_step = 30.f;
      const float by = y + (v.row_h - k_step) * 0.5f;
      const RectF plus{edge - k_step, by, k_step, k_step};
      const RectF minus{edge - 2.f * k_step - 30.f, by, k_step, k_step};
      small_button(cv, plus, "+", row.plus_enabled, v.hovered == row.plus_id);
      small_button(cv, minus, "-", row.minus_enabled, v.hovered == row.minus_id);
      put_centered(cv, std::to_string(row.count), edge - k_step - 15.f, y + (v.row_h - line(22)) * 0.5f, 22, ink,
                   !row.dim);
      if (row.plus_enabled) hits.push_back({row.plus_id, plus});
      if (row.minus_enabled) hits.push_back({row.minus_id, minus});
      edge = minus.x - 8.f;
    }
    if (!row.button.empty()) {
      const float bw = width_of(row.button, k_px_body) + 22.f;
      const RectF b{edge - bw, y + (v.row_h - 34.f) * 0.5f, bw, 34.f};
      small_button(cv, b, row.button, row.button_enabled, v.hovered == row.button_id);
      if (row.button_enabled) hits.push_back({row.button_id, b});
      edge = b.x - 8.f;
    }
    const float tx = x + 42.f;
    put(cv, fit(row.name, edge - tx, k_px_body), tx, y + (v.row_h - 43.f) * 0.5f, k_px_body, ink);
    // Second line: attack and defence bars, or level dots and a short note.
    const float sy = y + (v.row_h - 43.f) * 0.5f + 1.f + line(k_px_body);
    float sx = tx;
    if (row.attack01 >= 0.f) {
      const float bw = std::clamp((edge - tx - 48.f) * 0.5f, 20.f, 52.f);
      const float mid = sy + 7.f;
      draw_glyph(cv, Glyph::Swords, {sx + 6.f, mid}, 13.f, k_quiet);
      bar(cv, {sx + 17.f, mid - 2.5f, bw, 5.f}, row.attack01, Rgba{236, 150, 96, 255});
      sx += bw + 28.f;
      draw_glyph(cv, Glyph::Defend, {sx + 6.f, mid}, 13.f, k_quiet);
      bar(cv, {sx + 17.f, mid - 2.5f, bw, 5.f}, row.defense01, Rgba{112, 176, 236, 255});
    } else {
      for (int i = 0; i < row.max_level; ++i) {
        const Pt c{sx + 5.f, sy + 8.f};
        if (i < row.level) {
          cv.circle(c, 4.5f, k_own);
        } else {
          cv.ring(c, 4.f, 1.4f, k_off);
        }
        sx += 14.f;
      }
      if (row.max_level > 0) sx += 6.f;
      put(cv, fit(row.note, edge - sx, k_px_small), sx, sy - 2.f, k_px_small, row.note_color);
    }
    y += v.row_h;
  }
  y += 6.f;
  put(cv, fit(hint, w, k_px_small), x, y, k_px_small, k_quiet);
  y += line(k_px_small) + 10.f;

  if (!v.tiles.empty()) {
    const float gap = 8.f;
    const float tw = (w - gap * static_cast<float>(v.tiles.size() - 1)) / static_cast<float>(v.tiles.size());
    float cx = x;
    for (const auto& t : v.tiles) {
      cv.rect({cx, y, tw, k_tile_h}, k_well);
      put_centered(cv, fit(t.value, tw - 8.f, k_px_figure), cx + tw * 0.5f, y + 5.f, k_px_figure, t.color, true);
      put_centered(cv, fit(t.caption, tw - 6.f, k_px_small), cx + tw * 0.5f, y + 5.f + line(k_px_figure), k_px_small,
                   k_quiet);
      cx += tw + gap;
    }
    y += k_tile_h + 10.f;
  }
  if (!v.action.empty()) {
    const RectF r{x, y, w, k_action_h};
    const bool hov = v.hovered == v.action_id && v.action_enabled;
    cv.panel(r, v.action_enabled ? (hov ? Rgba{30, 104, 126, 255} : Rgba{20, 78, 96, 255}) : k_well,
             v.action_enabled ? k_own : Rgba{60, 74, 82, 255}, hov ? 6.f : 0.f);
    put_centered(cv, v.action, r.x + r.w * 0.5f, r.y + (r.h - line(22)) * 0.5f, 22,
                 v.action_enabled ? k_bright : k_off, true);
    if (v.action_enabled) hits.push_back({v.action_id, r});
    y += k_action_h + 6.f;
  }
  if (!v.action_note.empty()) {
    put_centered(cv, fit(v.action_note, w, k_px_small), x + w * 0.5f, y, k_px_small, v.action_note_color);
  }
  return hits;
}

// --------------------------------------------------------------- unit bar

namespace {
constexpr float k_cmd_w = 88.f;
constexpr float k_cmd_h = 68.f;
constexpr float k_cmd_gap = 6.f;
constexpr float k_unit_w = 330.f;
constexpr float k_bar_pad = 8.f;
} // namespace

RectF unit_bar_rect(const UnitBarView& v, float screen_w, float screen_h) {
  const float n = static_cast<float>(v.buttons.size());
  float w = 2.f * k_bar_pad + n * k_cmd_w + std::max(0.f, n - 1.f) * k_cmd_gap;
  if (v.unit) w += k_unit_w + 10.f;
  const float h = k_cmd_h + 2.f * k_bar_pad;
  return {std::max(8.f, (screen_w - w) * 0.5f), screen_h - h - 12.f, w, h};
}

std::vector<ButtonHit> paint_unit_bar(draw::Image& image, const UnitBarView& v, float scale) {
  Canvas cv(image, scale);
  std::vector<ButtonHit> hits;
  const RectF r = unit_bar_rect(v, cv.width(), cv.height());
  cv.panel(r, k_card, k_edge);
  float x = r.x + k_bar_pad;
  const float y = r.y + k_bar_pad;
  if (v.unit) {
    const auto& u = *v.unit;
    draw_flag_badge(cv, {x + 4.f, y + 8.f}, 38.f, u.glyph, k_own, true);
    bar(cv, {x + 4.f, y + 54.f, 38.f * 1.3f, 5.f}, u.strength01, u.strength01 > 0.5f ? k_own : k_tone_warn);
    const float tx = x + 66.f;
    const float tw = k_unit_w - 72.f;
    put_bold(cv, fit(u.name, tw, k_px_body), tx, y, k_px_body, k_bright);
    put(cv, fit(u.status, tw, k_px_small), tx, y + 24.f, k_px_small, k_quiet);
    if (u.warning.empty()) {
      put(cv, fit(u.strength, tw, k_px_small), tx, y + 45.f, k_px_small, k_quiet);
    } else {
      put(cv, fit(u.warning, tw, k_px_small), tx, y + 45.f, k_px_small, k_tone_warn);
    }
    x += k_unit_w + 4.f;
    cv.rect({x, y + 4.f, 1.f, k_cmd_h - 8.f}, k_rule);
    x += 6.f;
  }
  for (const auto& b : v.buttons) {
    const RectF c{x, y, k_cmd_w, k_cmd_h};
    const bool hov = v.hovered == b.id;
    if (b.active || hov) {
      cv.panel(c, b.active ? Rgba{18, 62, 78, 255} : Rgba{26, 44, 56, 255}, b.active ? k_own : with_alpha(k_own, 0.5f),
               b.active ? 4.f : 0.f);
    }
    const Rgba ink = b.active || hov ? k_bright : Rgba{206, 220, 228, 255};
    draw_glyph(cv, b.glyph, {c.x + c.w * 0.5f, c.y + 24.f}, 30.f, b.active || hov ? k_own : ink);
    put_centered(cv, b.label, c.x + c.w * 0.5f, c.y + c.h - line(k_px_small) - 4.f, k_px_small, ink);
    put(cv, b.key, c.x + 6.f, c.y + 3.f, 13, Rgba{130, 148, 158, 255});
    hits.push_back({b.id, c});
    x += k_cmd_w + k_cmd_gap;
  }
  return hits;
}

// -------------------------------------------------------------- news list

namespace {
constexpr float k_news_row = 32.f;
} // namespace

float news_height(std::size_t rows) { return static_cast<float>(rows) * (k_news_row + 4.f); }

void paint_news(draw::Image& image, RectF a, const std::vector<NewsRow>& rows, float scale) {
  Canvas cv(image, scale);
  float y = a.y;
  for (const auto& row : rows) {
    cv.rect({a.x, y, a.w, k_news_row}, Rgba{12, 22, 30, 226});
    cv.rect({a.x, y, 4.f, k_news_row}, row.color);
    const float ty = y + (k_news_row - line(k_px_small)) * 0.5f;
    const float vw = row.value.empty() ? 0.f : width_of(row.value, k_px_small) + 10.f;
    put(cv, fit(row.text, a.w - 24.f - vw, k_px_small), a.x + 14.f, ty, k_px_small, k_bright);
    put_right(cv, row.value, a.x + a.w - 10.f, ty, k_px_small, k_quiet);
    y += k_news_row + 4.f;
  }
}

void paint_toast(draw::Image& image, float cx, float bottom, std::string_view message, float scale) {
  if (message.empty()) return;
  Canvas cv(image, scale);
  const std::string s = fit(message, cv.width() - 60.f, k_px_body);
  const float w = width_of(s, k_px_body) + 28.f;
  const float h = line(k_px_body) + 12.f;
  cv.rect({cx - w * 0.5f, bottom - h, w, h}, Rgba{12, 22, 30, 226});
  put_centered(cv, s, cx, bottom - h + 6.f, k_px_body, k_bright);
}

} // namespace gsg::tacmap
