#include "gsg/sim/supply.hpp"

#include "gsg/sim/goods.hpp"
#include "gsg/sim/naval.hpp"
#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <unordered_map>
#include <utility>

namespace gsg {

namespace {

double clamp01(double v) noexcept { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

const RegionState* find_region(const WorldState& w, std::string_view id) noexcept {
  for (const auto& r : w.regions()) {
    if (r.id == id) return &r;
  }
  return nullptr;
}

} // namespace

double SupplyMap::at(const RegionMap& map, std::string_view region) const noexcept {
  const auto i = map.index(region);
  // A region off the map (a city state with no geography) can't be traced:
  // treat it as supplied rather than starve its army.
  if (i == k_no_region || i >= level.size()) return 1.0;
  return level[i];
}

SupplyIndex::SupplyIndex(const WorldState& world) {
  const auto& map = world.forces().map();
  if (!map) return;
  by_map.assign(map->regions.size(), nullptr);
  for (const auto& r : world.regions()) {
    const auto i = map->index(r.id);
    if (i != k_no_region) {
      by_map[i] = &r;
      held[r.country].push_back(i);
    }
  }
}

SupplyMap trace_supply(const WorldState& world, std::string_view country) {
  return trace_supply(world, SupplyIndex(world), country);
}

SupplyMap trace_supply(const WorldState& world, const SupplyIndex& index, std::string_view country) {
  SupplyMap out;
  out.country = std::string(country);
  const auto& map = world.forces().map();
  if (!map || index.by_map.size() != map->regions.size()) return out;
  const std::size_t n = map->regions.size();
  const auto& state = index.by_map;
  out.level.assign(n, 0.0f);
  out.on_network.assign(n, 0);

  // Relations with each holder, looked up once per trace.
  std::unordered_map<std::string_view, std::uint8_t> relation; // bit 1 friendly, bit 2 enemy
  const auto relation_to = [&](const std::string& holder) -> std::uint8_t {
    if (holder == country) return 1;
    const auto it = relation.find(holder);
    if (it != relation.end()) return it->second;
    const std::uint8_t r = static_cast<std::uint8_t>((world.allied(country, holder) ? 1 : 0) |
                                                     (world.at_war(country, holder) ? 2 : 0));
    relation.emplace(holder, r);
    return r;
  };
  // Supply runs through ground the country or an ally holds, not in rebellion.
  const auto passable = [&](std::uint32_t i) {
    const auto* r = state[i];
    return r && !r->rebelling && (relation_to(r->country) & 1) != 0;
  };

  std::vector<std::uint32_t> frontier;
  const auto flood = [&](std::size_t from) {
    for (std::size_t head = from; head < frontier.size(); ++head) {
      for (const auto nb : map->regions[frontier[head]].neighbors) {
        if (nb >= n || out.on_network[nb] || !passable(nb)) continue;
        out.on_network[nb] = 1;
        frontier.push_back(nb);
      }
    }
  };
  // Sources: the capital (national HQ) and the country's depots, in regions
  // it holds itself.
  const auto add_source = [&](std::string_view region) {
    const auto i = map->index(region);
    if (i == k_no_region || !state[i] || state[i]->country != country || !passable(i) ||
        out.on_network[i]) {
      return;
    }
    out.on_network[i] = 1;
    frontier.push_back(i);
  };
  if (const auto* c = world.find_country(country)) add_source(c->capital_region);
  for (const auto& d : world.forces().depots()) add_source(d);
  if (frontier.empty()) {
    // The capital has fallen and no depot stands: the government runs the
    // war from its most populous region left.
    const auto held = index.held.find(std::string(country));
    const RegionState* best = nullptr;
    if (held != index.held.end()) {
      for (const auto i : held->second) {
        if (passable(i) && (!best || state[i]->population > best->population)) best = state[i];
      }
    }
    if (best) add_source(best->id);
  }
  out.has_source = !frontier.empty();
  flood(0);

  // Ground the country holds but cannot reach overland from a source: an
  // island, an exclave. It is supplied by sea unless it touches an enemy's
  // ground (a pocket cut off at the front). With ships (naval.hpp) ground
  // with a port is supplied there too, but not past enemy warships lying off
  // every port it has.
  const SeaSupply sea = map->grid ? sea_supply(world, country) : SeaSupply{};
  if (out.has_source) {
    const auto held = index.held.find(std::string(country));
    if (held != index.held.end()) {
      std::vector<std::uint8_t> seen(n, 0);
      for (const auto start : held->second) {
        if (out.on_network[start] || seen[start] || !passable(start)) continue;
        std::vector<std::uint32_t> part{start};
        seen[start] = 1;
        bool contested = false;
        for (std::size_t head = 0; head < part.size(); ++head) {
          for (const auto nb : map->regions[part[head]].neighbors) {
            if (nb >= n || seen[nb]) continue;
            if (state[nb] && (relation_to(state[nb]->country) & 2) != 0) contested = true;
            if (!passable(nb)) continue;
            seen[nb] = 1;
            part.push_back(nb);
          }
        }
        bool port = false;
        bool open_port = false;
        for (const auto i : part) {
          if (!map->grid || !map->grid->port(i)) continue;
          port = true;
          if (std::find(sea.blockaded.begin(), sea.blockaded.end(), map->regions[i].id) ==
              sea.blockaded.end()) {
            open_port = true;
          }
        }
        if (port && !open_port) continue;
        if (contested && !(open_port && sea.carriers)) continue;
        const std::size_t from = frontier.size();
        for (const auto i : part) {
          out.on_network[i] = 1;
          frontier.push_back(i);
        }
        flood(from);
      }
    }
  }

  // Past the network: supply carries a reach out from each network region
  // into neighbouring ground, and fades over the last stretch.
  std::unordered_map<std::uint32_t, double> remaining;
  using Item = std::pair<double, std::uint32_t>; // remaining km, region
  const auto later = [](const Item& a, const Item& b) {
    return a.first < b.first || (a.first == b.first && a.second > b.second);
  };
  std::priority_queue<Item, std::vector<Item>, decltype(later)> q(later);
  const auto offer = [&](std::uint32_t nb, double left) {
    if (left <= 0.0) return;
    auto [it, fresh] = remaining.emplace(nb, left);
    if (!fresh) {
      if (left <= it->second) return;
      it->second = left;
    }
    q.push({left, nb});
  };
  for (const auto i : frontier) {
    out.level[i] = 1.0f;
    bool edge = false;
    for (const auto nb : map->regions[i].neighbors) {
      if (nb < n && !out.on_network[nb]) edge = true;
    }
    if (!edge) continue;
    const double infra = clamp01(state[i]->infrastructure);
    const double reach =
        (world.forces().has_depot(map->regions[i].id) ? ForcesParams::k_depot_reach_km
                                                      : ForcesParams::k_supply_reach_km) *
        (0.5 + infra);
    for (const auto nb : map->regions[i].neighbors) {
      if (nb >= n || out.on_network[nb]) continue;
      offer(nb, reach - region_distance_km(map->regions[i], map->regions[nb]));
    }
  }
  while (!q.empty()) {
    const auto [left, i] = q.top();
    q.pop();
    if (left < remaining[i]) continue;
    for (const auto nb : map->regions[i].neighbors) {
      if (nb >= n || out.on_network[nb]) continue;
      offer(nb, left - region_distance_km(map->regions[i], map->regions[nb]));
    }
  }
  for (const auto& [i, left] : remaining) {
    out.level[i] = static_cast<float>(clamp01(left / ForcesParams::k_supply_fade_km));
  }
  // Ships lying off a coast supply whoever fights there.
  for (const auto& region : sea.lying) {
    if (const auto i = map->index(region); i != k_no_region) out.level[i] = 1.0f;
  }
  return out;
}

double company_supply(const WorldState& world, const Company& company) {
  const auto& map = world.forces().map();
  if (!map) return 1.0;
  return trace_supply(world, company.owner).at(*map, company.region);
}

double depot_cost_money(const WorldState& world, std::string_view country) noexcept {
  return ForcesParams::k_depot_cost_musd * money_per_musd(world, country);
}

int depots_held(const WorldState& world, std::string_view country) {
  int held = 0;
  for (const auto& d : world.forces().depots()) {
    const auto* r = find_region(world, d);
    if (r && r->country == country) ++held;
  }
  return held;
}

PurchaseResult build_depot(WorldState& world, std::string_view country, std::string_view region) {
  PurchaseResult res;
  if (!world.forces().map()) {
    res.error = ForcesError::NoMap;
    return res;
  }
  auto* c = world.find_country(country);
  if (!c) {
    res.error = ForcesError::UnknownCountry;
    return res;
  }
  const auto* r = find_region(world, region);
  if (!r) {
    res.error = ForcesError::UnknownRegion;
    return res;
  }
  if (r->country != country) {
    res.error = ForcesError::NotOwnRegion;
    return res;
  }
  if (r->rebelling) {
    res.error = ForcesError::RegionRebelling;
    return res;
  }
  if (world.forces().has_depot(region)) {
    res.error = ForcesError::DepotExists;
    return res;
  }
  if (depots_held(world, country) >= ForcesParams::k_max_depots) {
    res.error = ForcesError::TooManyDepots;
    return res;
  }
  const double cost = depot_cost_money(world, country);
  res.cost_money = cost;
  if (c->treasury < cost) {
    res.error = ForcesError::NotEnoughMoney;
    return res;
  }
  c->treasury -= cost;
  auto& d = world.forces().depots();
  d.insert(std::lower_bound(d.begin(), d.end(), region,
                            [](const std::string& a, std::string_view b) { return std::string_view(a) < b; }),
           std::string(region));
  return res;
}

double depot_upkeep_musd_year(const WorldState& world, std::string_view country) {
  return depots_held(world, country) * ForcesParams::k_depot_upkeep_musd_year;
}

double army_goods_cover(const WorldState& world, std::string_view country,
                        double RegionState::*stock) {
  double held = 0.0;
  double reference = 0.0;
  for (const auto& r : world.regions()) {
    if (r.country != country) continue;
    held += std::max(0.0, r.*stock);
    reference += army_reference_stock(r, stock);
  }
  if (!(reference > 0.0)) return 1.0;
  return clamp01(held / (ForcesParams::k_army_short_coverage * reference));
}

double draw_national_stock(WorldState& world, std::string_view country,
                           double RegionState::*stock, double amount) {
  if (!(amount > 0.0)) return 0.0;
  double total = 0.0;
  for (const auto& r : world.regions()) {
    if (r.country == country && r.*stock > 0.0) total += r.*stock;
  }
  if (total <= 0.0) return 0.0;
  const double take = std::min(amount, total);
  const double share = take / total;
  for (auto& r : world.regions()) {
    if (r.country == country && r.*stock > 0.0) r.*stock -= r.*stock * share;
  }
  return take;
}

void ai_build_depot(WorldState& world, std::string_view country) {
  const auto& map = world.forces().map();
  if (!map) return;
  const auto* c = world.find_country(country);
  if (!c || depots_held(world, country) >= ForcesParams::k_ai_max_depots) return;
  if (c->treasury < depot_cost_money(world, country) * 4.0) return;
  const auto supply = trace_supply(world, country);
  // The worst-supplied company that is short.
  const Company* worst = nullptr;
  double worst_level = ForcesParams::k_ai_depot_supply;
  for (const auto& co : world.forces().companies()) {
    if (co.owner != country) continue;
    const double s = supply.at(*map, co.region);
    if (s < worst_level) {
      worst_level = s;
      worst = &co;
    }
  }
  if (!worst) return;
  const auto* at = map->find(worst->region);
  if (!at) return;
  // The nearest region the country holds itself on its network.
  std::vector<std::uint8_t> own(map->regions.size(), 0);
  for (const auto& r : world.regions()) {
    const auto i = map->index(r.id);
    if (i != k_no_region && r.country == country && !r.rebelling) own[i] = 1;
  }
  std::string best;
  double best_km = std::numeric_limits<double>::infinity();
  for (std::size_t i = 0; i < map->regions.size(); ++i) {
    if (!supply.on_network[i] || !own[i]) continue;
    const auto& g = map->regions[i];
    if (world.forces().has_depot(g.id)) continue;
    const double km = region_distance_km(g, *at);
    if (km < best_km) {
      best_km = km;
      best = g.id;
    }
  }
  if (!best.empty()) (void)build_depot(world, country, best);
}

} // namespace gsg
