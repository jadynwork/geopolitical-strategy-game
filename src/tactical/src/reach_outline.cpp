#include "reach_outline.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

namespace gsg::tactical::gfx {
namespace {

constexpr float k_fill_y = 0.015f;
constexpr float k_edge_y = 0.018f;
constexpr float k_edge_half = 0.022f;
constexpr float k_glow_half = 0.09f;

/// Corner-cutting pass over a closed loop.
std::vector<Pos> smoothed(const std::vector<Pos>& loop) {
  std::vector<Pos> out;
  out.reserve(loop.size() * 2);
  for (std::size_t i = 0; i < loop.size(); ++i) {
    const Pos a = loop[i];
    const Pos b = loop[(i + 1) % loop.size()];
    out.push_back(a * 0.75f + b * 0.25f);
    out.push_back(a * 0.25f + b * 0.75f);
  }
  return out;
}

/// Band along a closed loop, joined at the corners so it never overlaps itself.
void band(Mesh& m, const std::vector<Pos>& loop, float half, float y, Col c) {
  const std::size_t n = loop.size();
  std::vector<V3> in(n), out(n);
  for (std::size_t i = 0; i < n; ++i) {
    const Pos a = loop[(i + n - 1) % n];
    const Pos b = loop[(i + 1) % n];
    const Pos d = b - a;
    const float len = std::max(1e-5f, std::sqrt(d.x * d.x + d.y * d.y));
    const Pos side{-d.y / len * half, d.x / len * half};
    in[i] = {loop[i].x - side.x, y, loop[i].y - side.y};
    out[i] = {loop[i].x + side.x, y, loop[i].y + side.y};
  }
  for (std::size_t i = 0; i < n; ++i) {
    const std::size_t j = (i + 1) % n;
    m.tri(in[i], out[i], out[j], c, Mat::Flat);
    m.tri(in[i], out[j], in[j], c, Mat::Flat);
  }
}

}  // namespace

ReachOutline build_reach_outline(const Ground& ground, const MoveField& field, float limit) {
  ReachOutline r;
  if (field.cost.empty() || limit <= 0.05f) {
    return r;
  }
  const int w = ground.cells_w();
  const int h = ground.cells_h();
  constexpr float cell = 1.f / static_cast<float>(Ground::k_res);

  // Carry distances a little way into cells the unit can't enter, so the edge
  // follows the obstacle and not the cells next to it.
  std::vector<float> cost = field.cost;
  for (int pass = 0; pass < 2; ++pass) {
    const std::vector<float> prev = cost;
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        const auto i = static_cast<std::size_t>(y * w + x);
        if (prev[i] < MoveField::k_unreachable) {
          continue;
        }
        float best = MoveField::k_unreachable;
        for (int dy = -1; dy <= 1; ++dy) {
          for (int dx = -1; dx <= 1; ++dx) {
            const int qx = x + dx;
            const int qy = y + dy;
            if (qx >= 0 && qy >= 0 && qx < w && qy < h) {
              best = std::min(best, prev[static_cast<std::size_t>(qy * w + qx)] +
                                        cell * (dx != 0 && dy != 0 ? 1.414f : 1.f));
            }
          }
        }
        // Open ground it did not reach stays outside.
        cost[i] = field.pass[i] == 1 ? std::max(best, limit + 0.3f * cell) : best;
      }
    }
  }
  // Below zero inside: within the walking distance and clear of obstacles.
  auto value = [&](int x, int y) {
    if (x < 0 || y < 0 || x >= w || y >= h) {
      return 1.f;
    }
    const auto i = static_cast<std::size_t>(y * w + x);
    return std::clamp(std::max(cost[i] - limit, -field.room[i]), -1.f, 1.f);
  };
  auto at = [&](int x, int y) {
    return Pos{(static_cast<float>(x) + 0.5f) * cell, (static_cast<float>(y) + 0.5f) * cell};
  };

  // Marching squares over the cell centres. Edge points are shared between
  // squares by key, so the pieces chain into closed loops.
  std::vector<Pos> points;
  std::map<std::int64_t, int> point_at;
  std::map<int, int> next;
  auto edge_point = [&](int x0, int y0, int x1, int y1) {
    const std::int64_t key =
        (static_cast<std::int64_t>(std::min(y0, y1) + 1) * (w + 2) + std::min(x0, x1) + 1) * 2 + (y0 != y1 ? 1 : 0);
    const auto it = point_at.find(key);
    if (it != point_at.end()) {
      return it->second;
    }
    const float a = value(x0, y0);
    const float b = value(x1, y1);
    const float t = std::clamp(a / (a - b), 0.02f, 0.98f);
    const Pos p = at(x0, y0);
    points.push_back(p + (at(x1, y1) - p) * t);
    const int id = static_cast<int>(points.size()) - 1;
    point_at.emplace(key, id);
    return id;
  };
  const Col fill = rgb(120, 215, 245);
  for (int y = -1; y < h; ++y) {
    for (int x = -1; x < w; ++x) {
      const int cx[4] = {x, x + 1, x + 1, x};
      const int cy[4] = {y, y, y + 1, y + 1};
      bool in[4];
      int inside = 0;
      for (int k = 0; k < 4; ++k) {
        in[k] = value(cx[k], cy[k]) < 0.f;
        inside += in[k] ? 1 : 0;
      }
      if (inside == 0) {
        continue;
      }
      // Walk round the square collecting the inside polygon; each run of
      // inside corners leaves through one edge and closes back through another.
      struct Corner {
        Pos p;
        int edge = -1;
        bool leaving = false;
      };
      std::vector<Corner> poly;
      for (int k = 0; k < 4; ++k) {
        const int j = (k + 1) % 4;
        if (in[k]) {
          poly.push_back({at(cx[k], cy[k])});
        }
        if (in[k] != in[j]) {
          const int id = edge_point(cx[k], cy[k], cx[j], cy[j]);
          poly.push_back({points[static_cast<std::size_t>(id)], id, in[k]});
        }
      }
      for (std::size_t k = 0; k < poly.size(); ++k) {
        const Corner& a = poly[k];
        const Corner& b = poly[(k + 1) % poly.size()];
        if (a.edge >= 0 && b.edge >= 0 && a.leaving && !b.leaving) {
          next[a.edge] = b.edge;
        }
      }
      for (std::size_t k = 1; k + 1 < poly.size(); ++k) {
        const auto v = [](Pos p) { return V3{p.x, k_fill_y, p.y}; };
        r.fill.tri(v(poly[0].p), v(poly[k].p), v(poly[k + 1].p), fill, Mat::Flat);
      }
    }
  }

  const Col edge = rgb(190, 242, 255);
  const Col glow = rgb(60, 175, 225);
  while (!next.empty()) {
    std::vector<Pos> loop;
    auto it = next.begin();
    while (it != next.end()) {
      loop.push_back(points[static_cast<std::size_t>(it->first)]);
      const int to = it->second;
      next.erase(it);
      it = next.find(to);
    }
    if (loop.size() < 6) {
      continue;  // a speck
    }
    loop = smoothed(smoothed(loop));
    band(r.edge, loop, k_edge_half, k_edge_y, edge);
    band(r.glow, loop, k_glow_half, k_edge_y - 0.001f, glow);
  }
  return r;
}

}  // namespace gsg::tactical::gfx
