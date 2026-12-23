#include "gsg/tacmap/uprising.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace gsg::tacmap {

namespace {

// The war room cards' colours and sizes (panels.cpp).
constexpr Rgba k_card{12, 22, 30, 246};
constexpr Rgba k_edge{70, 104, 120, 230};
constexpr Rgba k_rule{70, 96, 110, 160};
constexpr Rgba k_bright{238, 244, 248, 255};
constexpr Rgba k_quiet{166, 184, 194, 255};
constexpr Rgba k_own{94, 214, 236, 255};
constexpr Rgba k_foe{236, 84, 78, 255};
constexpr int k_px_title = 26;
constexpr int k_px_body = 19;
constexpr int k_px_small = 16;
constexpr float k_pad = 18.f;
constexpr float k_town_h = 30.f;
constexpr float k_cause_h = 38.f;
constexpr float k_button_h = 46.f;
constexpr text::Face k_ui = text::Face::Ui;

float width_of(std::string_view s, int px) { return static_cast<float>(Canvas::text_width(s, px, k_ui)); }
float line(int px) { return static_cast<float>(Canvas::line_height(px, k_ui)); }
void put(Canvas& cv, std::string_view s, float x, float y, int px, Rgba c) { cv.text(s, x, y, px, c, k_ui, false); }
void put_bold(Canvas& cv, std::string_view s, float x, float y, int px, Rgba c) {
  put(cv, s, x, y, px, c);
  put(cv, s, x + 1.f, y, px, c);
}

/// `s` broken into lines no wider than `width`.
std::vector<std::string> wrap(std::string_view s, float width, int px) {
  std::vector<std::string> out;
  std::string row;
  std::size_t at = 0;
  while (at < s.size()) {
    auto end = s.find(' ', at);
    if (end == std::string_view::npos) end = s.size();
    const std::string word(s.substr(at, end - at));
    const std::string longer = row.empty() ? word : row + " " + word;
    if (!row.empty() && width_of(longer, px) > width) {
      out.push_back(std::move(row));
      row = word;
    } else {
      row = longer;
    }
    at = end + 1;
  }
  if (!row.empty()) out.push_back(std::move(row));
  return out;
}

/// Text lines are measured for the narrowest card, so the height never
/// depends on the area passed in.
constexpr float k_text_w = 380.f - 2.f * k_pad;

/// Two towns to a row, or one when a name needs the width.
int town_columns(const UprisingPanelView& v) {
  const float room = k_text_w * 0.5f - 30.f;
  return std::all_of(v.towns.begin(), v.towns.end(),
                     [&](const auto& t) { return width_of(t.name, k_px_body) <= room; })
             ? 2
             : 1;
}
float towns_height(const UprisingPanelView& v) {
  const auto cols = static_cast<std::size_t>(town_columns(v));
  return static_cast<float>((v.towns.size() + cols - 1) / cols) * k_town_h;
}

float lines_height(const std::string& s, int px) {
  return s.empty() ? 0.f : static_cast<float>(wrap(s, k_text_w, px).size()) * line(px);
}

} // namespace

void spread_towns(std::vector<TownMarker>& towns, const std::vector<Pt>& fixed, float gap) {
  std::vector<Pt> taken = fixed;
  for (auto& t : towns) {
    const auto crowded = [&](Pt p) {
      return std::any_of(taken.begin(), taken.end(),
                         [&](Pt o) { return std::hypot(p.x - o.x, p.y - o.y) < gap - 0.5f; });
    };
    if (crowded(t.at)) {
      const auto near = *std::min_element(taken.begin(), taken.end(), [&](Pt a, Pt b) {
        return std::hypot(t.at.x - a.x, t.at.y - a.y) < std::hypot(t.at.x - b.x, t.at.y - b.y);
      });
      const float dx = t.at.x - near.x;
      const float dy = t.at.y - near.y;
      // Its own bearing first, then turning away from it to either side.
      const float bearing = std::hypot(dx, dy) > 0.01f ? std::atan2(dy, dx) : 0.6f;
      Pt best = t.at;
      bool found = false;
      for (int ring = 1; ring <= 3 && !found; ++ring) {
        for (int turn = 0; turn < 12 && !found; ++turn) {
          const float a = bearing + 0.5236f * static_cast<float>((turn + 1) / 2) * (turn % 2 == 0 ? 1.f : -1.f);
          const float r = gap * static_cast<float>(ring);
          best = {near.x + std::cos(a) * r, near.y + std::sin(a) * r};
          found = !crowded(best);
        }
      }
      if (found) t.at = best;
    }
    taken.push_back(t.at);
  }
}

void paint_towns(draw::Image& image, const std::vector<TownMarker>& towns, bool names,
                 const std::vector<RectF>& avoid, float scale) {
  Canvas cv(image, scale);
  std::vector<RectF> taken;
  for (const auto& r : avoid) taken.push_back({r.x / scale, r.y / scale, r.w / scale, r.h / scale});
  // A square block for a town, so it never reads as a company.
  const float r = names ? 8.f : 5.f;
  for (const auto& t : towns) {
    const Pt p{t.at.x / scale, t.at.y / scale};
    if (t.fighting && names) {
      taken.push_back({p.x - 34.f, p.y - 34.f, 68.f, 68.f});
      continue;
    }
    cv.rect({p.x - r - 2.f, p.y - r - 2.f, 2.f * r + 4.f, 2.f * r + 4.f}, Rgba{8, 14, 20, 230});
    cv.rect({p.x - r, p.y - r, 2.f * r, 2.f * r}, t.rebels ? k_foe : k_own);
    taken.push_back({p.x - r - 2.f, p.y - r - 2.f, 2.f * r + 4.f, 2.f * r + 4.f});
  }
  if (!names) return;
  for (const auto& t : towns) {
    const Pt p{t.at.x / scale, t.at.y / scale};
    const float w = width_of(t.name, k_px_small) + 14.f;
    const float h = line(k_px_small) + 4.f;
    const float off = t.fighting ? 36.f : 14.f;
    for (const RectF& at : {RectF{p.x + off, p.y - h * 0.5f, w, h}, RectF{p.x - off - w, p.y - h * 0.5f, w, h},
                            RectF{p.x - w * 0.5f, p.y + off, w, h}, RectF{p.x - w * 0.5f, p.y - off - h, w, h}}) {
      if (std::any_of(taken.begin(), taken.end(), [&](const RectF& o) { return o.overlaps(at); })) continue;
      cv.rect(at, Rgba{10, 18, 26, 205});
      cv.rect({at.x, at.y, 3.f, at.h}, t.rebels ? k_foe : k_own);
      put(cv, t.name, at.x + 8.f, at.y + 2.f, k_px_small, k_bright);
      taken.push_back(at);
      break;
    }
  }
}

float uprising_panel_height(const UprisingPanelView& v) {
  float h = k_pad + line(k_px_title) + line(k_px_body) + 14.f;
  h += towns_height(v) + 6.f;
  if (!v.stake.empty()) h += lines_height(v.stake, k_px_body) + 14.f;
  if (!v.causes.empty()) {
    h += 14.f + line(k_px_body) + 6.f + static_cast<float>(v.causes.size()) * k_cause_h;
    if (!v.advice.empty()) h += lines_height(v.advice, k_px_small) + 8.f;
  }
  if (!v.action.empty()) h += 8.f + k_button_h + (v.action_note.empty() ? 0.f : 6.f + line(k_px_small));
  return h + k_pad;
}

std::vector<ButtonHit> paint_uprising_panel(draw::Image& image, RectF a, const UprisingPanelView& v, float scale) {
  Canvas cv(image, scale);
  std::vector<ButtonHit> hits;
  a.h = uprising_panel_height(v);
  cv.panel(a, k_card, k_edge, 3.f);
  const float x = a.x + k_pad;
  const float w = a.w - 2.f * k_pad;
  float y = a.y + k_pad;
  put_bold(cv, v.title, x, y, k_px_title, k_bright);
  y += line(k_px_title);
  put(cv, v.subtitle, x, y, k_px_body, k_quiet);
  y += line(k_px_body) + 14.f;

  // Who holds what: a block of colour for each town.
  const auto cols = static_cast<std::size_t>(town_columns(v));
  for (std::size_t i = 0; i < v.towns.size(); ++i) {
    const auto& t = v.towns[i];
    const float tx = x + static_cast<float>(i % cols) * w * 0.5f;
    const float ty = y + static_cast<float>(i / cols) * k_town_h;
    const Rgba c = t.rebels ? k_foe : k_own;
    cv.rect({tx, ty + 4.f, 14.f, 14.f}, c);
    put(cv, t.name, tx + 22.f, ty, k_px_body, mix(c, k_bright, 0.55f));
  }
  y += towns_height(v) + 6.f;
  if (!v.stake.empty()) {
    for (const auto& row : wrap(v.stake, k_text_w, k_px_body)) {
      put(cv, row, x, y, k_px_body, v.stake_color);
      y += line(k_px_body);
    }
    y += 14.f;
  }

  if (!v.causes.empty()) {
    cv.rect({x, y, w, 1.f}, k_rule);
    y += 14.f;
    put_bold(cv, "Why they rose", x, y, k_px_body, k_bright);
    y += line(k_px_body) + 6.f;
    for (const auto& c : v.causes) {
      put(cv, c.text, x, y, k_px_body, k_bright);
      const std::string_view state = c.growing ? "getting worse" : "no longer growing";
      put(cv, state, x + w - width_of(state, k_px_small), y + 3.f, k_px_small, c.growing ? k_tone_bad : k_tone_good);
      const float by = y + line(k_px_body) + 2.f;
      cv.rect({x, by, w, 5.f}, Rgba{44, 60, 70, 255});
      cv.rect({x, by, w * std::clamp(c.share01, 0.02f, 1.f), 5.f}, c.growing ? k_foe : k_tone_good);
      y += k_cause_h;
    }
    if (!v.advice.empty()) {
      for (const auto& row : wrap(v.advice, k_text_w, k_px_small)) {
        put(cv, row, x, y, k_px_small, k_quiet);
        y += line(k_px_small);
      }
      y += 8.f;
    }
  }
  if (!v.action.empty()) {
    y += 8.f;
    const RectF r{x, y, w, k_button_h};
    const bool on = v.action_id != 0;
    const bool hov = v.hovered && on;
    cv.panel(r, hov ? Rgba{26, 66, 82, 255} : Rgba{14, 40, 52, 255}, with_alpha(k_own, on ? 1.f : 0.4f), hov ? 6.f : 2.f);
    put_bold(cv, v.action, x + (w - width_of(v.action, k_px_body)) * 0.5f, y + (r.h - line(k_px_body)) * 0.5f,
             k_px_body, on ? k_bright : k_quiet);
    if (on) hits.push_back({v.action_id, r});
    y += r.h + 6.f;
    if (!v.action_note.empty()) {
      put(cv, v.action_note, x + (w - width_of(v.action_note, k_px_small)) * 0.5f, y, k_px_small, k_quiet);
    }
  }
  return hits;
}

} // namespace gsg::tacmap
