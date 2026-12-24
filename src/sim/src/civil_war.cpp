// Uprisings: causes, places, rebel attacks (see civil_war.hpp, D-056).
#include "gsg/sim/civil_war.hpp"

#include "gsg/sim/forces.hpp"
#include "gsg/sim/world_state.hpp"
#include "world_state_detail.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace gsg {
using namespace detail;

namespace {

/// Causes people hold against their government. Noise, recovery and offsets
/// are bookkeeping, and a government change only ever calms.
[[nodiscard]] bool is_grievance(UnrestCause cause) noexcept {
  switch (cause) {
  case UnrestCause::Noise:
  case UnrestCause::Recovery:
  case UnrestCause::LongStanding:
  case UnrestCause::GovernmentChange:
  case UnrestCause::Count:
    return false;
  default:
    return true;
  }
}

/// Pressure below this is a rounding trace, not a cause.
constexpr double k_trace = 1e-6;

void push_event(ForcesState& f, UprisingEvent e) {
  auto& events = f.uprising_events();
  events.push_back(std::move(e));
  if (events.size() > k_uprising_event_keep) {
    events.erase(events.begin());
  }
}

[[nodiscard]] std::uint8_t main_cause(const RegionState& region) {
  const auto g = main_grievance(region);
  return static_cast<std::uint8_t>(g ? g->cause : UnrestCause::Count);
}

void update_ledger(RegionState& region) noexcept {
  if (region.unrest < CivilWarParams::k_ledger_clear && !region.rebelling) {
    region.grievances = UnrestCauses{};
    return;
  }
  if (region.unrest < CivilWarParams::k_ledger_from && !region.rebelling) {
    return;
  }
  for (std::size_t i = 0; i < k_unrest_cause_count; ++i) {
    const double added = region.unrest_causes[i];
    if (added > k_trace && is_grievance(static_cast<UnrestCause>(i))) {
      region.grievances[i] += added;
    }
  }
}

/// Same on every platform (std::hash is not).
[[nodiscard]] double temper(std::string_view id) noexcept {
  std::uint64_t h = 1469598103934665603ULL;
  for (const char c : id) {
    h ^= static_cast<unsigned char>(c);
    h *= 1099511628211ULL;
  }
  h ^= h >> 33;
  h *= 0xff51afd7ed558ccdULL;
  h ^= h >> 33;
  return 2.0 * (static_cast<double>(h >> 11) * (1.0 / 9007199254740992.0)) - 1.0;
}

/// National policy pushes every region alike. Take the day's net pressure and
/// let each region feel it by its own situation.
void apply_hardship(RegionState& region, const NationalAverage& nation) noexcept {
  if (region.unrest < CivilWarParams::k_hardship_from ||
      region.unrest < region.baseline_unrest + CivilWarParams::k_hardship_over_normal) {
    return;
  }
  // Conditions the region has always had are already offset as LongStanding.
  double added = 0.0;
  for (std::size_t i = 0; i < k_unrest_cause_count; ++i) {
    const auto cause = static_cast<UnrestCause>(i);
    if (is_grievance(cause) && cause != UnrestCause::Spread) {
      added += std::max(0.0, region.unrest_causes[i]);
    }
  }
  const double net =
      added + region.unrest_causes[static_cast<std::size_t>(UnrestCause::LongStanding)];
  if (net <= k_trace) return;
  const double target = clamp01(region.unrest + net * (region_hardship(region, nation) - 1.0));
  const double change = target - region.unrest;
  region.unrest = target;
  // Each cause carries its part, so the causes still sum to the day's change.
  for (std::size_t i = 0; i < k_unrest_cause_count; ++i) {
    const auto cause = static_cast<UnrestCause>(i);
    if (is_grievance(cause) && cause != UnrestCause::Spread && region.unrest_causes[i] > 0.0) {
      region.unrest_causes[i] += change * region.unrest_causes[i] / added;
    }
  }
}

[[nodiscard]] bool owner_company_in(const ForcesState& f, const RegionState& region) noexcept {
  return std::any_of(f.companies().begin(), f.companies().end(), [&](const Company& c) {
    return c.region == region.id && c.owner == region.country && c.troops > 0;
  });
}

} // namespace

std::size_t Uprising::rebel_places() const noexcept {
  return static_cast<std::size_t>(
      std::count_if(places.begin(), places.end(), [](const UprisingPlace& p) { return p.rebels; }));
}

std::vector<GrievanceShare> region_grievances(const RegionState& region) {
  std::vector<GrievanceShare> out;
  double total = 0.0;
  for (std::size_t i = 0; i < k_unrest_cause_count; ++i) {
    const double v = region.grievances[i];
    if (v > 0.0) {
      total += v;
      out.push_back({static_cast<UnrestCause>(i), v, region.unrest_causes[i] > k_trace});
    }
  }
  for (auto& g : out) {
    g.share01 /= total;
  }
  std::stable_sort(out.begin(), out.end(), [](const GrievanceShare& a, const GrievanceShare& b) {
    return a.share01 > b.share01;
  });
  return out;
}

std::optional<GrievanceShare> main_grievance(const RegionState& region) {
  const auto all = region_grievances(region);
  if (all.empty()) return std::nullopt;
  return all.front().cause == UnrestCause::Spread && all.size() > 1 ? all[1] : all.front();
}

double region_hardship(const RegionState& region, const NationalAverage& nation) noexcept {
  double h = 1.0;
  if (nation.gdp > 0.0) {
    h += CivilWarParams::k_hardship_poverty * std::clamp(1.0 - region.gdp / nation.gdp, -1.0, 1.0);
  }
  h += CivilWarParams::k_hardship_jobless * (region.unemployment - nation.unemployment);
  h += CivilWarParams::k_hardship_damage * region.war_damage;
  h += CivilWarParams::k_hardship_temper * temper(region.id);
  return std::clamp(h, CivilWarParams::k_hardship_min, CivilWarParams::k_hardship_max);
}

std::string_view grievance_words(UnrestCause cause) noexcept {
  switch (cause) {
  case UnrestCause::Tax: return "high taxes";
  case UnrestCause::PublicSpending: return "spending cuts";
  case UnrestCause::StabilitySpending: return "neglect";
  case UnrestCause::Policing: return "policing";
  case UnrestCause::Military: return "a weak army";
  case UnrestCause::FiscalStress: return "the debt crisis";
  case UnrestCause::Unemployment: return "unemployment";
  case UnrestCause::Education: return "failing schools";
  case UnrestCause::Healthcare: return "failing healthcare";
  case UnrestCause::Corruption: return "corruption";
  case UnrestCause::Approval: return "an unpopular government";
  case UnrestCause::Inflation: return "rising prices";
  case UnrestCause::Crime: return "crime";
  case UnrestCause::FoodShortage: return "food shortages";
  case UnrestCause::Spread: return "revolt in other regions";
  case UnrestCause::LawChange: return "new laws";
  default: return "long-held anger";
  }
}

const Uprising* find_uprising(const ForcesState& forces, std::string_view region) noexcept {
  for (const auto& u : forces.uprisings()) {
    if (u.region == region) return &u;
  }
  return nullptr;
}

Uprising* find_uprising(ForcesState& forces, std::string_view region) noexcept {
  return const_cast<Uprising*>(find_uprising(std::as_const(forces), region));
}

int rebel_troops(const ForcesState& forces, const RegionState& region) noexcept {
  if (!region.rebelling) {
    return 0;
  }
  // Locals fight on when no soldier changed sides, or the last one fell: a
  // country whose army is spent still faces its people.
  const auto* u = find_uprising(forces, region.id);
  if (u == nullptr && !(region.rebel_strength > 0.0)) {
    return 0;
  }
  // The garrison scale from the rebels' own strength (2 points = one full
  // garrison), at a militia's middling readiness.
  const double scale =
      region.rebel_strength > 0.0 ? std::clamp(region.rebel_strength / 2.0, 0.25, 2.0) : 0.0;
  const double soldiers = ForcesParams::k_garrison_troops * 0.65 * scale;
  // And the locals who joined them.
  const double size = std::clamp(
      std::sqrt(clamp_low_zero(region.population) / CivilWarParams::k_fighters_population), 0.4, 1.5);
  const double per_region = unrest_stage(region) == UnrestStage::CivilWar
                                ? CivilWarParams::k_organised_fighters
                                : CivilWarParams::k_local_fighters;
  const double locals = clamp_low_zero(
      per_region * clamp01(region.unrest) * size - (u ? u->fallen : 0.0));
  return static_cast<int>(std::lround(soldiers + locals));
}

int rebel_vehicles(const RegionState& region) noexcept {
  if (!region.rebelling) {
    return 0;
  }
  const double trucks = unrest_stage(region) == UnrestStage::CivilWar ? CivilWarParams::k_organised_trucks : 0.0;
  return static_cast<int>(
      std::min(trucks + region.rebel_strength * CivilWarParams::k_vehicles_per_strength,
               static_cast<double>(CivilWarParams::k_max_vehicles)));
}

double rebel_quality(const RegionState& region) noexcept {
  return unrest_stage(region) == UnrestStage::CivilWar ? CivilWarParams::k_organised_quality
                                                       : CivilWarParams::k_militia_quality;
}

std::vector<UprisingPlace> uprising_places(const RegionGeo& geo, std::string_view region_name) {
  std::vector<UprisingPlace> out;
  for (const auto& t : geo.towns) {
    if (out.size() == CivilWarParams::k_max_places) break;
    out.push_back({t.name, t.lat, t.lon, false});
  }
  struct District {
    const char* name;
    double north_km;
    double east_km;
  };
  static constexpr std::array<District, 3> k_districts{{
      {"rail yards", -3.0, 3.5},
      {"old quarter", 2.5, 2.0},
      {"market district", 1.5, -3.5},
  }};
  const std::string main = out.empty() ? std::string(region_name) : out.front().name;
  const double lat = out.empty() ? geo.lat : out.front().lat;
  const double lon = out.empty() ? geo.lon : out.front().lon;
  if (out.empty()) {
    out.push_back({main + " centre", lat, lon, false});
  }
  constexpr double k_km_per_degree = 111.2;
  const double east = std::max(0.2, std::cos(lat * 0.017453292519943295));
  for (std::size_t i = 0; out.size() < CivilWarParams::k_min_places; ++i) {
    const auto& d = k_districts[i];
    out.push_back({main + " " + d.name, lat + d.north_km / k_km_per_degree,
                   lon + d.east_km / (k_km_per_degree * east), false});
  }
  return out;
}

bool rebels_hold_region(const ForcesState& forces, std::string_view region) noexcept {
  const auto* u = find_uprising(forces, region);
  return u == nullptr || u->rebel_places() == u->places.size();
}

RebelContactPlan plan_rebel_contact(const WorldState& world, const RegionState& region,
                                    const Company& company) {
  const auto& f = world.forces();
  const auto* u = find_uprising(f, region.id);
  if (u == nullptr) {
    return {RebelContact::OwnerAttacks, {}};
  }
  if (f.day() < u->regroup_until) {
    return {};
  }
  // The rebels strike first when their attack is due, or whenever they
  // outnumber the companies there, at the most valuable place the government
  // holds.
  int men = 0;
  for (const auto& c : f.companies()) {
    if (c.region == region.id && c.owner == company.owner) men += c.troops;
  }
  const bool due = unrest_stage(region) == UnrestStage::CivilWar && f.day() >= u->next_attack;
  if (due || rebel_troops(f, region) > men) {
    for (const auto& p : u->places) {
      if (!p.rebels) return {RebelContact::RebelsAttack, p.name};
    }
  }
  // A company the player told to defend holds what the government has. AI
  // garrisons always press on: nothing else would ever send them in.
  if (company.order == CompanyOrder::Defend && company.owner == world.player_country() &&
      u->rebel_places() < u->places.size()) {
    return {};
  }
  // Outlying places first, the main town last.
  for (auto it = u->places.rbegin(); it != u->places.rend(); ++it) {
    if (it->rebels) return {RebelContact::OwnerAttacks, it->name};
  }
  return {};
}

void settle_place(WorldState& world, std::string_view region, std::string_view place,
                  bool government_won) {
  auto& f = world.forces();
  auto* u = find_uprising(f, region);
  if (u == nullptr) return;
  for (auto& p : u->places) {
    if (p.name != place || p.rebels == !government_won) continue;
    p.rebels = !government_won;
    push_event(f, {f.day(),
                   government_won ? UprisingEventKind::PlaceTaken : UprisingEventKind::PlaceLost,
                   u->country, u->region, p.name, static_cast<std::uint8_t>(UnrestCause::Count)});
    return;
  }
}

void begin_regroup(ForcesState& forces, std::string_view region, int rebel_casualties) noexcept {
  if (auto* u = find_uprising(forces, region)) {
    u->fallen += static_cast<double>(std::max(0, rebel_casualties));
    u->regroup_until = forces.day() + CivilWarParams::k_regroup_days;
    u->next_attack = std::max(u->next_attack, forces.day() + CivilWarParams::k_attack_period_days);
  }
}

void note_secession(WorldState& world, std::string_view region, std::string_view from) {
  auto& f = world.forces();
  auto& us = f.uprisings();
  const auto it = std::find_if(us.begin(), us.end(),
                               [&](const Uprising& u) { return u.region == region; });
  if (it == us.end()) return;
  push_event(f, {f.day(), UprisingEventKind::Seceded, std::string(from), std::string(region), {},
                 static_cast<std::uint8_t>(UnrestCause::Count)});
  us.erase(it);
}

void note_overthrow(WorldState& world, std::string_view country) {
  auto& f = world.forces();
  auto& us = f.uprisings();
  const auto theirs = [&](const Uprising& u) { return u.country == country; };
  const auto it = std::find_if(us.begin(), us.end(), theirs);
  if (it == us.end()) return;
  push_event(f, {f.day(), UprisingEventKind::Overthrown, std::string(country), it->region, {},
                 static_cast<std::uint8_t>(UnrestCause::Count)});
  us.erase(std::remove_if(us.begin(), us.end(), theirs), us.end());
}

void apply_civil_war_day(WorldState& world) {
  auto& f = world.forces();
  auto& uprisings = f.uprisings();
  const auto day = f.day();
  const auto& map = f.map();

  std::unordered_set<std::string_view> known;
  for (const auto& u : uprisings) known.insert(u.region);
  struct Sums {
    double people{0.0};
    double gdp{0.0};
    double jobless{0.0};
  };
  std::unordered_map<std::string_view, Sums> sums;
  for (const auto& r : world.regions()) {
    const double people = clamp_low_zero(r.population);
    auto& s = sums[r.country];
    s.people += people;
    s.gdp += people * r.gdp;
    s.jobless += people * r.unemployment;
  }
  std::vector<Uprising> opened;
  for (auto& region : world.regions()) {
    if (const auto& s = sums[region.country]; map && s.people > 0.0) {
      apply_hardship(region, {s.gdp / s.people, s.jobless / s.people});
    }
    update_ledger(region);
    if (!region.rebelling || known.count(region.id) != 0 || !map) continue;
    const auto* geo = map->find(region.id);
    if (geo == nullptr) continue;
    Uprising u;
    u.region = region.id;
    u.country = region.country;
    u.day_started = day;
    u.first_strength = region.rebel_strength;
    u.places = uprising_places(*geo, region.name);
    // The government keeps the main town; the rebels take the outer half.
    const std::size_t held = (u.places.size() + 1) / 2;
    for (std::size_t i = u.places.size() - held; i < u.places.size(); ++i) {
      u.places[i].rebels = true;
    }
    opened.push_back(std::move(u));
    push_event(f, {day, UprisingEventKind::Rose, region.country, region.id, {}, main_cause(region)});
  }
  for (auto& u : opened) uprisings.push_back(std::move(u));
  if (uprisings.empty()) return;

  std::vector<Uprising> kept;
  kept.reserve(uprisings.size());
  for (auto& u : uprisings) {
    auto& regions = world.regions();
    const auto it = std::find_if(regions.begin(), regions.end(),
                                 [&](const RegionState& r) { return r.id == u.region; });
    // Captured by another country, or gone with a change of government.
    if (it == regions.end() || it->country != u.country) continue;
    RegionState& region = *it;
    if (!region.rebelling) {
      push_event(f, {day, UprisingEventKind::Faded, u.country, u.region, {},
                     static_cast<std::uint8_t>(UnrestCause::Count)});
      continue;
    }
    // Nobody left to fight: a company there simply walks back in.
    if (rebel_troops(f, region) == 0 && owner_company_in(f, region)) {
      for (const auto& p : u.places) {
        if (!p.rebels) continue;
        push_event(f, {day, UprisingEventKind::PlaceTaken, u.country, u.region, p.name,
                       static_cast<std::uint8_t>(UnrestCause::Count)});
      }
      for (auto& p : u.places) p.rebels = false;
    }
    if (u.rebel_places() == 0) {
      // Nowhere left to stand: the force scatters and people go home. The
      // causes stay on the books, so ignoring them brings the next one.
      region.unrest = std::min(region.unrest, CivilWarParams::k_retaken_unrest);
      region.rebelling = false;
      region.rebelling_days = 0;
      region.high_unrest_days = 0;
      region.rebel_strength = 0.0;
      push_event(f, {day, UprisingEventKind::PutDown, u.country, u.region, {},
                     static_cast<std::uint8_t>(UnrestCause::Count)});
      continue;
    }

    // Support: while the main cause still hurts, people keep joining. Once it
    // stops, the uprising loses its reason.
    region.unrest = std::min(region.unrest, CivilWarParams::k_unrest_ceiling);
    if (const auto cause = main_grievance(region); cause && !cause->still_growing) {
      const double before = region.unrest;
      region.unrest = clamp01(region.unrest - CivilWarParams::k_cause_met_relief);
      note_unrest(region, UnrestCause::Recovery, before);
    } else {
      const double anger = clamp01((region.unrest - EconomyParams::k_rebellion_end_unrest) /
                                   (1.0 - EconomyParams::k_rebellion_end_unrest));
      u.fallen = clamp_low_zero(u.fallen - CivilWarParams::k_rally_per_day * anger);
      const double cap = u.first_strength * CivilWarParams::k_strength_cap;
      if (region.rebel_strength < cap) {
        region.rebel_strength =
            std::min(cap, region.rebel_strength +
                              u.first_strength * CivilWarParams::k_recruits_per_day * anger);
      }
    }

    // Civil war: the rebels walk into a place nobody defends. Attacks on a
    // company are battles, started where companies meet (forces.cpp).
    if (unrest_stage(region) == UnrestStage::CivilWar && day >= u.next_attack &&
        rebel_troops(f, region) > 0 && !owner_company_in(f, region)) {
      // Outlying places fall first, the main town last.
      for (auto p = u.places.rbegin(); p != u.places.rend(); ++p) {
        if (p->rebels) continue;
        p->rebels = true;
        push_event(f, {day, UprisingEventKind::PlaceLost, u.country, u.region, p->name,
                       static_cast<std::uint8_t>(UnrestCause::Count)});
        break;
      }
      u.next_attack = day + CivilWarParams::k_attack_period_days;
    }
    kept.push_back(std::move(u));
  }
  uprisings = std::move(kept);
}

} // namespace gsg
