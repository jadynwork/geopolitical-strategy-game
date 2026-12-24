#include "gsg/sim/naval.hpp"

#include "forces_detail.hpp"
#include "gsg/sim/equipment.hpp"
#include "gsg/sim/sea.hpp"
#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <queue>
#include <unordered_map>
#include <utility>

namespace gsg {

using detail::may_enter;
using NP = NavalParams;

namespace {

constexpr double k_far = std::numeric_limits<double>::infinity();

using RegionIndex = std::unordered_map<std::string_view, const RegionState*>;

[[nodiscard]] RegionIndex index_regions(const WorldState& w) {
  RegionIndex out;
  out.reserve(w.regions().size() * 2);
  for (const auto& r : w.regions()) out.emplace(r.id, &r);
  return out;
}

[[nodiscard]] const RegionState* find_region(const WorldState& w, std::string_view id) noexcept {
  for (const auto& r : w.regions()) {
    if (r.id == id) return &r;
  }
  return nullptr;
}

[[nodiscard]] double km_between(SeaSpot a, SeaSpot b) noexcept {
  return distance_km(a.lat, a.lon, b.lat, b.lon);
}

[[nodiscard]] double population_of(const WorldState& w, std::string_view country) noexcept {
  double pop = 0.0;
  for (const auto& r : w.regions()) {
    if (r.country == country) pop += std::max(0.0, r.population);
  }
  return pop;
}

/// Own or allied ground: a fleet can lie there, repair and take men on.
[[nodiscard]] bool friendly(const WorldState& w, std::string_view country, const RegionState& r) noexcept {
  return r.country == country || w.allied(country, r.country);
}

void tell(WorldState& w, NavalEvent e) {
  e.day = w.forces().day();
  auto& log = w.forces().naval_events();
  log.push_back(std::move(e));
  if (log.size() > ForcesState::k_report_keep) log.erase(log.begin());
}

/// Lies in or off a port with nothing to do.
[[nodiscard]] bool idle(const Fleet& f) noexcept {
  return !f.building() && !f.at_sea() && f.pickup.empty() && f.landing.empty();
}

[[nodiscard]] double warship_power(const Fleet& f) noexcept {
  double power = 0.0;
  for (std::size_t k = 0; k < k_ship_class_count; ++k) {
    const auto& s = ship_specs()[k];
    if (s.room == 0) power += f.ships[k] * s.power;
  }
  return power;
}

/// The straits closed to a country's ships today.
[[nodiscard]] std::vector<SeaSpot> shut_straits(const WorldState& w, std::string_view country) {
  std::vector<SeaSpot> out;
  if (!w.at_war_with_anyone(country)) return out;
  const auto control = sea_control(w);
  if (!control.any_closed) return out;
  for (std::size_t c = 0; c < w.countries().size(); ++c) {
    if (w.countries()[c].id != country) continue;
    for (std::size_t s = 0; s < control.holder.size(); ++s) {
      if ((control.closed[c] & (1u << s)) == 0) continue;
      const auto& p = control.map->points[control.map->straits[s].point];
      out.push_back({p.lat, p.lon});
    }
  }
  return out;
}

/// Puts a fleet on course to a region's port. False when there is no way.
bool sail_to(WorldState& w, Fleet& f, std::string_view region) {
  const auto* to = region_port(w, region);
  SeaSpot at;
  if (!to || !fleet_position(w, f, at)) return false;
  if (f.at_sea() ? f.to == region : f.port == region) return true;
  auto way = w.forces().map()->grid->route(at, *to, shut_straits(w, f.owner));
  if (!way.found()) return false;
  f.course = std::move(way.points);
  f.sailed_km = 0.0;
  f.to = std::string(region);
  return true;
}

/// Off to the nearest port of its own, or an ally's when it has none.
bool send_home(WorldState& w, Fleet& f) {
  SeaSpot at;
  if (!fleet_position(w, f, at)) return false;
  f.on_station = false;
  std::vector<std::pair<double, const RegionState*>> ports;
  for (const auto& r : w.regions()) {
    if (!friendly(w, f.owner, r)) continue;
    if (const auto* p = region_port(w, r.id)) {
      // An ally's port only when there is none of its own.
      ports.emplace_back(km_between(at, *p) + (r.country == f.owner ? 0.0 : 1.0e6) +
                             (r.rebelling ? 1.0e5 : 0.0),
                         &r);
    }
  }
  const std::size_t tries = std::min<std::size_t>(3, ports.size());
  std::partial_sort(ports.begin(), ports.begin() + static_cast<std::ptrdiff_t>(tries), ports.end(),
                    [](const auto& a, const auto& b) {
                      return a.first != b.first ? a.first < b.first : a.second->id < b.second->id;
                    });
  for (std::size_t i = 0; i < tries; ++i) {
    if (sail_to(w, f, ports[i].second->id)) return true;
  }
  return false;
}

/// Those aboard a fleet that gave up its landing go where it goes. Whoever
/// waits for it ashore need not wait.
void follow_fleet(WorldState& w, const Fleet& f) {
  for (auto& c : w.forces().companies()) {
    if (c.fleet != f.id) continue;
    if (c.aboard()) {
      c.sea_target = f.at_sea() ? f.to : f.port;
    } else {
      leave_fleet(w, c);
      if (c.path.empty()) c.order = CompanyOrder::Hold;
    }
  }
}

/// Km of road from a region to every other the country may enter, as marches
/// count it.
[[nodiscard]] std::vector<double> road_km(const WorldState& w, const RegionIndex& idx,
                                          std::string_view country, std::uint32_t from) {
  const auto& map = *w.forces().map();
  std::vector<double> km(map.regions.size(), k_far);
  std::unordered_map<std::string_view, bool> open_to;
  const auto open = [&](std::uint32_t i) {
    const auto it = idx.find(map.regions[i].id);
    if (it == idx.end()) return false;
    const auto [at, fresh] = open_to.try_emplace(it->second->country, false);
    if (fresh) at->second = may_enter(w, country, it->second->country);
    return at->second;
  };
  using Item = std::pair<double, std::uint32_t>;
  std::priority_queue<Item, std::vector<Item>, std::greater<>> todo;
  km[from] = 0.0;
  todo.emplace(0.0, from);
  while (!todo.empty()) {
    const auto [d, u] = todo.top();
    todo.pop();
    if (d > km[u]) continue;
    for (const auto v : map.regions[u].neighbors) {
      const double next = d + region_distance_km(map.regions[u], map.regions[v]) /
                                  detail::terrain_speed_factor(map.regions[v].terrain);
      if (next < km[v] && open(v)) {
        km[v] = next;
        todo.emplace(next, v);
      }
    }
  }
  return km;
}

struct Voyage {
  ForcesError error{ForcesError::None};
  std::string pickup;
  std::string landing;
  std::uint32_t fleet{0};
  /// The fleet is already taking companies on for this landing.
  bool joins{false};
};

/// The best port to land at for a company bound for `target`, coming from
/// `at`. Empty when no port leads there.
[[nodiscard]] std::string landing_for(const WorldState& w, const RegionIndex& idx,
                                      std::string_view country, std::uint32_t target, SeaSpot at) {
  const auto& map = *w.forces().map();
  const auto km = road_km(w, idx, country, target);
  double best = k_far;
  std::string out;
  for (std::uint32_t i = 0; i < map.regions.size(); ++i) {
    const auto* port = map.grid->port(i);
    if (!port || !(km[i] < k_far)) continue;
    const auto it = idx.find(map.regions[i].id);
    if (it == idx.end() || !may_enter(w, country, it->second->country)) continue;
    const double score = NP::k_road_factor * (km[i] + (friendly(w, country, *it->second)
                                                           ? 0.0
                                                           : NP::k_hostile_landing_km)) +
                         km_between(at, *port);
    if (score < best) {
      best = score;
      out = map.regions[i].id;
    }
  }
  return out;
}

[[nodiscard]] Voyage plan_voyage(const WorldState& w, const Company& c, std::string_view target) {
  Voyage v;
  const auto fail = [&](ForcesError e) {
    v.error = e;
    return v;
  };
  const auto& f = w.forces();
  const auto& map = f.map();
  if (!map) return fail(ForcesError::NoMap);
  if (!map->grid) return fail(ForcesError::NoPath);
  const auto to = map->index(target);
  const auto from = map->index(c.region);
  const auto idx = index_regions(w);
  const auto goal = idx.find(target);
  if (goal == idx.end()) return fail(ForcesError::UnknownRegion);
  if (to == k_no_region || from == k_no_region || !may_enter(w, c.owner, goal->second->country)) {
    return fail(ForcesError::NoPath);
  }
  const auto& here = map->regions[from];
  v.landing = landing_for(w, idx, c.owner, to, {here.lat, here.lon});
  if (v.landing.empty()) return fail(ForcesError::NoPath);
  const auto* landing = map->grid->port(map->index(v.landing));

  // A fleet that is already loading for the same shore.
  const auto km = road_km(w, idx, c.owner, from);
  const int load = company_load(c);
  for (const auto& fleet : f.fleets()) {
    if (fleet.owner != c.owner || fleet.building() || fleet.pickup.empty() ||
        fleet.landing != v.landing) {
      continue;
    }
    const auto i = map->index(fleet.pickup);
    if (i == k_no_region || !(km[i] < k_far)) continue;
    const int others = fleet_load(w, fleet.id) - (c.fleet == fleet.id ? load : 0);
    if (fleet_room(fleet) - others < load) continue;
    v.pickup = fleet.pickup;
    v.fleet = fleet.id;
    v.joins = true;
    return v;
  }

  double best = k_far;
  for (std::uint32_t i = 0; i < map->regions.size(); ++i) {
    const auto* port = map->grid->port(i);
    if (!port || !(km[i] < k_far)) continue;
    const auto it = idx.find(map->regions[i].id);
    if (it == idx.end() || (i != from && (!friendly(w, c.owner, *it->second) || it->second->rebelling))) {
      continue;
    }
    const double score = NP::k_road_factor * km[i] + km_between(*port, *landing);
    if (score < best) {
      best = score;
      v.pickup = map->regions[i].id;
    }
  }
  if (v.pickup.empty() || v.pickup == v.landing) return fail(ForcesError::NoPath);

  // The free fleet that gets it there first.
  const auto* pickup = map->grid->port(map->index(v.pickup));
  bool any = false;
  bool big_enough = false;
  double soonest = k_far;
  for (const auto& fleet : f.fleets()) {
    const int room = fleet_room(fleet);
    if (fleet.owner != c.owner || fleet.building() || room == 0) continue;
    any = true;
    if (room < load) continue;
    big_enough = true;
    const int others = fleet_load(w, fleet.id) - (c.fleet == fleet.id && !c.aboard() ? load : 0);
    if (others > 0) continue;
    SeaSpot at;
    if (!fleet_position(w, fleet, at)) continue;
    const double days = (km_between(at, *pickup) + km_between(*pickup, *landing)) /
                        std::max(1.0, fleet_speed_km_day(fleet));
    if (days < soonest) {
      soonest = days;
      v.fleet = fleet.id;
    }
  }
  if (v.fleet == 0) {
    return fail(!any ? ForcesError::NoShip
                     : (big_enough ? ForcesError::ShipsBusy : ForcesError::ShipsTooSmall));
  }
  return v;
}

void put_aboard(Company& c, const Fleet& f) {
  c.fleet = f.id;
  c.region.clear();
  c.path.clear();
  c.progress_km = 0.0;
  c.site_region.clear();
  c.site_moving = false;
  c.site_progress_km = 0.0;
}

/// Everyone aboard goes ashore where the fleet lies, and marches on.
void disembark(WorldState& w, Fleet& f) {
  int landed = 0;
  for (auto& c : w.forces().companies()) {
    if (c.fleet != f.id || !c.region.empty()) continue;
    c.region = f.port;
    c.fleet = 0;
    c.order = CompanyOrder::Hold;
    const std::string onward = std::exchange(c.sea_target, {});
    if (!onward.empty() && onward != f.port) {
      c.path = find_path(w, c.owner, f.port, onward);
      if (!c.path.empty()) c.order = CompanyOrder::Move;
    }
    ++landed;
  }
  if (landed > 0) {
    NavalEvent e;
    e.kind = NavalEvent::Kind::Landed;
    e.country = f.owner;
    e.fleet = f.name;
    e.region = f.port;
    e.count = landed;
    if (const auto* p = region_port(w, f.port)) e.at = *p;
    tell(w, std::move(e));
  }
}

/// What a fleet lying in or off a port does today.
void lie_in_port(WorldState& w, Fleet& f, const RegionIndex& idx, int ashore, int aboard) {
  const auto here = idx.find(f.port);
  if (here == idx.end()) return;
  const RegionState& region = *here->second;
  const bool ours = friendly(w, f.owner, region);

  if (!f.pickup.empty()) {
    if (ashore + aboard == 0) {
      f.pickup.clear();
      f.landing.clear();
    } else if (f.port == f.pickup) {
      for (auto& c : w.forces().companies()) {
        if (c.fleet == f.id && c.region == f.port && c.path.empty() && c.engagement == 0 &&
            c.training_days == 0) {
          put_aboard(c, f);
          --ashore;
          ++aboard;
        }
      }
      if (ashore > 0) return;  // waits for the rest
      f.pickup.clear();
    } else {
      if (!sail_to(w, f, f.pickup)) f.pickup.clear();  // the booked ones leave tomorrow
      return;
    }
  }
  if (aboard > 0) {
    const bool there = f.landing.empty() ? ours : f.landing == f.port;
    if (there && may_enter(w, f.owner, region.country)) {
      f.landing.clear();
      disembark(w, f);
      return;
    }
    if (!f.landing.empty()) {
      const auto it = idx.find(f.landing);
      if (it != idx.end() && may_enter(w, f.owner, it->second->country) && !there &&
          sail_to(w, f, f.landing)) {
        return;
      }
      f.landing.clear();  // peace or a closed strait: back home
      if (ours) {
        disembark(w, f);
        return;
      }
    }
  }
  f.landing.clear();
  if (ours) {
    if (region.country == f.owner) {
      f.damage = std::max(0.0, f.damage - NP::k_repair_per_day * fleet_hull(f));
    }
    return;
  }
  // Off a foreign coast it stays for those ashore, or when told to.
  const bool cover = std::any_of(
      w.forces().companies().begin(), w.forces().companies().end(),
      [&](const Company& c) { return c.owner == f.owner && c.region == f.port; });
  if (w.at_war(f.owner, region.country) && (cover || (f.on_station && aboard == 0))) return;
  (void)send_home(w, f);
  follow_fleet(w, f);
}

/// Ships on the slips: launched when done, lost with their port.
void work_on_slips(WorldState& w, const RegionIndex& idx) {
  auto& fleets = w.forces().fleets();
  for (std::size_t i = 0; i < fleets.size(); ++i) {
    Fleet& f = fleets[i];
    if (!f.building()) continue;
    const auto it = idx.find(f.port);
    if (it == idx.end() || it->second->country != f.owner) {
      NavalEvent e;
      e.kind = NavalEvent::Kind::Lost;
      e.country = f.owner;
      e.region = f.port;
      e.count = ship_count(f);
      tell(w, std::move(e));
      f.ships = {};
      continue;
    }
    if (--f.build_days > 0) continue;
    NavalEvent e;
    e.kind = NavalEvent::Kind::Launched;
    e.country = f.owner;
    e.region = f.port;
    e.count = ship_count(f);
    if (const auto* p = region_port(w, f.port)) e.at = *p;
    Fleet* with = nullptr;
    for (auto& other : fleets) {
      if (other.id != f.id && other.owner == f.owner && other.port == f.port && idle(other) &&
          ship_count(other) > 0) {
        with = &other;
        break;
      }
    }
    if (with) {
      for (std::size_t k = 0; k < k_ship_class_count; ++k) {
        with->ships[k] = static_cast<std::uint16_t>(with->ships[k] + f.ships[k]);
      }
      f.ships = {};
      e.fleet = with->name;
    } else {
      f.name = detail::ordinal(++w.forces().name_counters()[f.owner + ":fleet"]) + " Fleet";
      e.fleet = f.name;
    }
    tell(w, std::move(e));
  }
}

/// Sinks ships while the damage lasts: warships first, small ones before
/// big ones. Returns how many.
int sink(Fleet& f) {
  int lost = 0;
  while (ship_count(f) > 0) {
    std::size_t next = k_ship_class_count;
    const auto rank = [](std::size_t k) {
      const auto& s = ship_specs()[k];
      return std::pair<int, double>{s.room > 0 ? 1 : 0, s.hull};
    };
    for (std::size_t k = 0; k < k_ship_class_count; ++k) {
      if (f.ships[k] > 0 && (next == k_ship_class_count || rank(k) < rank(next))) next = k;
    }
    const double hull = ship_specs()[next].hull;
    if (f.damage < hull) break;
    f.damage -= hull;
    --f.ships[next];
    ++lost;
  }
  if (ship_count(f) == 0) f.damage = 0.0;
  return lost;
}

/// Men aboard who no longer have room drown. Returns how many.
int drown(WorldState& w, const Fleet& f) {
  int load = 0;
  for (const auto& c : w.forces().companies()) {
    if (c.fleet == f.id && c.region.empty()) load += company_load(c);
  }
  const int room = fleet_room(f);
  if (load <= room) return 0;
  const double kept = static_cast<double>(room) / load;
  int dead = 0;
  for (auto& c : w.forces().companies()) {
    if (c.fleet != f.id || !c.region.empty()) continue;
    const int left = static_cast<int>(std::floor(c.troops * kept));
    const int hurt = static_cast<int>(std::floor(c.wounded * kept));
    dead += c.troops - left + c.wounded - hurt;
    c.troops = left;
    c.wounded = hurt;
    c.vehicles = static_cast<int>(std::floor(c.vehicles * kept));
  }
  detail::count_dead(w, f.owner, dead);
  return dead;
}

void fight(WorldState& w, Fleet& a, Fleet& b, SeaSpot at) {
  const auto day = w.forces().day();
  const auto home = [&](const Fleet& f) {
    if (f.at_sea()) return 1.0;
    const auto* r = find_region(w, f.port);
    return r && r->country == f.owner ? NP::k_home_water : 1.0;
  };
  const double home_a = home(a);
  const double home_b = home(b);
  const double hull_a = std::max(0.01, fleet_hull(a) - a.damage);
  const double hull_b = std::max(0.01, fleet_hull(b) - b.damage);
  std::uint64_t seed = detail::mix64(day * 0x100000001B3ULL ^ (static_cast<std::uint64_t>(a.id) << 32) ^ b.id);
  int lost_a = 0;
  int lost_b = 0;
  double hits_a = 0.0;
  double hits_b = 0.0;
  for (int round = 0; round < NP::k_battle_rounds && ship_count(a) > 0 && ship_count(b) > 0; ++round) {
    const auto swing = [&] {
      seed = detail::mix64(seed);
      return 0.6 + 0.8 * detail::unit_from(seed);
    };
    const double on_b = fleet_power(a) * home_a * NP::k_hit_per_power * swing();
    const double on_a = fleet_power(b) * home_b * NP::k_hit_per_power * swing();
    a.damage += on_a;
    b.damage += on_b;
    hits_a += on_a;
    hits_b += on_b;
    lost_a += sink(a);
    lost_b += sink(b);
  }
  const bool a_loses = ship_count(a) == 0 || (ship_count(b) > 0 && hits_a / hull_a > hits_b / hull_b);
  Fleet& winner = a_loses ? b : a;
  Fleet& loser = a_loses ? a : b;
  NavalEvent e;
  e.kind = NavalEvent::Kind::Battle;
  e.country = winner.owner;
  e.other = loser.owner;
  e.fleet = winner.name;
  e.other_fleet = loser.name;
  e.count = a_loses ? lost_b : lost_a;
  e.other_count = a_loses ? lost_a : lost_b;
  e.drowned = drown(w, a) + drown(w, b);
  e.at = at;
  double nearest = k_far;
  for (const auto& r : w.regions()) {
    const auto* p = region_port(w, r.id);
    if (const double km = p ? km_between(at, *p) : k_far; km < nearest) {
      nearest = km;
      e.region = r.id;
    }
  }
  tell(w, std::move(e));
  a.battle_after = b.battle_after = day + NP::k_battle_pause_days;
  if (ship_count(loser) > 0) {
    // Runs for port; whoever still waits ashore finds another ship.
    loser.pickup.clear();
    loser.landing.clear();
    const auto* r = loser.at_sea() ? nullptr : find_region(w, loser.port);
    if (!r || !friendly(w, loser.owner, *r)) (void)send_home(w, loser);
    follow_fleet(w, loser);
  }
}

void meet_at_sea(WorldState& w, const RegionIndex& idx) {
  auto& fleets = w.forces().fleets();
  const auto day = w.forces().day();
  struct Contact {
    std::size_t fleet;
    SeaSpot at;
    bool sheltered;
  };
  std::vector<Contact> out;
  for (std::size_t i = 0; i < fleets.size(); ++i) {
    const auto& f = fleets[i];
    SeaSpot at;
    if (f.building() || ship_count(f) == 0 || day < f.battle_after || !w.at_war_with_anyone(f.owner) ||
        !fleet_position(w, f, at)) {
      continue;
    }
    const auto it = f.at_sea() ? idx.end() : idx.find(f.port);
    out.push_back({i, at, it != idx.end() && friendly(w, f.owner, *it->second)});
  }
  for (std::size_t i = 0; i < out.size(); ++i) {
    for (std::size_t j = i + 1; j < out.size(); ++j) {
      Fleet& a = fleets[out[i].fleet];
      Fleet& b = fleets[out[j].fleet];
      if (day < a.battle_after) break;
      if (day < b.battle_after || a.owner == b.owner || (out[i].sheltered && out[j].sheltered) ||
          std::abs(out[i].at.lat - out[j].at.lat) > 2.0 ||
          km_between(out[i].at, out[j].at) > NP::k_contact_km || !w.at_war(a.owner, b.owner) ||
          !(warship_power(a) + warship_power(b) > 0.0)) {
        continue;
      }
      const SeaSpot at = out[i].sheltered ? out[j].at : out[i].at;
      fight(w, a, b, at);
    }
  }
}

} // namespace

// ---------------------------------------------------------------- ships

const ShipSpec& ship_spec(ShipClass ship) noexcept {
  const auto i = static_cast<std::size_t>(ship);
  return ship_specs()[i < k_ship_class_count ? i : 0];
}

int ship_count(const Fleet& f) noexcept {
  int n = 0;
  for (const auto s : f.ships) n += s;
  return n;
}

int fleet_room(const Fleet& f) noexcept {
  int room = 0;
  for (std::size_t k = 0; k < k_ship_class_count; ++k) room += f.ships[k] * ship_specs()[k].room;
  return room;
}

double fleet_speed_km_day(const Fleet& f) noexcept {
  double speed = 0.0;
  for (std::size_t k = 0; k < k_ship_class_count; ++k) {
    const double s = ship_specs()[k].speed_km_day;
    if (f.ships[k] > 0 && (speed == 0.0 || s < speed)) speed = s;
  }
  return speed;
}

double fleet_hull(const Fleet& f) noexcept {
  double hull = 0.0;
  for (std::size_t k = 0; k < k_ship_class_count; ++k) hull += f.ships[k] * ship_specs()[k].hull;
  return hull;
}

double fleet_power(const Fleet& f) noexcept {
  double power = 0.0;
  for (std::size_t k = 0; k < k_ship_class_count; ++k) power += f.ships[k] * ship_specs()[k].power;
  const double hull = fleet_hull(f);
  // A battered fleet still fights at half strength.
  return hull > 0.0 ? power * (1.0 - 0.5 * std::clamp(f.damage / hull, 0.0, 1.0)) : 0.0;
}

double fleet_upkeep_musd_year(const Fleet& f) noexcept {
  double cost = 0.0;
  for (std::size_t k = 0; k < k_ship_class_count; ++k) {
    cost += f.ships[k] * ship_specs()[k].upkeep_musd_year;
  }
  return cost;
}

int unit_load(UnitKind kind) noexcept { return unit_spec(kind).vehicles > 0 && kind != UnitKind::Recon ? 2 : 1; }

int company_load(const Company& c) noexcept {
  int load = 0;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    load += c.units[k] * unit_load(static_cast<UnitKind>(k));
  }
  return load;
}

int fleet_load(const WorldState& w, std::uint32_t fleet) noexcept {
  int load = 0;
  for (const auto& c : w.forces().companies()) {
    if (fleet != 0 && c.fleet == fleet) load += company_load(c);
  }
  return load;
}

bool fleet_position(const WorldState& w, const Fleet& f, SeaSpot& out) noexcept {
  if (f.at_sea()) {
    out = course_at(f.course, f.sailed_km);
    return !f.course.empty();
  }
  const auto* p = region_port(w, f.port);
  if (p) out = *p;
  return p != nullptr;
}

double fleet_eta_days(const Fleet& f) noexcept {
  const double speed = fleet_speed_km_day(f);
  return f.at_sea() && speed > 0.0
             ? std::max(0.0, course_length_km(f.course) - f.sailed_km) / speed
             : 0.0;
}

const SeaSpot* region_port(const WorldState& w, std::string_view region) noexcept {
  const auto& map = w.forces().map();
  return map && map->grid ? map->grid->port(map->index(region)) : nullptr;
}

bool has_port(const WorldState& w, std::string_view country) noexcept {
  return std::any_of(w.regions().begin(), w.regions().end(), [&](const RegionState& r) {
    return r.country == country && region_port(w, r.id) != nullptr;
  });
}

std::string home_port(const WorldState& w, std::string_view country) {
  const auto* c = w.find_country(country);
  const RegionState* best = nullptr;
  for (const auto& r : w.regions()) {
    if (r.country != country || r.rebelling || !region_port(w, r.id)) continue;
    if (c && r.id == c->capital_region) return r.id;
    if (!best || r.population > best->population) best = &r;
  }
  return best ? best->id : std::string{};
}

ForcesError ship_block(const WorldState& w, std::string_view country, std::string_view region,
                       ShipClass ship) {
  if (auto e = detail::check_own_region(w, country, region); e != ForcesError::None) return e;
  if (!region_port(w, region)) return ForcesError::NoPort;
  const auto& spec = ship_spec(ship);
  if (spec.modern && modern_capacity(w, country) <= 0) return ForcesError::NoShipyard;
  int ships = 0;
  for (const auto& f : w.forces().fleets()) {
    if (f.owner == country) ships += ship_count(f);
  }
  if (ships >= NP::k_max_ships) return ForcesError::TooManyShips;
  const auto* c = w.find_country(country);
  return c->treasury < spec.cost_musd * money_per_musd(w, country) ? ForcesError::NotEnoughMoney
                                                                   : ForcesError::None;
}

PurchaseResult build_ship(WorldState& w, std::string_view country, std::string_view region,
                          ShipClass ship) {
  PurchaseResult out;
  out.error = ship_block(w, country, region, ship);
  if (out.error != ForcesError::None && out.error != ForcesError::NotEnoughMoney) return out;
  const auto& spec = ship_spec(ship);
  out.cost_money = spec.cost_musd * money_per_musd(w, country);
  if (out.error != ForcesError::None) return out;
  w.find_country(country)->treasury -= out.cost_money;
  auto& f = w.forces();
  Fleet v;
  v.id = f.next_fleet_id();
  f.set_next_fleet_id(v.id + 1);
  v.owner = std::string(country);
  v.port = std::string(region);
  v.ships[static_cast<std::size_t>(ship)] = 1;
  v.build_days = static_cast<std::uint32_t>(std::max(1, spec.build_days));
  f.fleets().push_back(std::move(v));
  return out;
}

// ---------------------------------------------------------------- orders

void leave_fleet(WorldState&, Company& c) {
  if (c.aboard()) return;
  c.fleet = 0;
  c.sea_target.clear();
}

ForcesError order_fleet(WorldState& w, std::uint32_t id, std::string_view region) {
  auto* f = w.forces().find_fleet(id);
  if (!f || f->building()) return ForcesError::UnknownFleet;
  const auto* r = find_region(w, region);
  if (!r) return ForcesError::UnknownRegion;
  if (!region_port(w, region)) return ForcesError::NoPort;
  if (!may_enter(w, f->owner, r->country)) return ForcesError::NoPath;
  if (!sail_to(w, *f, region)) return ForcesError::NoSeaRoute;
  f->pickup.clear();
  f->landing.clear();
  f->on_station = true;
  for (auto& c : w.forces().companies()) {
    if (c.fleet != id) continue;
    if (c.region.empty()) {
      c.sea_target = std::string(region);
      f->landing = std::string(region);
    } else {
      leave_fleet(w, c);
      c.path.clear();
      c.progress_km = 0.0;
      c.order = CompanyOrder::Hold;
    }
  }
  return ForcesError::None;
}

ForcesError order_fleet_home(WorldState& w, std::uint32_t id) {
  auto* f = w.forces().find_fleet(id);
  if (!f || f->building()) return ForcesError::UnknownFleet;
  const std::string from = f->port;
  if (!f->at_sea()) {
    const auto* r = find_region(w, from);
    if (r && r->country == f->owner) return ForcesError::None;
  }
  Fleet probe = *f;
  if (!send_home(w, probe)) return ForcesError::NoSeaRoute;
  return order_fleet(w, id, probe.to.empty() ? probe.port : probe.to);
}

ForcesError split_fleet(WorldState& w, std::uint32_t id, std::uint32_t* out) {
  auto& forces = w.forces();
  auto* f = forces.find_fleet(id);
  if (!f || f->building()) return ForcesError::UnknownFleet;
  if (!idle(*f) || fleet_load(w, id) > 0) return ForcesError::FleetBusy;
  if (ship_count(*f) < 2) return ForcesError::NothingToSplit;
  const double hull = fleet_hull(*f);
  const double damage = f->damage;
  Fleet part;
  part.owner = f->owner;
  part.port = f->port;
  part.on_station = f->on_station;
  part.battle_after = f->battle_after;
  bool warships = false;
  bool carriers = false;
  for (std::size_t k = 0; k < k_ship_class_count; ++k) {
    if (f->ships[k] == 0) continue;
    (ship_specs()[k].room > 0 ? carriers : warships) = true;
  }
  int half = ship_count(*f) / 2;
  for (std::size_t k = k_ship_class_count; k-- > 0;) {
    const int take = warships && carriers ? (ship_specs()[k].room > 0 ? 0 : f->ships[k])
                                          : std::min<int>(half, f->ships[k]);
    half -= take;
    part.ships[k] = static_cast<std::uint16_t>(take);
    f->ships[k] = static_cast<std::uint16_t>(f->ships[k] - take);
  }
  part.damage = hull > 0.0 ? damage * fleet_hull(part) / hull : 0.0;
  f->damage = std::max(0.0, damage - part.damage);
  part.id = forces.next_fleet_id();
  forces.set_next_fleet_id(part.id + 1);
  part.name = detail::ordinal(++forces.name_counters()[part.owner + ":fleet"]) + " Fleet";
  if (out) *out = part.id;
  forces.fleets().push_back(std::move(part));
  return ForcesError::None;
}

ForcesError join_fleets(WorldState& w, std::uint32_t id) {
  auto& fleets = w.forces().fleets();
  auto* f = w.forces().find_fleet(id);
  if (!f || f->building()) return ForcesError::UnknownFleet;
  if (!idle(*f)) return ForcesError::FleetBusy;
  bool any = false;
  for (auto& other : fleets) {
    if (other.id == id || other.owner != f->owner || other.port != f->port || !idle(other) ||
        fleet_load(w, other.id) > 0) {
      continue;
    }
    for (std::size_t k = 0; k < k_ship_class_count; ++k) {
      f->ships[k] = static_cast<std::uint16_t>(f->ships[k] + other.ships[k]);
    }
    f->damage += other.damage;
    f->battle_after = std::max(f->battle_after, other.battle_after);
    other.ships = {};
    any = true;
  }
  std::erase_if(fleets, [](const Fleet& v) { return ship_count(v) == 0; });
  return any ? ForcesError::None : ForcesError::FleetBusy;
}

ForcesError sea_move_block(const WorldState& w, const Company& c, std::string_view target) {
  if (c.engagement != 0) return ForcesError::InCombat;
  if (c.training_days > 0) return ForcesError::Training;
  if (c.aboard()) {
    const auto* r = find_region(w, target);
    return r && may_enter(w, c.owner, r->country) ? ForcesError::None : ForcesError::NoPath;
  }
  return plan_voyage(w, c, target).error;
}

ForcesError order_sea_move(WorldState& w, std::uint32_t id, std::string_view target) {
  auto& forces = w.forces();
  auto* c = forces.find_company(id);
  if (!c) return ForcesError::UnknownCompany;
  if (c->engagement != 0) return ForcesError::InCombat;
  if (c->training_days > 0) return ForcesError::Training;
  if (!forces.map() || !forces.map()->grid) return ForcesError::NoPath;
  if (c->aboard()) {
    // The whole fleet changes course.
    auto* f = forces.find_fleet(c->fleet);
    const auto to = forces.map()->index(target);
    const auto idx = index_regions(w);
    const auto it = idx.find(target);
    SeaSpot at;
    if (!f || to == k_no_region || it == idx.end() || !fleet_position(w, *f, at) ||
        !may_enter(w, c->owner, it->second->country)) {
      return ForcesError::NoPath;
    }
    const auto landing = landing_for(w, idx, c->owner, to, at);
    if (landing.empty()) return ForcesError::NoPath;
    if (!sail_to(w, *f, landing)) return ForcesError::NoSeaRoute;
    f->landing = landing;
    f->pickup.clear();
    for (auto& other : forces.companies()) {
      if (other.fleet != f->id) continue;
      if (other.region.empty()) {
        other.sea_target = std::string(target);
      } else {
        leave_fleet(w, other);
      }
    }
    return ForcesError::None;
  }
  const Voyage v = plan_voyage(w, *c, target);
  if (v.error != ForcesError::None) return v.error;
  std::vector<std::string> path;
  if (v.pickup != c->region) {
    path = find_path(w, c->owner, c->region, v.pickup);
    if (path.empty()) return ForcesError::NoPath;
  }
  auto* f = forces.find_fleet(v.fleet);
  if (!v.joins) {
    // Only when the whole way is open.
    const auto shut = shut_straits(w, f->owner);
    if (!forces.map()->grid->route(*region_port(w, v.pickup), *region_port(w, v.landing), shut).found()) {
      return ForcesError::NoSeaRoute;
    }
    if (!sail_to(w, *f, v.pickup)) return ForcesError::NoSeaRoute;
    f->pickup = v.pickup;
    f->landing = v.landing;
    f->on_station = false;
  }
  c->fleet = v.fleet;
  c->sea_target = std::string(target);
  c->path = std::move(path);
  c->progress_km = 0.0;
  c->order = CompanyOrder::Move;
  return ForcesError::None;
}

bool evacuate_by_sea(WorldState& w, Company& c) {
  if (c.region.empty() || c.troops <= 0) return false;
  for (auto& f : w.forces().fleets()) {
    if (f.owner != c.owner || !idle(f) || f.port != c.region ||
        fleet_room(f) - fleet_load(w, f.id) < company_load(c)) {
      continue;
    }
    put_aboard(c, f);
    c.sea_target.clear();
    c.order = CompanyOrder::Retreat;
    return true;
  }
  return false;
}

double voyage_eta_days(const WorldState& w, const Company& c) {
  const auto* f = w.forces().find_fleet(c.fleet);
  if (!f) return 0.0;
  const double speed = std::max(1.0, fleet_speed_km_day(*f));
  if (c.aboard()) return fleet_eta_days(*f);
  Company march = c;
  march.fleet = 0;
  SeaSpot at;
  const auto* pickup = region_port(w, f->pickup);
  const auto* landing = region_port(w, f->landing);
  if (!pickup || !landing || !fleet_position(w, *f, at)) return company_eta_days(w, march);
  const double meet = std::max(company_eta_days(w, march),
                               f->at_sea() ? fleet_eta_days(*f) : km_between(at, *pickup) / speed);
  // Ships rarely sail straight there.
  return meet + 1.0 + 1.2 * km_between(*pickup, *landing) / speed;
}

// ---------------------------------------------------------------- supply

SeaSupply sea_supply(const WorldState& w, std::string_view country) {
  SeaSupply out;
  std::vector<std::string> screened;
  for (const auto& f : w.forces().fleets()) {
    if (f.building()) continue;
    if (f.owner == country) {
      const bool carriers = fleet_room(f) > 0;
      out.carriers = out.carriers || carriers;
      if (!f.at_sea() && carriers) out.lying.push_back(f.port);
      if (!f.at_sea() && warship_power(f) > 0.0) screened.push_back(f.port);
    } else if (!f.at_sea() && warship_power(f) > 0.0 && w.at_war(country, f.owner)) {
      // In a port of its own it blockades nobody.
      const auto* r = find_region(w, f.port);
      if (r && r->country == country) out.blockaded.push_back(f.port);
    }
  }
  std::erase_if(out.blockaded, [&](const std::string& r) {
    return std::find(screened.begin(), screened.end(), r) != screened.end();
  });
  return out;
}

// ---------------------------------------------------------------- start

void seed_starting_fleets(WorldState& w) {
  auto& f = w.forces();
  if (f.fleets_seeded() || !f.map() || !f.map()->grid) return;
  f.set_fleets_seeded(true);
  std::unordered_map<std::string_view, double> gdp;
  for (const auto& r : w.regions()) gdp[r.country] += std::max(0.0, r.gdp);
  for (const auto& c : w.countries()) {
    const auto port = home_port(w, c.id);
    if (port.empty()) continue;
    const double mpop = population_of(w, c.id) / 1.0e6;
    const double size = c.inertia.seeded ? c.inertia.mass : 0.0;
    Fleet v;
    const auto add = [&](ShipClass s, int n) {
      v.ships[static_cast<std::size_t>(s)] =
          static_cast<std::uint16_t>(v.ships[static_cast<std::size_t>(s)] + n);
    };
    // Enough to carry its first company, and more for the big ones.
    if (mpop < 0.3) {
      add(ShipClass::TransportBoat, 1);
    } else if (mpop < 20.0) {
      add(ShipClass::LandingCraft, 1);
      add(ShipClass::PatrolBoat, 1);
    } else {
      add(ShipClass::LandingCraft, 2);
      add(ShipClass::PatrolBoat, 2);
    }
    if (size >= 0.35) add(ShipClass::Frigate, 1);
    if (size >= 0.55) {
      add(ShipClass::LandingShip, 1);
      add(ShipClass::Frigate, 1);
      v.ships[static_cast<std::size_t>(ShipClass::LandingCraft)] = 0;  // too slow to go with it
    }
    if (size >= 0.75) {
      add(ShipClass::AssaultShip, 1);
      add(ShipClass::Destroyer, 2);
    }
    v.id = f.next_fleet_id();
    f.set_next_fleet_id(v.id + 1);
    v.owner = c.id;
    v.port = port;
    v.name = detail::ordinal(++f.name_counters()[c.id + ":fleet"]) + " Fleet";
    f.fleets().push_back(std::move(v));
  }
}

// ---------------------------------------------------------------- day

void apply_naval_day(WorldState& w) {
  auto& forces = w.forces();
  auto& fleets = forces.fleets();
  if (fleets.empty()) {
    for (auto& c : forces.companies()) {
      if (c.fleet != 0 && !c.aboard()) leave_fleet(w, c);
    }
    return;
  }
  const auto idx = index_regions(w);
  // A country without land has no navy.
  std::unordered_map<std::string_view, bool> landed;
  for (const auto& r : w.regions()) landed[r.country] = true;
  for (auto& f : fleets) {
    if (!landed.contains(f.owner)) f.ships = {};
  }
  work_on_slips(w, idx);
  for (auto& f : fleets) {
    if (f.building() || ship_count(f) == 0) continue;
    int ashore = 0;
    int aboard = 0;
    for (auto& c : forces.companies()) {
      if (c.fleet != f.id) continue;
      if (c.region.empty()) {
        ++aboard;
        continue;
      }
      const auto& bound = c.path.empty() ? c.region : c.path.back();
      if (f.pickup.empty() || bound != f.pickup) {
        leave_fleet(w, c);  // its way to the port was cut, or the trip is off
        if (c.path.empty()) c.order = CompanyOrder::Hold;
      } else {
        ++ashore;
      }
    }
    if (f.at_sea()) {
      f.sailed_km += fleet_speed_km_day(f);
      if (f.sailed_km < course_length_km(f.course)) continue;
      f.port = std::exchange(f.to, {});
      f.course.clear();
      f.sailed_km = 0.0;
    }
    lie_in_port(w, f, idx, ashore, aboard);
  }
  meet_at_sea(w, idx);
  // Whoever went down with a fleet, or waits for one that is gone.
  std::erase_if(fleets, [](const Fleet& f) { return ship_count(f) == 0; });
  for (auto& c : forces.companies()) {
    if (c.fleet == 0 || forces.find_fleet(c.fleet)) continue;
    if (c.region.empty()) {
      c.troops = 0;
      c.wounded = 0;
    } else {
      leave_fleet(w, c);
    }
  }
}

// ---------------------------------------------------------------- AI

void ai_naval_turn(WorldState& w, std::string_view country) {
  auto& forces = w.forces();
  const auto& map = forces.map();
  const auto* c = w.find_country(country);
  if (!map || !map->grid || !c) return;
  const auto yard = home_port(w, country);
  if (yard.empty()) return;
  const SeaSpot home = *region_port(w, yard);
  const std::string id(country);

  // The weakest enemy shore, near ones first.
  std::unordered_map<std::string_view, bool> enemy;
  std::unordered_map<std::string_view, int> defenders;
  for (const auto& co : forces.companies()) {
    if (!co.region.empty()) defenders[co.region] += co.owner == country ? 0 : co.troops;
  }
  std::string target;
  int men = 0;
  double best = k_far;
  for (const auto& r : w.regions()) {
    const auto [it, fresh] = enemy.try_emplace(r.country, false);
    if (fresh) it->second = w.at_war(country, r.country);
    if (!it->second) continue;
    const auto* port = region_port(w, r.id);
    if (!port) continue;
    const auto d = defenders.find(r.id);
    const int there = detail::garrison_troops(w, r) + (d == defenders.end() ? 0 : d->second);
    const double score = there + km_between(home, *port) / 25.0;
    if (score < best) {
      best = score;
      target = r.id;
      men = there;
    }
  }
  if (target.empty()) return;

  // Its idle companies but one at the capital, if they outnumber them.
  std::vector<std::uint32_t> going;
  int room = 0;
  for (const auto& f : forces.fleets()) {
    if (f.owner == country && !f.building() && idle(f)) room = std::max(room, fleet_room(f));
  }
  bool kept_one = false;
  int left = room;
  int troops = 0;
  int wanted = 0;
  for (const auto& co : forces.companies()) {
    if (co.owner != country || co.engagement != 0 || co.training_days > 0 || !co.path.empty() ||
        co.fleet != 0 || co.region.empty()) {
      continue;
    }
    if (!kept_one && co.region == c->capital_region) {
      kept_one = true;
      continue;
    }
    const int load = company_load(co);
    wanted += load;
    if (load > left) continue;
    left -= load;
    troops += co.troops;
    going.push_back(co.id);
  }
  if (!going.empty() && troops > men) {
    for (const auto company : going) (void)order_sea_move(w, company, target);
    return;
  }

  // Not enough ships for that: the best it can well afford.
  const bool building = std::any_of(forces.fleets().begin(), forces.fleets().end(), [&](const Fleet& f) {
    return f.owner == country && f.building();
  });
  if (building || wanted <= room) return;
  const double per_musd = money_per_musd(w, country);
  for (const auto ship : {ShipClass::AssaultShip, ShipClass::LandingShip, ShipClass::LandingCraft,
                          ShipClass::TransportBoat}) {
    if (c->treasury < ship_spec(ship).cost_musd * per_musd * NP::k_ai_reserve) continue;
    if (build_ship(w, id, yard, ship).error == ForcesError::None) return;
  }
}

} // namespace gsg
