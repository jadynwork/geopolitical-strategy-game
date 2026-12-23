#include "common.hpp"

#include "gsg/sim/sea.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace gsg::warroom {
namespace {

using draw::Rgba;
using tacmap::Canvas;
using tacmap::Pt;

constexpr Rgba k_lane{120, 200, 230, 255};
constexpr Rgba k_own{74, 216, 236, 255};
constexpr Rgba k_ally{110, 168, 250, 255};
constexpr Rgba k_other{210, 218, 226, 255};
constexpr Rgba k_closed{236, 84, 78, 255};
constexpr Rgba k_muted{170, 182, 194, 255};
constexpr Rgba k_card{21, 28, 38, 240};
constexpr int k_name_px = 15;
/// A lane with less of the player's market than this is left out.
constexpr double k_min_traffic = 0.01;

/// The line with points every degree or two along the great circle, so it
/// follows the globe and shows where the horizon cuts it.
[[nodiscard]] std::vector<std::pair<double, double>> along_globe(
    const std::vector<std::pair<double, double>>& line) {
  constexpr double k_rad = 0.017453292519943295;
  std::vector<std::pair<double, double>> out;
  const auto unit = [](const std::pair<double, double>& p) {
    const double la = p.first * k_rad;
    const double lo = p.second * k_rad;
    return std::array<double, 3>{std::cos(la) * std::cos(lo), std::cos(la) * std::sin(lo),
                                 std::sin(la)};
  };
  for (std::size_t i = 0; i + 1 < line.size(); ++i) {
    const auto a = unit(line[i]);
    const auto b = unit(line[i + 1]);
    const double dot = std::clamp(a[0] * b[0] + a[1] * b[1] + a[2] * b[2], -1.0, 1.0);
    const int steps = std::max(1, static_cast<int>(std::ceil(std::acos(dot) / k_rad / 1.5)));
    for (int s = 0; s < steps; ++s) {
      const double t = static_cast<double>(s) / steps;
      const double x = a[0] * (1.0 - t) + b[0] * t;
      const double y = a[1] * (1.0 - t) + b[1] * t;
      const double z = a[2] * (1.0 - t) + b[2] * t;
      out.emplace_back(std::atan2(z, std::hypot(x, y)) / k_rad, std::atan2(y, x) / k_rad);
    }
  }
  if (!line.empty()) out.push_back(line.back());
  return out;
}

struct Note {
  std::string text;
  Rgba color;
};

void draw_card(Canvas& cv, Pt at, const std::vector<Note>& notes) {
  float w = 0.f;
  const float line = static_cast<float>(Canvas::line_height(k_name_px, text::Face::Ui)) + 3.f;
  for (const auto& n : notes) {
    w = std::max(w, static_cast<float>(Canvas::text_width(n.text, k_name_px, text::Face::Ui)));
  }
  tacmap::RectF box{at.x + 14.f, at.y - 10.f, w + 20.f, line * static_cast<float>(notes.size()) + 10.f};
  box.x = std::min(box.x, cv.width() - box.w - 8.f);
  box.y = std::clamp(box.y, 8.f, cv.height() - box.h - 8.f);
  cv.panel(box, k_card, {70, 86, 104, 255});
  float y = box.y + 5.f;
  for (const auto& n : notes) {
    cv.text(n.text, box.x + 10.f, y, k_name_px, n.color, text::Face::Ui, false);
    y += line;
  }
}

[[nodiscard]] Rgba strait_color(const SeaLaneView& view, const WorldState& world, std::size_t s) {
  const auto& countries = world.countries();
  const auto holder = view.control.holder[s];
  if ((view.closed & (1u << s)) != 0) return k_closed;
  if (holder == view.me) return k_own;
  if (holder < countries.size() && world.allied(countries[view.me].id, countries[holder].id)) {
    return k_ally;
  }
  return k_other;
}

[[nodiscard]] bool strait_on_screen(const SeaLaneView& view, std::size_t s,
                                    const MapProjector& proj, float w, float h, Pt& at) {
  const auto& p = view.control.map->points[view.control.map->straits[s].point];
  return proj.project(p.lat, p.lon, at.x, at.y) && at.x >= 0.f && at.y >= 0.f && at.x < w &&
         at.y < h;
}

} // namespace

void refresh_sea_lanes(SeaLaneView& view, const WorldState& world) {
  const auto& player = world.player_country();
  const auto& countries = world.countries();
  view.control = sea_control(world);
  view.me = static_cast<std::size_t>(
      std::find_if(countries.begin(), countries.end(),
                   [&](const auto& c) { return c.id == player; }) -
      countries.begin());
  if (!view.control.map || view.me >= countries.size()) return;
  const int today = static_cast<int>(world.forces().day());
  const auto closed = view.control.closed[view.me];
  if (view.map == view.control.map && view.player == player && view.day == today &&
      view.closed == closed) {
    return;
  }
  if (view.map != view.control.map) {
    view.lines.clear();
    for (const auto& lane : view.control.map->lanes) view.lines.push_back(along_globe(lane.line));
  }
  view.map = view.control.map;
  view.player = player;
  view.day = today;
  view.closed = closed;
  view.lanes = lane_traffic(world, view.control, view.me);
  view.straits = strait_traffic(world, view.control, view.me);
}

void paint_sea_lanes(draw::Image& image, const WorldState& world, const MapProjector& proj,
                     const SeaLaneView& view) {
  const auto& control = view.control;
  const auto& countries = world.countries();
  if (!control.map || view.me >= countries.size() || !proj.project) return;
  const float w = static_cast<float>(image.width());
  const float h = static_cast<float>(image.height());
  Canvas cv(image);
  for (std::size_t i = 0; i < view.lines.size() && i < view.lanes.size(); ++i) {
    const double share = view.lanes[i];
    if (share < k_min_traffic) continue;
    std::vector<std::vector<Pt>> lines;
    add_visible(view.lines[i], proj, w, h, lines);
    const float weight = static_cast<float>(std::sqrt(std::min(1.0, share / 0.5)));
    for (const auto& line : lines) {
      cv.stroke(line, 1.2f + 2.2f * weight, tacmap::with_alpha(k_lane, 0.22f + 0.33f * weight));
    }
  }
  for (std::size_t s = 0; s < control.holder.size(); ++s) {
    Pt at;
    if (!strait_on_screen(view, s, proj, w, h, at)) continue;
    const Rgba c = strait_color(view, world, s);
    const auto diamond = [&](float k) {
      return tacmap::Polygon{{at.x, at.y - k}, {at.x + k, at.y}, {at.x, at.y + k}, {at.x - k, at.y}};
    };
    cv.fill(diamond(8.5f), k_card);
    cv.fill(diamond(6.f), c);
  }
}

void paint_strait_notes(draw::Image& image, const WorldState& world, const MapProjector& proj,
                        const SeaLaneView& view, int pointer_x, int pointer_y) {
  const auto& control = view.control;
  const auto& countries = world.countries();
  if (!control.map || view.me >= countries.size() || !proj.project) return;
  Canvas cv(image);
  for (std::size_t s = 0; s < control.holder.size(); ++s) {
    Pt at;
    if (!strait_on_screen(view, s, proj, cv.width(), cv.height(), at)) continue;
    const auto& name = control.map->straits[s].name;
    const bool closed = (view.closed & (1u << s)) != 0;
    if (std::hypot(at.x - static_cast<float>(pointer_x), at.y - static_cast<float>(pointer_y)) >
        13.f) {
      if (closed) draw_card(cv, at, {{name + " closed", k_closed}});
      continue;
    }
    std::string holder = "Held by nobody";
    if (control.holder[s] == view.me) {
      holder = "You hold it";
    } else if (control.holder[s] < countries.size()) {
      holder = (closed ? "Closed to you by " : "Held by ") + countries[control.holder[s]].name;
    }
    const int percent = static_cast<int>(std::lround(100.0 * view.straits[s]));
    std::string trade = "Off your trade routes";
    if (percent > 0) {
      trade = std::to_string(percent) +
              (closed ? "% of your trade has to go around" : "% of your trade passes here");
    }
    draw_card(cv, at,
              {{name, {255, 255, 255, 255}},
               {std::move(holder), strait_color(view, world, s)},
               {std::move(trade), k_muted}});
  }
}

} // namespace gsg::warroom
