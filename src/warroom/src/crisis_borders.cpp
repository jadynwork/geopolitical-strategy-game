#include "common.hpp"

#include <cmath>
#include <limits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg::warroom {
namespace {

using tacmap::Canvas;
using tacmap::Pt;

constexpr draw::Rgba k_crisis_red{236, 84, 78, 255};
constexpr int k_label_px = 16;

/// The parts of a border that are on screen. A line is cut where it goes
/// behind the globe or out of sight, and points on the same pixel are dropped.
void add_visible(const std::vector<std::pair<double, double>>& border, const MapProjector& proj,
                 float w, float h, std::vector<std::vector<Pt>>& out) {
  constexpr float k_margin = 60.f;
  constexpr float k_min_step = 1.5f;
  std::vector<Pt> line;
  auto finish = [&] {
    if (line.size() >= 2) out.push_back(std::move(line));
    line = {};
  };
  for (const auto& [lat, lon] : border) {
    Pt p{std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::quiet_NaN()};
    (void)proj.project(lat, lon, p.x, p.y); // false just off screen as well
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || p.x < -k_margin || p.y < -k_margin ||
        p.x > w + k_margin || p.y > h + k_margin) {
      finish();
      continue;
    }
    if (line.empty() || std::hypot(p.x - line.back().x, p.y - line.back().y) >= k_min_step) {
      line.push_back(p);
    }
  }
  finish();
}

[[nodiscard]] float length_of(const std::vector<Pt>& line) {
  float len = 0.f;
  for (std::size_t i = 1; i < line.size(); ++i) {
    len += std::hypot(line[i].x - line[i - 1].x, line[i].y - line[i - 1].y);
  }
  return len;
}

void draw_name(Canvas& cv, const std::string& text, Pt at) {
  const float tw = static_cast<float>(Canvas::text_width(text, k_label_px, text::Face::Ui));
  const float th = static_cast<float>(Canvas::line_height(k_label_px, text::Face::Ui));
  const tacmap::RectF box{at.x - tw * 0.5f - 10.f, at.y - th * 0.5f - 5.f, tw + 20.f, th + 10.f};
  cv.panel(box, {21, 28, 38, 235}, k_crisis_red);
  cv.text(text, box.x + 10.f, box.y + 5.f, k_label_px, {255, 255, 255, 255}, text::Face::Ui, false);
}

} // namespace

void paint_crisis_borders(draw::Image& image, const WorldState& world, const MapProjector& proj) {
  const auto& crises = world.forces().crises();
  const auto& map = world.forces().map();
  if (crises.empty() || !map || !proj.project || !proj.shared_border) return;

  std::unordered_map<std::string_view, std::string_view> owner;
  owner.reserve(world.regions().size() * 2);
  for (const auto& r : world.regions()) owner.emplace(r.id, r.country);

  const auto& player = world.player_country();
  const float w = static_cast<float>(image.width());
  const float h = static_cast<float>(image.height());
  Canvas cv(image);
  struct Name {
    std::string text;
    Pt at;
  };
  std::vector<Name> names;
  for (const auto& c : crises) {
    std::vector<std::vector<Pt>> lines;
    for (const auto& r : world.regions()) {
      if (r.country != c.aggressor) continue;
      const auto* g = map->find(r.id);
      if (!g) continue;
      for (const auto n : g->neighbors) {
        const auto& other = map->regions[n].id;
        const auto it = owner.find(other);
        if (it == owner.end() || it->second != c.target) continue;
        for (const auto& border : proj.shared_border(r.id, other)) {
          add_visible(border, proj, w, h, lines);
        }
      }
    }
    if (lines.empty()) continue;
    const bool mine = c.target == player || c.aggressor == player || c.guarantor == player;
    const float width = mine ? 4.f : 2.6f;
    const std::vector<Pt>* longest = nullptr;
    float best = 0.f;
    for (const auto& line : lines) {
      cv.glow_stroke(line, width, k_crisis_red, mine ? 12.f : 7.f);
      cv.stroke(line, width, k_crisis_red);
      if (const float len = length_of(line); len > best) {
        best = len;
        longest = &line;
      }
    }
    // Named where there is room: always for the player's own, otherwise in
    // the region view.
    if (longest && (mine || proj.region_view)) {
      const auto* a = world.find_country(c.aggressor);
      const auto* t = world.find_country(c.target);
      names.push_back({(a ? a->name : c.aggressor) + " threatens " +
                           (c.target == player ? "you" : t ? t->name : c.target),
                       (*longest)[longest->size() / 2]});
    }
  }
  for (const auto& n : names) draw_name(cv, n.text, n.at);
}

} // namespace gsg::warroom
