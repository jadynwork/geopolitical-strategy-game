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

/// Chevrons, one per level, centred on (cx, cy): the top one at the top.
void chevrons(Canvas& cv, float cx, float cy, float w, int level, Rgba color) {
  if (level <= 0) {
    cv.rect({cx - w * 0.5f, cy - 1.5f, w, 3.f}, color);
    return;
  }
  constexpr float k_pitch = 5.f;
  const float rise = w * 0.32f;
  float y = cy - (rise + 3.f + k_pitch * static_cast<float>(level - 1)) * 0.5f;
  for (int i = 0; i < level; ++i, y += k_pitch) {
    cv.fill(Polygon{{cx - w * 0.5f, y + rise}, {cx, y}, {cx + w * 0.5f, y + rise}, {cx + w * 0.5f, y + rise + 3.f},
                    {cx, y + 3.f}, {cx - w * 0.5f, y + rise + 3.f}},
            color);
  }
}

/// Chevrons and the rank's word from `x`; returns where they end.
float put_rank(Canvas& cv, const Rank& rank, float x, float y, int px) {
  if (rank.level < 0) return x;
  const Rgba c = rank_color(rank.level);
  chevrons(cv, x + 7.f, y + line(px) * 0.5f, 14.f, rank.level, c);
  put(cv, rank.name, x + 20.f, y, px, c);
  return x + 20.f + width_of(rank.name, px);
}
float rank_width(const Rank& rank, int px) { return rank.level < 0 ? 0.f : 20.f + width_of(rank.name, px); }

/// Attack and defence as two thin bars across `w`.
void power_bars(Canvas& cv, float x, float mid, float bw, float gap, float attack01, float defense01) {
  draw_glyph(cv, Glyph::Swords, {x + 6.f, mid}, 13.f, k_quiet);
  bar(cv, {x + 17.f, mid - 2.5f, bw, 5.f}, attack01, Rgba{236, 150, 96, 255});
  x += bw + 17.f + gap;
  draw_glyph(cv, Glyph::Defend, {x + 6.f, mid}, 13.f, k_quiet);
  bar(cv, {x + 17.f, mid - 2.5f, bw, 5.f}, defense01, Rgba{112, 176, 236, 255});
}

void stat_tiles(Canvas& cv, float x, float y, float w, const std::vector<StatTile>& tiles) {
  const float gap = 8.f;
  const float tw = (w - gap * static_cast<float>(tiles.size() - 1)) / static_cast<float>(tiles.size());
  for (const auto& t : tiles) {
    cv.rect({x, y, tw, k_tile_h}, k_well);
    put_centered(cv, fit(t.value, tw - 8.f, k_px_figure), x + tw * 0.5f, y + 5.f, k_px_figure, t.color, true);
    put_centered(cv, fit(t.caption, tw - 6.f, k_px_small), x + tw * 0.5f, y + 5.f + line(k_px_figure), k_px_small,
                 k_quiet);
    x += tw + gap;
  }
}

constexpr float k_tab_h = 32.f;

/// A row of choices, one of them active.
void tab_strip(Canvas& cv, RectF area, const std::vector<PanelTab>& tabs, int hovered, std::vector<ButtonHit>& hits) {
  const float tw = area.w / static_cast<float>(tabs.size());
  cv.rect(area, k_well);
  for (std::size_t i = 0; i < tabs.size(); ++i) {
    const auto& t = tabs[i];
    const RectF r{area.x + tw * static_cast<float>(i), area.y, tw, area.h};
    const bool hov = hovered == t.id && t.enabled;
    if (t.active || hov) {
      cv.panel(r, t.active ? Rgba{18, 62, 78, 255} : Rgba{26, 44, 56, 255},
               t.active ? k_own : with_alpha(k_own, 0.5f));
    }
    put_centered(cv, t.label, r.x + tw * 0.5f, r.y + (r.h - line(k_px_small)) * 0.5f, k_px_small,
                 !t.enabled ? k_off : t.active ? k_bright : k_quiet, t.active);
    if (t.enabled) hits.push_back({t.id, r});
  }
}

void action_button(Canvas& cv, RectF r, std::string_view label, bool enabled, bool hovered) {
  const bool hov = hovered && enabled;
  cv.panel(r, enabled ? (hov ? Rgba{30, 104, 126, 255} : Rgba{20, 78, 96, 255}) : k_well,
           enabled ? k_own : Rgba{60, 74, 82, 255}, hov ? 6.f : 0.f);
  put_centered(cv, label, r.x + r.w * 0.5f, r.y + (r.h - line(22)) * 0.5f, 22, enabled ? k_bright : k_off, true);
}

} // namespace

Rgba rank_color(int level) noexcept {
  return level >= 3 ? Rgba{255, 214, 110, 255} : level == 2 ? k_gold : level == 1 ? Rgba{190, 214, 226, 255} : k_quiet;
}

// ------------------------------------------------------------ battle card

namespace {
/// Height of the two facing sides: flags, names, ranks and vehicles if any.
float sides_height(const BattlePanelView& v) {
  const bool kit = v.mine.vehicles > 0 || v.theirs.vehicles > 0;
  const bool ranked = v.mine.rank.level >= 0 || v.theirs.rank.level >= 0;
  return 42.f + 8.f + line(k_px_body) + (ranked ? line(k_px_small) + 2.f : 0.f) + (kit ? line(k_px_small) : 0.f) +
         16.f;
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
    const float ry = ny + line(k_px_body) + 2.f;
    const float ky = s.rank.level < 0 ? ry - 2.f : ry + line(k_px_small);
    if (mine) {
      put(cv, name, x, ny, k_px_body, mix(c, k_bright, 0.35f));
      (void)put_rank(cv, s.rank, x, ry, k_px_small);
      put(cv, kit, x, ky, k_px_small, k_quiet);
    } else {
      put_right(cv, name, right, ny, k_px_body, mix(c, k_bright, 0.35f));
      (void)put_rank(cv, s.rank, right - rank_width(s.rank, k_px_small), ry, k_px_small);
      put_right(cv, kit, right, ky, k_px_small, k_quiet);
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
  if (!v.tabs.empty()) h += k_tab_h + 8.f;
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

  if (!v.tabs.empty()) {
    tab_strip(cv, {x, y, w, k_tab_h}, v.tabs, v.hovered, hits);
    y += k_tab_h + 8.f;
  }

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
    put(cv, fit(row.name, edge - tx, k_px_body), tx, y + std::max(v.row_h - 43.f, -3.f) * 0.5f, k_px_body, ink);
    // Second line: attack and defence bars, or level dots and a short note.
    const float sy = y + std::max(v.row_h - 43.f, -3.f) * 0.5f + 1.f + line(k_px_body);
    float sx = tx;
    if (row.attack01 >= 0.f) {
      const float bw = std::clamp((edge - tx - 48.f) * 0.5f, 20.f, 52.f);
      power_bars(cv, sx, sy + 7.f, bw, 11.f, row.attack01, row.defense01);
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
    stat_tiles(cv, x, y, w, v.tiles);
    y += k_tile_h + 10.f;
  }
  if (!v.action.empty()) {
    const RectF r{x, y, w, k_action_h};
    action_button(cv, r, v.action, v.action_enabled, v.hovered == v.action_id);
    if (v.action_enabled) hits.push_back({v.action_id, r});
    y += k_action_h + 6.f;
  }
  if (!v.action_note.empty()) {
    put_centered(cv, fit(v.action_note, w, k_px_small), x + w * 0.5f, y, k_px_small, v.action_note_color);
  }
  return hits;
}

// ----------------------------------------------------------- company card

namespace {
constexpr float k_duo_h = 38.f;                        // the Favor and Refill buttons
constexpr float k_gear_head = 24.f;
constexpr float k_gear_side = 34.f;                    // icon column without headings
constexpr float k_gear_gap = 8.f;
constexpr std::size_t k_chips_per_line = 3;
float chip_height(const CompanyPanelView& v) { return v.compact ? 46.f : 62.f; }
/// A unit type with more choices than fit on a line wraps.
float chips_height(const CompanyPanelView& v, const GearRow& row) {
  const auto lines = std::max<std::size_t>(1, (row.chips.size() + k_chips_per_line - 1) / k_chips_per_line);
  return static_cast<float>(lines) * (chip_height(v) + 6.f) - 6.f;
}
} // namespace

float company_panel_height(const CompanyPanelView& v) {
  float h = k_pad + line(k_px_title) + line(k_px_small) + 12.f;
  h += line(k_px_body) + 6.f + 7.f + 4.f + line(k_px_small) + 10.f;     // rank
  h += k_duo_h + 14.f;
  for (const auto& row : v.rows) h += (v.headless ? 0.f : k_gear_head) + chips_height(v, row) + k_gear_gap;
  h += line(k_px_small) + 10.f;                                         // hint line, always reserved
  if (!v.tiles.empty()) h += k_tile_h + 10.f;
  if (!v.action.empty()) h += k_action_h + 6.f;
  if (!v.action_note.empty()) h += line(k_px_small) + 2.f;
  return h + 10.f;
}

std::vector<ButtonHit> paint_company_panel(draw::Image& image, RectF a, const CompanyPanelView& v, float scale) {
  Canvas cv(image, scale);
  std::vector<ButtonHit> hits;
  a.h = company_panel_height(v);
  cv.panel(a, k_card, k_edge, 3.f);
  const float x = a.x + k_pad;
  const float w = a.w - 2.f * k_pad;
  const float right = x + w;
  float y = a.y + k_pad;

  const float money_w = width_of(v.money, k_px_title);
  put_bold(cv, fit(v.title, w - money_w - 16.f, k_px_title), x, y, k_px_title, k_bright);
  put_bold(cv, v.money, right - money_w - 1.f, y, k_px_title, k_gold);
  y += line(k_px_title);
  put(cv, fit(v.subtitle, w - width_of("to spend", k_px_small) - 16.f, k_px_small), x, y, k_px_small, k_quiet);
  put_right(cv, "to spend", right, y, k_px_small, k_quiet);
  y += line(k_px_small) + 12.f;

  // Rank, and the way to the next one.
  std::string hint = v.hint;
  const float after = put_rank(cv, v.rank, x, y, k_px_body);
  if (v.favored) draw_glyph(cv, Glyph::Star, {after + 16.f, y + line(k_px_body) * 0.5f}, 16.f, k_gold);
  put_right(cv, v.morale, right, y, k_px_body, v.morale_color);
  y += line(k_px_body) + 6.f;
  bar(cv, {x, y, w, 7.f}, v.progress01, rank_color(v.rank.level));
  y += 7.f + 4.f;
  put(cv, fit(v.rank_note, w, k_px_small), x, y, k_px_small, k_quiet);
  y += line(k_px_small) + 10.f;

  // Favor and Refill.
  const float half = (w - 8.f) * 0.5f;
  {
    const RectF fav{x, y, half, k_duo_h};
    const bool hov = v.hovered == v.favor_id;
    cv.panel(fav, v.favored ? Rgba{56, 46, 24, 255} : hov ? Rgba{26, 66, 82, 255} : k_well,
             v.favored ? k_gold : with_alpha(k_own, hov ? 1.f : 0.75f));
    const float tw = width_of(v.favor_label, k_px_body) + 24.f;
    const float tx = fav.x + (half - tw) * 0.5f;
    draw_glyph(cv, Glyph::Star, {tx + 8.f, fav.y + k_duo_h * 0.5f}, 17.f, v.favored ? k_gold : k_quiet);
    put(cv, v.favor_label, tx + 24.f, fav.y + (k_duo_h - line(k_px_body)) * 0.5f, k_px_body, k_bright);
    hits.push_back({v.favor_id, fav});
    if (hov) hint = v.favor_hint;
    const RectF refill{x + half + 8.f, y, half, k_duo_h};
    small_button(cv, refill, fit(v.refill_label, half - 12.f, k_px_body), v.refill_enabled, v.hovered == v.refill_id);
    hits.push_back({v.refill_id, refill});
    if (v.hovered == v.refill_id) hint = v.refill_hint;
  }
  y += k_duo_h + 14.f;

  // One line of choices per unit type.
  const float ch = chip_height(v);
  for (const auto& row : v.rows) {
    float cx = x;
    if (v.headless) {
      draw_glyph(cv, row.glyph, {x + 12.f, y + ch * 0.5f}, 24.f, k_own);
      cx += k_gear_side;
    } else {
      draw_glyph(cv, row.glyph, {x + 9.f, y + 10.f}, 20.f, k_own);
      put(cv, row.name, x + 26.f, y - 1.f, k_px_small, k_bright);
      put_right(cv, row.count, right, y - 1.f, k_px_small, k_quiet);
      y += k_gear_head;
    }
    constexpr float n = static_cast<float>(k_chips_per_line);
    const float cw = (right - cx - 6.f * (n - 1.f)) / n;
    for (std::size_t i = 0; i < row.chips.size(); ++i) {
      const auto& c = row.chips[i];
      const RectF r{cx + (cw + 6.f) * static_cast<float>(i % k_chips_per_line),
                    y + (ch + 6.f) * static_cast<float>(i / k_chips_per_line), cw, ch};
      const bool hov = v.hovered == c.id;
      const Rgba edge = c.chosen ? k_gold : c.in_use ? k_own : hov && c.enabled ? with_alpha(k_own, 0.8f)
                                                                              : Rgba{60, 80, 92, 255};
      cv.panel(r, c.chosen   ? Rgba{48, 40, 22, 255}
                  : c.in_use ? Rgba{16, 52, 66, 255}
                  : hov && c.enabled ? Rgba{28, 48, 60, 255} : k_well,
               edge, c.chosen ? 3.f : 0.f);
      const bool on = c.enabled || c.in_use;
      put(cv, fit(c.name, cw - 14.f, k_px_small), r.x + 8.f, r.y + 3.f, k_px_small, on ? k_bright : k_off);
      float sy = r.y + 3.f + line(k_px_small);
      if (!v.compact) {
        power_bars(cv, r.x + 6.f, sy + 7.f, (cw - 12.f - 34.f - 6.f) * 0.5f, 6.f, c.attack01, c.defense01);
        sy += 15.f;
      }
      put(cv, fit(c.status, cw - 14.f, k_px_small), r.x + 8.f, sy, k_px_small, c.status_color);
      hits.push_back({c.id, r});
      if (hov && !c.hint.empty()) hint = c.hint;
    }
    y += chips_height(v, row) + k_gear_gap;
  }
  put(cv, fit(hint, w, k_px_small), x, y, k_px_small, k_quiet);
  y += line(k_px_small) + 10.f;

  if (!v.tiles.empty()) {
    stat_tiles(cv, x, y, w, v.tiles);
    y += k_tile_h + 10.f;
  }
  if (!v.action.empty()) {
    const RectF r{x, y, w, k_action_h};
    action_button(cv, r, v.action, v.action_enabled, v.hovered == v.action_id);
    if (v.action_enabled) hits.push_back({v.action_id, r});
    y += k_action_h + 6.f;
  }
  if (!v.action_note.empty()) {
    put_centered(cv, fit(v.action_note, w, k_px_small), x + w * 0.5f, y, k_px_small, v.action_note_color);
  }
  return hits;
}

// --------------------------------------------------------- vehicle designer

namespace {
constexpr float k_preview_h = 56.f;
constexpr float k_trait_h = 34.f;
constexpr float k_design_chip_h = 42.f;
} // namespace

float design_panel_height(const DesignPanelView& v) {
  float h = k_pad + line(k_px_title) + line(k_px_small) + 10.f;
  h += 2.f * k_tab_h + 6.f + 8.f;
  h += k_preview_h + 6.f;
  h += static_cast<float>(v.traits.size()) * k_trait_h + 6.f;
  if (!v.designs.empty()) h += k_design_chip_h + 8.f;
  if (!v.tiles.empty()) h += k_tile_h + 8.f;
  h += k_action_h + 4.f + line(k_px_small);
  return h + 8.f;
}

std::vector<ButtonHit> paint_design_panel(draw::Image& image, RectF a, const DesignPanelView& v, float scale) {
  Canvas cv(image, scale);
  std::vector<ButtonHit> hits;
  a.h = design_panel_height(v);
  cv.panel(a, k_card, k_edge, 3.f);
  const float x = a.x + k_pad;
  const float w = a.w - 2.f * k_pad;
  const float right = x + w;
  float y = a.y + k_pad;
  const float money_w = width_of(v.money, k_px_title);
  put_bold(cv, fit(v.title, w - money_w - 16.f, k_px_title), x, y, k_px_title, k_bright);
  put_bold(cv, v.money, right - money_w - 1.f, y, k_px_title, k_gold);
  y += line(k_px_title);
  put(cv, fit(v.subtitle, w - width_of("to spend", k_px_small) - 16.f, k_px_small), x, y, k_px_small, k_quiet);
  put_right(cv, "to spend", right, y, k_px_small, k_quiet);
  y += line(k_px_small) + 10.f;
  tab_strip(cv, {x, y, w, k_tab_h}, v.kinds, v.hovered, hits);
  y += k_tab_h + 6.f;
  tab_strip(cv, {x, y, w, k_tab_h}, v.generations, v.hovered, hits);
  y += k_tab_h + 8.f;

  // The vehicle on a stand, its name beside it.
  cv.rect({x, y, w, k_preview_h}, k_well);
  draw_miniature(cv, v.vehicle, {x + 62.f, y + k_preview_h - 18.f}, 66.f, k_own, false);
  const float nx = x + 128.f;
  put_bold(cv, fit(v.name, right - nx - 10.f, 22), nx, y + 4.f, 22, k_bright);
  put(cv, fit(v.summary, right - nx - width_of(v.points_left, k_px_small) - 22.f, k_px_small), nx, y + 4.f + line(22),
      k_px_small, k_quiet);
  put_right(cv, v.points_left, right - 10.f, y + 4.f + line(22), k_px_small, k_gold);
  y += k_preview_h + 6.f;

  for (const auto& t : v.traits) {
    const float mid = y + k_trait_h * 0.5f;
    draw_glyph(cv, t.glyph, {x + 11.f, mid}, 20.f, k_own);
    put(cv, t.name, x + 30.f, mid - line(k_px_body) * 0.5f, k_px_body, k_bright);
    constexpr float k_step = 28.f;
    const float effect_w = 54.f;
    const RectF plus{right - effect_w - k_step, mid - k_step * 0.5f, k_step, k_step};
    const float bar_x = x + 126.f + k_step + 8.f;
    const RectF minus{x + 126.f, plus.y, k_step, k_step};
    small_button(cv, minus, "-", t.minus_enabled, v.hovered == t.minus_id);
    small_button(cv, plus, "+", t.plus_enabled, v.hovered == t.plus_id);
    if (t.minus_enabled) hits.push_back({t.minus_id, minus});
    if (t.plus_enabled) hits.push_back({t.plus_id, plus});
    const float gap = 4.f;
    const float seg = (plus.x - 8.f - bar_x - gap * static_cast<float>(t.max_points - 1)) /
                      static_cast<float>(t.max_points);
    for (int i = 0; i < t.max_points; ++i) {
      const RectF s{bar_x + (seg + gap) * static_cast<float>(i), mid - 6.f, seg, 12.f};
      cv.rect(s, i < t.points ? (i >= t.ordinary ? k_gold : k_own) : Rgba{44, 60, 70, 255});
    }
    put_right(cv, t.effect, right, mid - line(k_px_body) * 0.5f, k_px_body, t.effect_color);
    y += k_trait_h;
  }
  y += 6.f;

  if (!v.designs.empty()) {
    constexpr float k_gap = 6.f;
    const float cw = (w - 2.f * k_gap) / 3.f;
    float cx = x;
    for (const auto& d : v.designs) {
      const RectF r{cx, y, cw, k_design_chip_h};
      const bool hov = v.hovered == d.id;
      cv.panel(r, d.active ? Rgba{16, 52, 66, 255} : hov ? Rgba{28, 48, 60, 255} : k_well,
               d.active ? k_own : hov ? with_alpha(k_own, 0.8f) : Rgba{60, 80, 92, 255});
      put(cv, fit(d.name, cw - 14.f, k_px_small), r.x + 8.f, r.y + 1.f, k_px_small, k_bright);
      put(cv, fit(d.status, cw - 14.f, k_px_small), r.x + 8.f, r.y + 1.f + line(k_px_small), k_px_small, k_quiet);
      hits.push_back({d.id, r});
      cx += cw + k_gap;
    }
    y += k_design_chip_h + 8.f;
  }
  if (!v.tiles.empty()) {
    stat_tiles(cv, x, y, w, v.tiles);
    y += k_tile_h + 8.f;
  }
  const RectF r{x, y, w, k_action_h};
  action_button(cv, r, v.progress01 >= 0.f ? "" : v.action, v.action_enabled, v.hovered == v.action_id);
  if (v.progress01 >= 0.f) {
    cv.rect({r.x + 1.f, r.y + 1.f, (r.w - 2.f) * std::clamp(v.progress01, 0.f, 1.f), r.h - 2.f},
            Rgba{20, 78, 96, 255});
    put_centered(cv, v.action, r.x + r.w * 0.5f, r.y + (r.h - line(22)) * 0.5f, 22, k_bright, true);
  }
  if (v.action_enabled) hits.push_back({v.action_id, r});
  y += k_action_h + 4.f;
  put_centered(cv, fit(v.action_note, w, k_px_small), x + w * 0.5f, y, k_px_small, v.action_note_color);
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
    const std::string name = fit(u.name, tw - (u.favored ? 24.f : 0.f), k_px_body);
    put_bold(cv, name, tx, y, k_px_body, k_bright);
    if (u.favored) {
      draw_glyph(cv, Glyph::Star, {tx + width_of(name, k_px_body) + 14.f, y + line(k_px_body) * 0.5f}, 15.f, k_gold);
    }
    put(cv, fit(u.status, tw, k_px_small), tx, y + 24.f, k_px_small, k_quiet);
    float sx = put_rank(cv, u.rank, tx, y + 45.f, k_px_small);
    if (u.rank.level >= 0) sx += 12.f;
    const bool well = u.warning.empty();
    put(cv, fit(well ? u.strength : u.warning, tx + tw - sx, k_px_small), sx, y + 45.f, k_px_small,
        well ? k_quiet : k_tone_warn);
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
