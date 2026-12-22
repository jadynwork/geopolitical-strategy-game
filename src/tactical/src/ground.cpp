#include "gsg/tactical/ground.hpp"

#include <algorithm>
#include <array>

namespace gsg::tactical {

int connect_bits(const BattleMap& map, Point p, TileKind kind) noexcept {
  int bits = 0;
  auto same = [&](int dx, int dy) {
    const Point q{p.x + dx, p.y + dy};
    if (!map.in_bounds(q)) {
      return false;
    }
    const auto k = map.at(q).kind;
    if (kind == TileKind::Wall || kind == TileKind::LowWall) {
      return k == TileKind::Wall || k == TileKind::LowWall || k == TileKind::Building;
    }
    return k == kind;
  };
  if (same(1, 0)) bits |= 1;
  if (same(-1, 0)) bits |= 2;
  if (same(0, 1)) bits |= 4;
  if (same(0, -1)) bits |= 8;
  return bits;
}

namespace {

// Half thickness of a run of walls or bags as it is modelled (models.cpp).
constexpr float k_wall_half = 0.14f;
constexpr float k_panel_half = 0.18f;
constexpr float k_low_wall_half = 0.16f;
constexpr float k_hedge_half = 0.30f;
constexpr float k_sandbag_half = 0.23f;
constexpr float k_barrier_half = 0.20f;

/// Footprint of a tile's obstacle: one box, or arms from the centre toward
/// the neighbours a wall joins. Follows build_prop() shape for shape.
int footprint(const BattleMap& map, Point p, std::array<Obstacle, 4>& out) {
  const Tile& t = map.at(p);
  const Pos c = center_of(p);
  int n = 0;
  auto box = [&](float x0, float y0, float x1, float y1) {
    Obstacle& o = out[static_cast<std::size_t>(n++)];
    o = {c.x + x0, c.y + y0, c.x + x1, c.y + y1, tile_cover(t.kind),
         tile_blocks_sight(t.kind), false};
    o.low = t.kind == TileKind::Sandbags || t.kind == TileKind::LowWall ||
            t.kind == TileKind::Barrier || t.kind == TileKind::Crate ||
            t.kind == TileKind::Barrels;
  };
  auto run = [&](bool along_x, float half) {
    if (along_x) {
      box(-0.5f, -half, 0.5f, half);
    } else {
      box(-half, -0.5f, half, 0.5f);
    }
  };
  const int bits = connect_bits(map, p, t.kind);
  const bool run_x = (bits & 3) != 0;
  const bool run_y = (bits & 12) != 0;
  switch (t.kind) {
    case TileKind::Building:
    case TileKind::Container:
    case TileKind::Water:
      box(-0.5f, -0.5f, 0.5f, 0.5f);
      break;
    case TileKind::Wall:
    case TileKind::LowWall: {
      const bool low = t.kind == TileKind::LowWall;
      if (!low && (t.variant & 0x40) != 0) {
        run(!(run_y && !run_x), k_panel_half);
        break;
      }
      if (low && map.terrain == Terrain::Plains) {
        run(!(run_y && !run_x), k_hedge_half);
        break;
      }
      const float h = low ? k_low_wall_half : k_wall_half;
      if (bits == 0) {
        run((t.variant & 1) != 0, h);
        break;
      }
      if (run_x) {
        box((bits & 2) ? -0.5f : -h, -h, (bits & 1) ? 0.5f : h, h);
      }
      if (run_y) {
        box(-h, (bits & 8) ? -0.5f : -h, h, (bits & 4) ? 0.5f : h);
      }
      break;
    }
    case TileKind::Sandbags:
      run(run_x || (!run_y && (t.variant & 1) != 0), k_sandbag_half);
      break;
    case TileKind::Barrier:
      run(run_x || (!run_y && (t.variant & 1) != 0), k_barrier_half);
      break;
    case TileKind::Crate:
    case TileKind::Barrels:
      box(-0.36f, -0.36f, 0.36f, 0.36f);
      break;
    case TileKind::Wreck:
      box(-0.74f, -0.38f, 0.74f, 0.38f);
      break;
    case TileKind::Tree:
      box(-0.09f, -0.09f, 0.09f, 0.09f);
      break;
    case TileKind::Rock:
      box(-0.44f, -0.44f, 0.44f, 0.44f);
      break;
    case TileKind::Ground:
    case TileKind::Road:
    case TileKind::Rubble:
      break;
  }
  return n;
}

/// Does the segment a-b touch the box grown by `grow` on every side?
bool segment_hits(const Obstacle& o, Pos a, Pos b, float grow) noexcept {
  float t0 = 0.f;
  float t1 = 1.f;
  const float d[2] = {b.x - a.x, b.y - a.y};
  const float s[2] = {a.x, a.y};
  const float lo[2] = {o.x0 - grow, o.y0 - grow};
  const float hi[2] = {o.x1 + grow, o.y1 + grow};
  for (int i = 0; i < 2; ++i) {
    if (std::fabs(d[i]) < 1e-6f) {
      if (s[i] < lo[i] || s[i] > hi[i]) {
        return false;
      }
      continue;
    }
    const float inv = 1.f / d[i];
    float u0 = (lo[i] - s[i]) * inv;
    float u1 = (hi[i] - s[i]) * inv;
    if (u0 > u1) {
      std::swap(u0, u1);
    }
    t0 = std::max(t0, u0);
    t1 = std::min(t1, u1);
    if (t0 > t1) {
      return false;
    }
  }
  return true;
}

}  // namespace

template <class F>
void Ground::near(Pos p, int reach, F&& f) const {
  const Point t = tile_of(p);
  const int x0 = std::max(0, t.x - reach);
  const int x1 = std::min(w_ - 1, t.x + reach);
  for (int y = std::max(0, t.y - reach); y <= std::min(h_ - 1, t.y + reach); ++y) {
    const auto row = static_cast<std::size_t>(y * w_);
    const auto from = static_cast<std::size_t>(first_[row + static_cast<std::size_t>(x0)]);
    const auto to = static_cast<std::size_t>(first_[row + static_cast<std::size_t>(x1) + 1]);
    for (std::size_t i = from; i < to; ++i) {
      f(obstacles_[i]);
    }
  }
}

int Ground::cell_of(Pos p) const noexcept {
  const int x = std::clamp(static_cast<int>(p.x * static_cast<float>(k_res)), 0, cw_ - 1);
  const int y = std::clamp(static_cast<int>(p.y * static_cast<float>(k_res)), 0, ch_ - 1);
  return y * cw_ + x;
}

void Ground::build(const BattleMap& map) {
  w_ = map.width;
  h_ = map.height;
  cw_ = w_ * k_res;
  ch_ = h_ * k_res;
  obstacles_.clear();
  first_.assign(map.tiles.size() + 1, 0);
  sight_.assign(map.tiles.size(), 0);
  std::array<Obstacle, 4> boxes;
  for (int y = 0; y < h_; ++y) {
    for (int x = 0; x < w_; ++x) {
      const std::size_t i = map.idx({x, y});
      first_[i] = static_cast<std::int32_t>(obstacles_.size());
      const int n = footprint(map, {x, y}, boxes);
      for (int k = 0; k < n; ++k) {
        obstacles_.push_back(boxes[static_cast<std::size_t>(k)]);
        sight_[i] = static_cast<std::uint8_t>(sight_[i] | (boxes[static_cast<std::size_t>(k)].blocks_sight ? 1 : 0));
      }
    }
  }
  first_[map.tiles.size()] = static_cast<std::int32_t>(obstacles_.size());

  // Clearance rasters: distance to the map edge, then to each obstacle.
  const auto n = static_cast<std::size_t>(cw_ * ch_);
  clear_all_.assign(n, k_clear_cap);
  for (std::size_t i = 0; i < n; ++i) {
    const Pos p = cell_center(static_cast<int>(i));
    clear_all_[i] = std::min({k_clear_cap, p.x, p.y, static_cast<float>(w_) - p.x,
                              static_cast<float>(h_) - p.y});
  }
  clear_hard_ = clear_all_;
  constexpr float res = static_cast<float>(k_res);
  for (const Obstacle& o : obstacles_) {
    const int x0 = std::max(0, static_cast<int>((o.x0 - k_clear_cap) * res));
    const int x1 = std::min(cw_ - 1, static_cast<int>((o.x1 + k_clear_cap) * res));
    const int y0 = std::max(0, static_cast<int>((o.y0 - k_clear_cap) * res));
    const int y1 = std::min(ch_ - 1, static_cast<int>((o.y1 + k_clear_cap) * res));
    for (int y = y0; y <= y1; ++y) {
      for (int x = x0; x <= x1; ++x) {
        const int i = y * cw_ + x;
        const Pos p = cell_center(i);
        const float d = dist(p, o.nearest(p));
        auto& all = clear_all_[static_cast<std::size_t>(i)];
        all = std::min(all, d);
        if (!o.low) {
          auto& hard = clear_hard_[static_cast<std::size_t>(i)];
          hard = std::min(hard, d);
        }
      }
    }
  }

  // Where a soldier can press up against something: two spots along each
  // face, so corners are covered as well as the middle of a run.
  cover_spots_.clear();
  constexpr float off = k_infantry_radius + 0.05f;
  auto try_spot = [&](Pos p) {
    if (clearance(p, k_infantry_radius + 0.1f) < k_infantry_radius) {
      return;
    }
    for (const Pos q : cover_spots_) {
      if (dist(p, q) < 0.4f) {
        return;
      }
    }
    cover_spots_.push_back(p);
  };
  for (const Obstacle& o : obstacles_) {
    if (o.cover == Cover::None) {
      continue;
    }
    for (const float t : {0.2f, 0.8f}) {
      const float x = o.x0 + (o.x1 - o.x0) * t;
      const float y = o.y0 + (o.y1 - o.y0) * t;
      try_spot({x, o.y0 - off});
      try_spot({x, o.y1 + off});
      try_spot({o.x0 - off, y});
      try_spot({o.x1 + off, y});
    }
  }
}

float Ground::clearance(Pos p, float cap) const noexcept {
  float d = std::min({cap, p.x, p.y, static_cast<float>(w_) - p.x,
                      static_cast<float>(h_) - p.y});
  if (d <= 0.f) {
    return 0.f;
  }
  // Footprints stay within a quarter unit of their tile.
  near(p, cap < 0.75f ? 1 : cap < 1.75f ? 2 : 3,
       [&](const Obstacle& o) { d = std::min(d, dist(p, o.nearest(p))); });
  return d;
}

bool Ground::ray_clear(Pos a, Pos b) const noexcept {
  // Walk the tiles under the segment; only those holding something tall
  // need the exact test. A box reaches a little past its tile at most for
  // wrecks, which don't block sight.
  Point t = tile_of(a);
  const Point end = tile_of(b);
  const float dx = b.x - a.x;
  const float dy = b.y - a.y;
  const int sx = dx > 0.f ? 1 : -1;
  const int sy = dy > 0.f ? 1 : -1;
  const float inf = 1e30f;
  const float ddx = dx != 0.f ? std::fabs(1.f / dx) : inf;
  const float ddy = dy != 0.f ? std::fabs(1.f / dy) : inf;
  float tx = dx != 0.f ? (dx > 0.f ? static_cast<float>(t.x + 1) - a.x : a.x - static_cast<float>(t.x)) * ddx : inf;
  float ty = dy != 0.f ? (dy > 0.f ? static_cast<float>(t.y + 1) - a.y : a.y - static_cast<float>(t.y)) * ddy : inf;
  for (int guard = 0; guard < 4 * (w_ + h_); ++guard) {
    if (t.x >= 0 && t.y >= 0 && t.x < w_ && t.y < h_) {
      const auto i = static_cast<std::size_t>(t.y * w_ + t.x);
      if (sight_[i] != 0) {
        for (std::int32_t k = first_[i]; k < first_[i + 1]; ++k) {
          if (segment_hits(obstacles_[static_cast<std::size_t>(k)], a, b, 0.f)) {
            return false;
          }
        }
      }
    }
    if (t.x == end.x && t.y == end.y) {
      return true;
    }
    if (std::min(tx, ty) > 1.f) {
      return true;
    }
    if (tx < ty) {
      tx += ddx;
      t.x += sx;
    } else {
      ty += ddy;
      t.y += sy;
    }
  }
  return true;
}

bool Ground::line_of_sight(Pos a, Pos b) const noexcept {
  const float d = dist(a, b);
  if (d < 0.05f || ray_clear(a, b)) {
    return true;
  }
  constexpr float shoulder = 0.28f;
  const Pos side{-(b.y - a.y) / d * shoulder, (b.x - a.x) / d * shoulder};
  return ray_clear(a + side, b + side) || ray_clear(a - side, b - side);
}

Cover Ground::cover_against(Pos defender, Pos attacker) const noexcept {
  const float range = dist(defender, attacker);
  if (range < 1e-3f) {
    return Cover::None;
  }
  const Pos dir = (attacker - defender) * (1.f / range);
  // The line of fire, as far as cover reaches. An attacker who has got past
  // the obstacle is inside that length, and it no longer helps.
  const Pos toward = defender + dir * std::min(range, k_cover_reach + 0.45f);
  Cover best = Cover::None;
  near(defender, 1, [&](const Obstacle& o) {
    if (static_cast<int>(o.cover) > static_cast<int>(best) &&
        dist(defender, o.nearest(defender)) <= k_cover_reach &&
        segment_hits(o, defender, toward, 0.2f)) {
      best = o.cover;
    }
  });
  return best;
}

Cover Ground::best_cover_at(Pos p) const noexcept {
  Cover best = Cover::None;
  near(p, 1, [&](const Obstacle& o) {
    if (static_cast<int>(o.cover) > static_cast<int>(best) &&
        dist(p, o.nearest(p)) <= k_cover_reach) {
      best = o.cover;
    }
  });
  return best;
}

float Ground::climb01(Pos p) const noexcept {
  float d = k_infantry_radius;
  near(p, 1, [&](const Obstacle& o) {
    if (o.low) {
      d = std::min(d, dist(p, o.nearest(p)));
    }
  });
  const float t = 1.f - d / k_infantry_radius;
  return t * t * (3.f - 2.f * t);
}

Pos Ground::snap_to_cover(Pos p, float radius, float pull) const noexcept {
  const float want = radius + 0.05f;
  Pos best = p;
  float best_d = want + pull;
  near(p, 1, [&](const Obstacle& o) {
    if (o.cover == Cover::None) {
      return;
    }
    const Pos q = o.nearest(p);
    const float d = dist(p, q);
    if (d >= best_d) {
      return;
    }
    Pos to;
    if (d > 1e-3f) {
      to = q + (p - q) * (want / d);
    } else {
      // Inside the footprint: out through the nearest face.
      const float l = p.x - o.x0, r = o.x1 - p.x, u = p.y - o.y0, v = o.y1 - p.y;
      const float m = std::min({l, r, u, v});
      to = m == l   ? Pos{o.x0 - want, p.y}
           : m == r ? Pos{o.x1 + want, p.y}
           : m == u ? Pos{p.x, o.y0 - want}
                    : Pos{p.x, o.y1 + want};
    }
    if (clearance(to, radius + 0.1f) >= radius) {
      best_d = d;
      best = to;
    }
  });
  return best;
}

}  // namespace gsg::tactical
