#include "gsg/sim/sea.hpp"

#include "gsg/sim/assessment.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <queue>
#include <stdexcept>

namespace gsg {
namespace {

constexpr double k_far = std::numeric_limits<double>::infinity();

[[nodiscard]] std::vector<std::string_view> split(std::string_view s, char sep) {
  std::vector<std::string_view> out;
  std::size_t at = 0;
  while (true) {
    const auto end = s.find(sep, at);
    out.push_back(s.substr(at, end == std::string_view::npos ? end : end - at));
    if (end == std::string_view::npos) return out;
    at = end + 1;
  }
}

[[nodiscard]] double number(std::string_view s) {
  try {
    std::size_t used = 0;
    const double v = std::stod(std::string(s), &used);
    if (used == s.size() && std::isfinite(v)) return v;
  } catch (const std::exception&) {
  }
  throw std::runtime_error("sea_lanes: bad number '" + std::string(s) + "'");
}

/// The country a region started in: ids are "<country>_<name>".
[[nodiscard]] std::string_view home_of(std::string_view region) {
  return region.substr(0, region.find('_'));
}

} // namespace

std::uint32_t SeaMap::country(std::string_view id) const noexcept {
  const auto it = country_of_.find(std::string(id));
  return it == country_of_.end() ? k_none : it->second;
}

double SeaMap::detour(std::size_t strait, std::uint32_t a, std::uint32_t b) const noexcept {
  const std::size_t n = access_.size();
  if (strait >= detour_.size() || a >= n || b >= n) return 0.0;
  return detour_[strait][a * n + b];
}

void SeaMap::sail(std::uint32_t from, std::uint16_t shut, std::vector<double>& km,
                  std::vector<std::uint32_t>* via) const {
  km.assign(points.size(), k_far);
  if (via) via->assign(points.size(), k_none);
  std::vector<char> closed(points.size(), 0);
  for (std::size_t s = 0; s < straits.size(); ++s) {
    if ((shut & (1u << s)) != 0) closed[straits[s].point] = 1;
  }
  using Item = std::pair<double, std::uint32_t>;
  std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
  for (const auto p : access_[from]) {
    km[p] = 0.0;
    open.emplace(0.0, p);
  }
  while (!open.empty()) {
    const auto [d, at] = open.top();
    open.pop();
    if (d > km[at]) continue;
    for (const auto& hop : hops_[at]) {
      if (closed[hop.to]) continue;
      const double next = d + lanes[hop.lane].km;
      if (next < km[hop.to]) {
        km[hop.to] = next;
        if (via) (*via)[hop.to] = hop.lane;
        open.emplace(next, hop.to);
      }
    }
  }
}

void SeaMap::work_out_routes(const RegionMap& map) {
  const std::size_t n = access_.size();
  hops_.assign(points.size(), {});
  for (std::uint32_t i = 0; i < lanes.size(); ++i) {
    hops_[lanes[i].a].push_back({lanes[i].b, i});
    hops_[lanes[i].b].push_back({lanes[i].a, i});
  }

  // Overland: from one country's middle to the next, across shared borders.
  std::vector<std::pair<double, double>> middle(n, {0.0, 0.0});
  std::vector<double> area(n, 0.0);
  std::vector<double> x(n, 0.0);
  std::vector<double> y(n, 0.0);
  for (const auto& r : map.regions) {
    const auto c = country(home_of(r.id));
    if (c == k_none) continue;
    constexpr double k_rad = 0.017453292519943295;
    const double w = std::max(1.0, r.area_km2);
    middle[c].first += w * r.lat;
    x[c] += w * std::cos(r.lon * k_rad);
    y[c] += w * std::sin(r.lon * k_rad);
    area[c] += w;
  }
  for (std::size_t c = 0; c < n; ++c) {
    if (area[c] > 0.0) {
      middle[c] = {middle[c].first / area[c], std::atan2(y[c], x[c]) / 0.017453292519943295};
    }
  }
  std::vector<std::vector<std::uint32_t>> next_to(n);
  for (const auto& r : map.regions) {
    const auto a = country(home_of(r.id));
    if (a == k_none) continue;
    for (const auto m : r.neighbors) {
      const auto b = country(home_of(map.regions[m].id));
      if (b != k_none && b != a &&
          std::find(next_to[a].begin(), next_to[a].end(), b) == next_to[a].end()) {
        next_to[a].push_back(b);
      }
    }
  }
  overland_.assign(n * n, k_far);
  using Item = std::pair<double, std::uint32_t>;
  for (std::uint32_t from = 0; from < n; ++from) {
    double* km = overland_.data() + from * n;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
    km[from] = 0.0;
    open.emplace(0.0, from);
    while (!open.empty()) {
      const auto [d, at] = open.top();
      open.pop();
      if (d > km[at]) continue;
      for (const auto to : next_to[at]) {
        const double next = d + SeaParams::k_land_cost *
                                    distance_km(middle[at].first, middle[at].second,
                                                middle[to].first, middle[to].second);
        if (next < km[to]) {
          km[to] = next;
          open.emplace(next, to);
        }
      }
    }
  }

  // The best way with every strait open, then without each in turn.
  std::vector<double> km;
  const auto best_ways = [&](std::uint16_t shut) {
    std::vector<double> best(overland_);
    for (std::uint32_t from = 0; from < n; ++from) {
      sail(from, shut, km, nullptr);
      for (std::size_t to = 0; to < n; ++to) {
        for (const auto p : access_[to]) {
          best[from * n + to] = std::min(best[from * n + to], km[p]);
        }
      }
    }
    return best;
  };
  const auto open_way = best_ways(0);
  detour_.clear();
  for (std::size_t s = 0; s < straits.size(); ++s) {
    const auto without = best_ways(static_cast<std::uint16_t>(1u << s));
    auto& longer = detour_.emplace_back(n * n, 0.0f);
    for (std::size_t i = 0; i < n * n; ++i) {
      if (!(open_way[i] > 0.0) || !std::isfinite(open_way[i])) continue;
      if (!std::isfinite(without[i])) {
        longer[i] = -1.0f;
      } else if (without[i] > open_way[i] * (1.0 + 1e-9)) {
        longer[i] = static_cast<float>(without[i] / open_way[i] - 1.0);
      }
    }
  }
}

std::vector<std::vector<std::uint32_t>> SeaMap::lanes_from(std::uint32_t from,
                                                           std::uint16_t shut) const {
  const std::size_t n = access_.size();
  std::vector<std::vector<std::uint32_t>> out(n);
  if (from >= n) return out;
  std::vector<double> km;
  std::vector<std::uint32_t> via;
  sail(from, shut, km, &via);
  for (std::size_t to = 0; to < n; ++to) {
    if (to == from) continue;
    std::uint32_t at = k_none;
    double best = overland_[from * n + to];
    for (const auto p : access_[to]) {
      if (km[p] < best) {
        best = km[p];
        at = p;
      }
    }
    while (at != k_none && via[at] != k_none) {
      const auto lane = via[at];
      out[to].push_back(lane);
      at = lanes[lane].a == at ? lanes[lane].b : lanes[lane].a;
    }
  }
  return out;
}

std::shared_ptr<const SeaMap> parse_sea_map(std::string_view csv, const RegionMap& map) {
  auto sea = std::make_shared<SeaMap>();
  std::unordered_map<std::string, std::uint32_t> index;
  const auto add_point = [&](std::string_view id, std::string_view lat, std::string_view lon) {
    const auto at = static_cast<std::uint32_t>(sea->points.size());
    if (!index.emplace(std::string(id), at).second) {
      throw std::runtime_error("sea_lanes: point '" + std::string(id) + "' twice");
    }
    sea->points.push_back({std::string(id), number(lat), number(lon)});
    return at;
  };
  const auto point = [&](std::string_view id) {
    const auto it = index.find(std::string(id));
    if (it == index.end()) {
      throw std::runtime_error("sea_lanes: unknown point '" + std::string(id) + "'");
    }
    return it->second;
  };
  for (auto line : split(csv, '\n')) {
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    if (line.empty() || line.front() == '#') continue;
    const auto f = split(line, ',');
    if (f[0] == "point" && f.size() == 4) {
      (void)add_point(f[1], f[2], f[3]);
    } else if (f[0] == "strait" && f.size() == 6) {
      Strait s;
      s.name = std::string(f[2]);
      s.point = add_point(f[1], f[3], f[4]);
      for (const auto r : split(f[5], ';')) {
        if (!map.find(r)) {
          throw std::runtime_error("sea_lanes: unknown region '" + std::string(r) + "'");
        }
        s.shores.emplace_back(r);
      }
      sea->straits.push_back(std::move(s));
      if (sea->straits.size() > k_max_straits) throw std::runtime_error("sea_lanes: too many straits");
    } else if (f[0] == "lane" && (f.size() == 3 || f.size() == 4)) {
      SeaLane lane;
      lane.a = point(f[1]);
      lane.b = point(f[2]);
      lane.line.emplace_back(sea->points[lane.a].lat, sea->points[lane.a].lon);
      if (f.size() == 4 && !f[3].empty()) {
        for (const auto bend : split(f[3], ';')) {
          const auto at = split(bend, ' ');
          if (at.size() != 2) throw std::runtime_error("sea_lanes: bad bend");
          lane.line.emplace_back(number(at[0]), number(at[1]));
        }
      }
      lane.line.emplace_back(sea->points[lane.b].lat, sea->points[lane.b].lon);
      for (std::size_t i = 1; i < lane.line.size(); ++i) {
        lane.km += distance_km(lane.line[i - 1].first, lane.line[i - 1].second, lane.line[i].first,
                               lane.line[i].second);
      }
      sea->lanes.push_back(std::move(lane));
    } else if (f[0] == "access" && f.size() == 3) {
      sea->country_of_.emplace(std::string(f[1]), static_cast<std::uint32_t>(sea->access_.size()));
      auto& ports = sea->access_.emplace_back();
      for (const auto p : split(f[2], ';')) ports.push_back(point(p));
    } else {
      throw std::runtime_error("sea_lanes: bad row '" + std::string(line) + "'");
    }
  }
  sea->work_out_routes(map);
  return sea;
}

double SeaControl::loss(std::size_t a, std::size_t b) const noexcept {
  if (!any_closed || a >= on_map.size() || b >= on_map.size()) return 0.0;
  const auto shut = static_cast<std::uint16_t>(closed[a] | closed[b]);
  if (shut == 0) return 0.0;
  double worst = 0.0;
  for (std::size_t s = 0; s < holder.size(); ++s) {
    if ((shut & (1u << s)) == 0) continue;
    const double longer = map->detour(s, on_map[a], on_map[b]);
    worst = std::max(worst, longer < 0.0 ? 1.0 : std::min(1.0, SeaParams::k_detour_loss * longer));
  }
  return worst;
}

SeaControl sea_control(const WorldState& world) {
  SeaControl out;
  const auto& regions = world.forces().map();
  if (!regions || !regions->sea) return out;
  out.map = regions->sea.get();
  const auto& countries = world.countries();
  const std::size_t n = countries.size();
  out.on_map.reserve(n);
  for (const auto& c : countries) out.on_map.push_back(out.map->country(c.id));
  out.closed.assign(n, 0);

  // Who stands on the shores, in one pass over the regions.
  std::unordered_map<std::string_view, std::string_view> shore_owner;
  for (const auto& s : out.map->straits) {
    for (const auto& r : s.shores) shore_owner.emplace(r, std::string_view{});
  }
  for (const auto& r : world.regions()) {
    if (r.rebelling) continue;
    if (const auto it = shore_owner.find(r.id); it != shore_owner.end()) it->second = r.country;
  }
  for (std::size_t s = 0; s < out.map->straits.size(); ++s) {
    const auto& shores = out.map->straits[s].shores;
    std::size_t holder = n;
    double best = 0.0;
    for (std::size_t c = 0; c < n; ++c) {
      double army = 0.0;
      for (const auto& r : shores) {
        const auto owner = shore_owner[r];
        if (owner.empty()) continue;
        if (owner == countries[c].id) {
          army = countries[c].army_strength;
          break;
        }
        if (army == 0.0 && projects_power(countries[c]) && world.allied(countries[c].id, owner)) {
          army = AssessmentParams::k_allied_projection_far * countries[c].army_strength;
        }
      }
      if (army > best) {
        best = army;
        holder = c;
      }
    }
    out.holder.push_back(holder);
    if (holder == n) continue;
    for (std::size_t c = 0; c < n; ++c) {
      if (c == holder || !world.at_war(countries[holder].id, countries[c].id)) continue;
      const auto* guard = route_guardian(world, countries[c]);
      if (guard && guard->id != countries[holder].id &&
          AssessmentParams::k_allied_projection_far * guard->army_strength > best) {
        continue; // forced open
      }
      out.closed[c] = static_cast<std::uint16_t>(out.closed[c] | (1u << s));
      out.any_closed = true;
    }
  }
  return out;
}

std::vector<double> strait_traffic(const WorldState& world, const SeaControl& control,
                                   std::size_t country) {
  std::vector<double> out(control.holder.size(), 0.0);
  if (!control.map || country >= control.on_map.size()) return out;
  double all = 0.0;
  for (std::size_t j = 0; j < world.countries().size(); ++j) {
    const double w = world.countries()[j].external.world_weight;
    if (j == country || !(w > 0.0)) continue;
    all += w;
    for (std::size_t s = 0; s < out.size(); ++s) {
      if (control.map->detour(s, control.on_map[country], control.on_map[j]) != 0.0) out[s] += w;
    }
  }
  for (auto& share : out) share = all > 0.0 ? share / all : 0.0;
  return out;
}

std::vector<double> lane_traffic(const WorldState& world, const SeaControl& control,
                                 std::size_t country) {
  std::vector<double> out;
  if (!control.map || country >= control.on_map.size()) return out;
  out.assign(control.map->lanes.size(), 0.0);
  const auto ways = control.map->lanes_from(control.on_map[country], control.closed[country]);
  double all = 0.0;
  for (std::size_t j = 0; j < world.countries().size(); ++j) {
    const double w = world.countries()[j].external.world_weight;
    if (j == country || !(w > 0.0)) continue;
    all += w;
    if (control.on_map[j] >= ways.size()) continue;
    for (const auto lane : ways[control.on_map[j]]) out[lane] += w;
  }
  for (auto& share : out) share = all > 0.0 ? share / all : 0.0;
  return out;
}

} // namespace gsg
