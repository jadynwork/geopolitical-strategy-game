#include "gsg/sim/forces.hpp"

#include "forces_detail.hpp"
#include "gsg/sim/company_quality.hpp"
#include "gsg/sim/equipment.hpp"
#include "gsg/sim/fiscal.hpp"
#include "gsg/sim/goods.hpp"
#include "gsg/sim/market.hpp"
#include "gsg/sim/naval.hpp"
#include "gsg/sim/rules.hpp"
#include "gsg/sim/settlement.hpp"
#include "gsg/sim/supply.hpp"
#include "gsg/sim/vehicle_design.hpp"
#include "gsg/sim/war_support.hpp"

#include "gsg/sim/world_state.hpp"
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/crisis.hpp"
#include "gsg/sim/sea.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <queue>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace gsg {

using detail::garrison_troops;
using detail::may_enter;
using detail::mix64;
using detail::ordinal;
using detail::terrain_speed_factor;
using detail::unit_from;

namespace {

constexpr double k_pi = 3.14159265358979323846;
constexpr double k_earth_km = 6371.0;

[[nodiscard]] double clamp01(double v) noexcept { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

[[nodiscard]] std::uint64_t hash_text(std::string_view text) noexcept {
  std::uint64_t h = 1469598103934665603ULL;
  for (const char c : text) {
    h ^= static_cast<unsigned char>(c);
    h *= 1099511628211ULL;
  }
  return h;
}

[[nodiscard]] std::string_view trim(std::string_view s) noexcept {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) {
    s.remove_prefix(1);
  }
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
    s.remove_suffix(1);
  }
  return s;
}

[[nodiscard]] std::vector<std::string_view> split(std::string_view s, char sep) {
  std::vector<std::string_view> out;
  std::size_t start = 0;
  while (true) {
    const auto pos = s.find(sep, start);
    if (pos == std::string_view::npos) {
      out.push_back(s.substr(start));
      return out;
    }
    out.push_back(s.substr(start, pos - start));
    start = pos + 1;
  }
}

[[nodiscard]] double to_double(std::string_view s) {
  const std::string text(trim(s));
  if (text.empty()) {
    return 0.0;
  }
  std::size_t used = 0;
  const double v = std::stod(text, &used);
  if (used != text.size() || !std::isfinite(v)) {
    throw std::runtime_error("region_geo: bad number '" + text + "'");
  }
  return v;
}


[[nodiscard]] std::unordered_map<std::string_view, std::size_t> region_index(const WorldState& w) {
  std::unordered_map<std::string_view, std::size_t> out;
  out.reserve(w.regions().size() * 2);
  for (std::size_t i = 0; i < w.regions().size(); ++i) {
    out.emplace(w.regions()[i].id, i);
  }
  return out;
}

[[nodiscard]] const RegionState* region_by_id(const WorldState& w, std::string_view id) noexcept {
  for (const auto& r : w.regions()) {
    if (r.id == id) {
      return &r;
    }
  }
  return nullptr;
}

[[nodiscard]] double country_population(const WorldState& w, std::string_view country) noexcept {
  double pop = 0.0;
  for (const auto& r : w.regions()) {
    if (r.country == country) {
      pop += r.population > 0.0 ? r.population : 0.0;
    }
  }
  return pop;
}

[[nodiscard]] double money_per_musd_for_pop(double pop) noexcept {
  if (!(pop > 1000.0)) {
    pop = 1000.0;
  }
  return 1.0e6 * 1000.0 / (ForcesParams::k_usd_per_capita_neutral * pop);
}

[[nodiscard]] double country_readiness(const WorldState& w, std::string_view country) noexcept {
  const auto* c = w.find_country(country);
  return c ? clamp01(c->readiness) : 0.5;
}

[[nodiscard]] std::string role_noun(CompanyRole role) {
  switch (role) {
  case CompanyRole::Infantry: return "Infantry Company";
  case CompanyRole::Mechanized: return "Mechanized Company";
  case CompanyRole::Armored: return "Armored Company";
  case CompanyRole::Recon: return "Recon Platoon";
  case CompanyRole::Artillery: return "Artillery Battery";
  case CompanyRole::AntiTank: return "Anti-Tank Company";
  }
  return "Company";
}

[[nodiscard]] std::string auto_name(ForcesState& f, std::string_view country, CompanyRole role) {
  std::string key(country);
  key += ':';
  key += company_role_name(role);
  const std::uint32_t n = ++f.name_counters()[key];
  return ordinal(n) + " " + role_noun(role);
}

[[nodiscard]] int units_total(const UnitCounts& u) noexcept {
  int n = 0;
  for (const auto c : u) {
    n += c;
  }
  return n;
}

ForceSide side_from_company(const WorldState& w, const Company& c) {
  ForceSide s;
  s.company = c.id;
  s.country = c.owner;
  s.name = c.name;
  s.troops = c.troops;
  s.vehicles = c.vehicles;
  // Fix log item 19: short of ammunition, a company fights below strength.
  const double ammo = ForcesParams::k_ammo_floor +
                      (1.0 - ForcesParams::k_ammo_floor) *
                          army_goods_cover(w, c.owner, &RegionState::materials);
  const double str = c.strength01() * ammo;
  s.attack = company_attack(w, c) * str;
  s.defense = company_defense(w, c) * str;
  s.gear_quality = company_gear_quality(w, c);
  s.quality01 = clamp01(country_readiness(w, c.owner) * (0.6 + 0.4 * c.experience) + 0.1);
  s.morale01 = clamp01(c.morale);
  s.experience01 = clamp01(c.experience);
  s.units = c.units;
  s.lead_squad = c.lead_squad;
  return s;
}

void push_report(ForcesState& f, EngagementReport report) {
  auto& reports = f.recent_reports();
  reports.push_back(std::move(report));
  if (reports.size() > ForcesState::k_report_keep) {
    reports.erase(reports.begin(),
                  reports.begin() + static_cast<std::ptrdiff_t>(reports.size() -
                                                                ForcesState::k_report_keep));
  }
}

void apply_losses(Company& c, int killed, int wounded, int vehicles_lost) noexcept {
  killed = std::clamp(killed, 0, std::max(0, c.troops));
  wounded = std::clamp(wounded, 0, std::max(0, c.troops - killed));
  c.troops -= killed + wounded;
  c.wounded += wounded;
  c.vehicles -= vehicles_lost;
  if (c.vehicles < 0) {
    c.vehicles = 0;
  }
}

/// Nearest region (by hops) the company's owner holds, reachable without
/// entering hostile territory: a calm one, or one in revolt when there is no
/// other. Empty when none.
[[nodiscard]] std::string retreat_target(const WorldState& w, const Company& c) {
  const auto& map = w.forces().map();
  if (!map) {
    return {};
  }
  const auto start = map->index(c.region);
  if (start == k_no_region) {
    return {};
  }
  const auto idx = region_index(w);
  std::string in_revolt;
  std::vector<char> seen(map->regions.size(), 0);
  std::queue<std::uint32_t> q;
  q.push(start);
  seen[start] = 1;
  while (!q.empty()) {
    const auto cur = q.front();
    q.pop();
    for (const auto n : map->regions[cur].neighbors) {
      if (seen[n]) {
        continue;
      }
      seen[n] = 1;
      const auto it = idx.find(map->regions[n].id);
      if (it == idx.end()) {
        continue;
      }
      const auto& region = w.regions()[it->second];
      if (region.country == c.owner) {
        if (!region.rebelling) {
          return map->regions[n].id;
        }
        if (in_revolt.empty()) {
          in_revolt = map->regions[n].id;
        }
        q.push(n);
      } else if (w.allied(c.owner, region.country)) {
        q.push(n);
      }
    }
  }
  return in_revolt;
}

/// Where a company beaten by rebels goes. It is at home, so with nowhere calm
/// to go it digs in where it is: falling back into the next revolt, or
/// surrendering over one town, would make no sense.
[[nodiscard]] std::string retreat_from_rebels(const WorldState& w, const Company& c) {
  auto back = retreat_target(w, c);
  const auto* r = region_by_id(w, back);
  return r != nullptr && !r->rebelling ? back : c.region;
}

/// War exhaustion (docs/INERTIA_ARCHITECTURE.md 2.8): only seeded countries
/// carry it.
void add_exhaustion(WorldState& w, const std::string& country, double amount) {
  if (country.empty() || !(amount > 0.0)) return;
  if (auto* c = w.find_country(country)) {
    if (c->inertia.seeded) {
      c->inertia.war_exhaustion = clamp01(c->inertia.war_exhaustion + amount);
    }
  }
}

/// A company at the front: in a region owned by an enemy, or next to one.
bool at_front(const WorldState& w, const std::unordered_map<std::string_view, std::size_t>& idx,
              const Company& c) {
  const auto& map = w.forces().map();
  const auto here = idx.find(c.region);
  if (here == idx.end()) return false;
  const auto& owner = w.regions()[here->second].country;
  if (owner != c.owner && w.at_war(c.owner, owner)) return true;
  if (!map) return false;
  const auto* g = map->find(c.region);
  if (!g) return false;
  for (const auto n : g->neighbors) {
    const auto it = idx.find(map->regions[n].id);
    if (it == idx.end()) continue;
    const auto& other = w.regions()[it->second].country;
    if (!other.empty() && other != c.owner && w.at_war(c.owner, other)) return true;
  }
  return false;
}

/// Exhaustion from a battle's casualties, as a share of the army.
void add_casualty_exhaustion(WorldState& w, const std::string& country, int killed, int wounded) {
  const auto* c = w.find_country(country);
  if (!c) return;
  const double lost =
      (static_cast<double>(killed) + 0.5 * static_cast<double>(wounded)) *
      ForcesParams::k_strength_per_soldier;
  add_exhaustion(w, country,
                 ForcesParams::k_exhaustion_casualties * lost / std::max(1.0, c->army_strength));
}

/// Materials strain: Materials drawn against what the country holds.
void add_materials_exhaustion(WorldState& w, const std::string& country, double used) {
  if (!(used > 0.0) || country.empty()) return;
  double stock = 0.0;
  for (const auto& r : w.regions()) {
    if (r.country == country && r.materials > 0.0) stock += r.materials;
  }
  add_exhaustion(w, country,
                 ForcesParams::k_exhaustion_materials * used / std::max(1.0, stock + used));
}

/// A battle in a war-goal region, one with a level 2+ resource site, or one
/// that carries a large share of its country's output.
bool decisive_region(const WorldState& w, const std::string& region) {
  for (const auto& g : w.forces().war_goals()) {
    if (std::find(g.regions.begin(), g.regions.end(), region) != g.regions.end()) return true;
  }
  const auto it = w.forces().sites().find(region);
  if (it != w.forces().sites().end()) {
    for (const auto level : it->second) {
      if (level >= 2) return true;
    }
  }
  const auto* here = region_by_id(w, region);
  if (!here) return false;
  double national = 0.0;
  int regions = 0;
  for (const auto& r : w.regions()) {
    if (r.country != here->country) continue;
    national += std::max(0.0, r.gdp);
    ++regions;
  }
  return regions >= ForcesParams::k_decisive_min_regions && national > 0.0 &&
         here->gdp >= ForcesParams::k_decisive_output_share * national;
}

/// Fix log item 18: vehicles lost in battle draw on the owner's Materials
/// drawn from its regions in proportion to their stocks. Returns the amount
/// actually taken (less when stocks run short).
double consume_vehicle_materials(WorldState& w, const std::string& country, int vehicles_lost) {
  if (vehicles_lost <= 0 || country.empty()) return 0.0;
  double want = vehicles_lost * ForcesParams::k_materials_per_vehicle;
  double total = 0.0;
  for (const auto& r : w.regions()) {
    if (r.country == country && r.materials > 0.0) total += r.materials;
  }
  if (total <= 0.0) return 0.0;
  if (want > total) want = total;
  const double share = want / total;
  for (auto& r : w.regions()) {
    if (r.country == country && r.materials > 0.0) r.materials -= r.materials * share;
  }
  return want;
}

/// A battle goes on the company's record, and a region it won in on its
/// honours (D-055).
/// Returns whether the experience it gained raised its tier.
bool record_battle(Company& c, const std::string& region, bool won, double gained) {
  const auto before = company_tier(c);
  c.experience = clamp01(c.experience + gained);
  const bool promoted = company_tier(c) > before;
  ++c.battles;
  if (!won) return promoted;
  ++c.wins;
  auto& h = c.honours;
  h.erase(std::remove(h.begin(), h.end(), region), h.end());
  h.push_back(region);
  if (h.size() > k_honours_keep) h.erase(h.begin());
  return promoted;
}

/// Fix log item 7: wounded men drift back to the line; some are invalided
/// out. Lead-squad wounds heal out of combat.
void heal_wounded(Company& c, double return_scale, bool rear) noexcept {
  if (c.wounded > 0) {
    const auto share = [&](double rate) {
      // Whole men, at least one a day while any remain, so a few wounded
      // don't sit out forever.
      return std::max(1, static_cast<int>(std::lround(c.wounded * rate)));
    };
    const int room = std::max(0, c.full_troops() - c.troops);
    // P2d: wounded return only in the rear, faster with national healthcare.
    const int back =
        rear ? std::min({share(ForcesParams::k_wound_return_per_day * return_scale), c.wounded,
                         room})
             : 0;
    c.troops += back;
    c.wounded -= back;
    const int lost =
        c.wounded > 0 ? std::min(c.wounded, static_cast<int>(std::lround(
                                                c.wounded * ForcesParams::k_wound_invalided_per_day)))
                      : 0;
    c.wounded -= lost;
    if (room == 0) c.wounded = 0; // back at full establishment: nobody to replace
  }
  if (c.engagement == 0) {
    for (auto& m : c.lead_squad) {
      m.health01 = std::min(1.0, m.health01 + ForcesParams::k_squad_heal_per_day);
    }
  }
}

/// Fix log item 17: a company in the rear and in supply rebuilds lost
/// vehicles from its owner's Materials, a few a day. Strains the stock as
/// war use while the owner is at war.
void refit_vehicles(WorldState& w, Company& c, bool at_war) {
  const int missing = c.full_vehicles() - c.vehicles;
  if (missing <= 0) return;
  double stock = 0.0;
  for (const auto& r : w.regions()) {
    if (r.country == c.owner && r.materials > 0.0) stock += r.materials;
  }
  // D-055: gear the country can't make has no spare parts at home, so its
  // losses are replaced from the depots, a whole set at a time.
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    const auto kind = static_cast<UnitKind>(k);
    if (c.units[k] == 0 || unit_spec(kind).vehicles == 0) continue;
    const auto& gear = company_equipment(c, kind);
    if (can_make(w, c.owner, gear)) continue;
    if (take_from_arsenal(w, c.owner, gear.id, 1)) {
      c.vehicles += std::min(missing, unit_spec(kind).vehicles);
    }
    return;
  }
  const int afford = static_cast<int>(stock / ForcesParams::k_materials_per_vehicle);
  const int n = std::min({missing, ForcesParams::k_refit_vehicles_per_day, afford});
  if (n <= 0) return;
  const double used = consume_vehicle_materials(w, c.owner, n);
  c.vehicles += n;
  if (at_war) add_materials_exhaustion(w, c.owner, used);
}

/// Fix log item 7: the fighting wrecks the town it is fought in. Lowers the
/// region's infrastructure and, after a destructive battle, knocks its best
/// resource site down a level.
void apply_battle_damage(WorldState& w, const std::string& region, double damage01) {
  damage01 = clamp01(damage01);
  if (damage01 <= 0.0) return;
  for (auto& r : w.regions()) {
    if (r.id != region) continue;
    r.infrastructure =
        clamp01(r.infrastructure - ForcesParams::k_battle_infrastructure_damage * damage01);
    // P2d: the damage stands until rebuilt with Materials, and the region's
    // output falls with it (national potential follows, so the output gap
    // does not close it; see world_inertia.cpp).
    const double before = r.war_damage;
    r.war_damage = clamp01(r.war_damage + ForcesParams::k_war_damage_per_battle * damage01);
    const double hit = ForcesParams::k_war_damage_output * (r.war_damage - before);
    r.gdp = std::max(0.0, r.gdp * (1.0 - hit));
    add_exhaustion(w, r.country, ForcesParams::k_exhaustion_damage * damage01);
    break;
  }
  if (damage01 < ForcesParams::k_battle_site_damage_threshold) return;
  auto& sites = w.forces().sites();
  const auto it = sites.find(region);
  if (it == sites.end()) return;
  auto& levels = it->second;
  std::size_t best = levels.size();
  for (std::size_t k = 0; k < levels.size(); ++k) {
    if (levels[k] > 0 && (best == levels.size() || levels[k] > levels[best])) best = k;
  }
  if (best == levels.size()) return;
  levels[best] = static_cast<std::uint8_t>(levels[best] - 1);
  bool any = false;
  for (const auto lv : levels) any = any || lv > 0;
  if (!any) sites.erase(it);
}

/// Strikes companies with too few men left off the list. Their name and
/// record go to the fallen, their gear is lost, and losing a proud one is a
/// blow to the whole army (D-055).
void remove_dead_companies(WorldState& w) {
  auto& f = w.forces();
  auto& cs = f.companies();
  const auto dead = [](const Company& c) {
    const int full = c.full_troops();
    return full <= 0 || static_cast<double>(c.troops) < ForcesParams::k_disband_strength * full;
  };
  std::vector<Company> gone;
  for (const auto& c : cs) {
    if (dead(c)) gone.push_back(c);
  }
  if (gone.empty()) return;
  cs.erase(std::remove_if(cs.begin(), cs.end(), dead), cs.end());
  for (const auto& c : gone) {
    // A hired company is its own country's loss, and far from its people.
    const auto* hired = w.market().find(c.id);
    const std::string home = hired ? hired->home : c.owner;
    f.fallen().push_back({f.day(), home, c.name, c.region, c.experience, c.battles, c.wins});
    settle_arsenal(w, home);
    if (hired) continue;
    const auto tier = company_tier(c);
    if (tier < CompanyTier::Veteran) continue;
    const bool elite = tier == CompanyTier::Elite;
    add_exhaustion(w, c.owner, CompanyParams::k_loss_exhaustion * (elite ? 3.0 : 1.0));
    for (auto& other : cs) {
      if (other.owner == c.owner) {
        other.morale = clamp01(other.morale - CompanyParams::k_loss_morale * (elite ? 2.0 : 1.0));
      }
    }
  }
  auto& fallen = f.fallen();
  if (fallen.size() > ForcesState::k_fallen_keep) {
    fallen.erase(fallen.begin(), fallen.end() - static_cast<std::ptrdiff_t>(ForcesState::k_fallen_keep));
  }
}

} // namespace

namespace detail {

std::uint64_t mix64(std::uint64_t x) noexcept {
  x += 0x9E3779B97F4A7C15ULL;
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
  return x ^ (x >> 31);
}

double unit_from(std::uint64_t h) noexcept {
  return static_cast<double>(h >> 11) * (1.0 / 9007199254740992.0);
}

/// May `country` enter a region owned by `owner`?
bool may_enter(const WorldState& w, std::string_view country, std::string_view owner) noexcept {
  return owner == country || w.allied(country, owner) || w.at_war(country, owner);
}

std::string ordinal(std::uint32_t n) {
  const std::uint32_t mod100 = n % 100;
  const char* suffix = "th";
  if (mod100 < 11 || mod100 > 13) {
    switch (n % 10) {
    case 1: suffix = "st"; break;
    case 2: suffix = "nd"; break;
    case 3: suffix = "rd"; break;
    default: break;
    }
  }
  return std::to_string(n) + suffix;
}

int garrison_troops(const WorldState& w, const RegionState& region) noexcept {
  const auto* c = w.find_country(region.country);
  if (!c || region.rebelling) {
    return 0;
  }
  std::size_t owned = 0;
  for (const auto& r : w.regions()) {
    if (r.country == region.country) {
      ++owned;
    }
  }
  const double per_region = owned > 0 ? c->army_strength / static_cast<double>(owned) : 0.0;
  double scale = per_region / 2.0;
  scale = scale < 0.25 ? 0.25 : (scale > 2.0 ? 2.0 : scale);
  const double troops =
      ForcesParams::k_garrison_troops * (0.3 + 0.7 * clamp01(c->readiness)) * scale;
  return static_cast<int>(std::lround(troops));
}

double terrain_speed_factor(Terrain terrain) noexcept {
  switch (terrain) {
  case Terrain::Mountain: return 0.55;
  case Terrain::Forest: return 0.75;
  case Terrain::Urban: return 0.85;
  case Terrain::Desert: return 0.9;
  case Terrain::Plains:
  case Terrain::Count: break;
  }
  return 1.0;
}

void count_dead(WorldState& w, const std::string& country, int killed) {
  if (killed <= 0) return;
  if (auto* c = w.find_country(country)) {
    c->army_strength = std::max(0.0, c->army_strength - killed * ForcesParams::k_strength_per_soldier);
  }
  add_casualty_exhaustion(w, country, killed, 0);
}

} // namespace detail

// ---------------------------------------------------------------- AI wars

std::string crisis_text(const WorldState& world, const Crisis& c) {
  const auto* a = world.find_country(c.aggressor);
  const auto* t = world.find_country(c.target);
  return (a ? a->name : c.aggressor) + " threatens " + (t ? t->name : c.target) + " " +
         std::string(war_reason_text(c.reason));
}

std::string_view war_reason_text(WarReason reason) noexcept {
  switch (reason) {
  case WarReason::ReclaimBreakaway: return "to take back a breakaway state";
  case WarReason::DefendAlly: return "to defend an ally";
  case WarReason::BorderHostility: return "over a hostile border";
  case WarReason::Opportunism: return "to exploit its turmoil";
  }
  return "";
}

std::string war_declaration_text(const WorldState& world, const WarDeclaration& d) {
  const auto* a = world.find_country(d.aggressor);
  const auto* t = world.find_country(d.target);
  return (a ? a->name : d.aggressor) + " declares war on " + (t ? t->name : d.target) + " " +
         std::string(war_reason_text(d.reason));
}

// ---------------------------------------------------------------- names

std::string_view terrain_name(Terrain terrain) noexcept {
  switch (terrain) {
  case Terrain::Plains: return "plains";
  case Terrain::Urban: return "urban";
  case Terrain::Desert: return "desert";
  case Terrain::Forest: return "forest";
  case Terrain::Mountain: return "mountain";
  case Terrain::Count: break;
  }
  return "plains";
}

Terrain terrain_from_name(std::string_view name) noexcept {
  name = trim(name);
  if (name == "urban") return Terrain::Urban;
  if (name == "desert") return Terrain::Desert;
  if (name == "forest") return Terrain::Forest;
  if (name == "mountain") return Terrain::Mountain;
  return Terrain::Plains;
}

double terrain_defense_factor(Terrain terrain) noexcept {
  switch (terrain) {
  case Terrain::Urban: return 1.5;
  case Terrain::Mountain: return 1.6;
  case Terrain::Forest: return 1.3;
  case Terrain::Desert: return 0.9;
  case Terrain::Plains:
  case Terrain::Count: break;
  }
  return 1.0;
}

std::string_view resource_name(ResourceKind kind) noexcept {
  switch (kind) {
  case ResourceKind::Oil: return "Oil";
  case ResourceKind::Gas: return "Gas";
  case ResourceKind::Minerals: return "Minerals";
  case ResourceKind::Farmland: return "Farmland";
  case ResourceKind::Timber: return "Timber";
  case ResourceKind::Tourism: return "Tourism";
  case ResourceKind::Count: break;
  }
  return "?";
}

std::string_view company_role_name(CompanyRole role) noexcept {
  switch (role) {
  case CompanyRole::Infantry: return "infantry";
  case CompanyRole::Mechanized: return "mechanized";
  case CompanyRole::Armored: return "armored";
  case CompanyRole::Recon: return "recon";
  case CompanyRole::Artillery: return "artillery";
  case CompanyRole::AntiTank: return "anti-tank";
  }
  return "infantry";
}

CompanyRole company_role(const UnitCounts& u) noexcept {
  const auto n = [&](UnitKind k) { return static_cast<int>(u[static_cast<std::size_t>(k)]); };
  if (n(UnitKind::Tank) > 0 && n(UnitKind::Tank) * 2 >= units_total(u) - n(UnitKind::Tank)) {
    return CompanyRole::Armored;
  }
  if (n(UnitKind::Mechanized) > 0 &&
      n(UnitKind::Mechanized) + n(UnitKind::Tank) >= n(UnitKind::Rifle)) {
    return CompanyRole::Mechanized;
  }
  const int total = units_total(u);
  if (n(UnitKind::Recon) * 2 > total) return CompanyRole::Recon;
  if (n(UnitKind::Artillery) * 2 > total) return CompanyRole::Artillery;
  if (n(UnitKind::AntiTank) * 2 > total) return CompanyRole::AntiTank;
  return CompanyRole::Infantry;
}

std::string_view company_order_name(CompanyOrder order) noexcept {
  switch (order) {
  case CompanyOrder::Hold: return "Hold";
  case CompanyOrder::Move: return "Move";
  case CompanyOrder::Defend: return "Defend";
  case CompanyOrder::Retreat: return "Retreat";
  }
  return "Hold";
}

std::string_view forces_error_text(ForcesError e) noexcept {
  switch (e) {
  case ForcesError::None: return "ok";
  case ForcesError::UnknownCountry: return "unknown country";
  case ForcesError::UnknownRegion: return "unknown region";
  case ForcesError::NotOwnRegion: return "region is not yours";
  case ForcesError::RegionRebelling: return "region is in rebellion";
  case ForcesError::NoUnits: return "no units chosen";
  case ForcesError::TooManyUnits: return "a company holds at most 8 units";
  case ForcesError::NotEnoughMoney: return "not enough money in the treasury";
  case ForcesError::UnknownCompany: return "unknown company";
  case ForcesError::NotOwner: return "not your company";
  case ForcesError::InCombat: return "company is in combat";
  case ForcesError::Training: return "company is still training";
  case ForcesError::NoPath: return "no route (only own, allied and enemy-at-war regions)";
  case ForcesError::NoDeposit: return "no deposit of that kind here";
  case ForcesError::MaxLevel: return "site is at its highest level";
  case ForcesError::NoMap: return "region map not loaded";
  case ForcesError::DepotExists: return "this region already has a supply depot";
  case ForcesError::TooManyDepots: return "you hold the most supply depots allowed";
  case ForcesError::UnknownEquipment: return "no such equipment for this unit";
  case ForcesError::SameEquipment: return "it already has this equipment";
  case ForcesError::NoEquipment: return "no sets to spare, and your industry can't build more";
  case ForcesError::FullStrength: return "nobody to replace";
  case ForcesError::DesignersBusy: return "the designers are busy";
  case ForcesError::TooManyDesigns: return "retire a design first";
  case ForcesError::AtSea: return "it is aboard a ship";
  case ForcesError::NoShip: return "no way by land, and you have no ship to carry it";
  case ForcesError::ShipsBusy: return "every ship with room for it is busy";
  case ForcesError::ShipsTooSmall: return "none of your fleets has room for this company";
  case ForcesError::NoPort: return "no port there";
  case ForcesError::NoSeaRoute: return "no way by sea: a strait is closed to you";
  case ForcesError::NoShipyard: return "your industry can't build modern ships";
  case ForcesError::TooManyShips: return "you have the most ships allowed";
  case ForcesError::UnknownFleet: return "unknown fleet";
  case ForcesError::FleetBusy: return "the fleet has to lie in port, with nobody aboard";
  case ForcesError::NothingToSplit: return "one ship can't be split";
  }
  return "error";
}

const UnitSpec& unit_spec(UnitKind kind) noexcept {
  const auto i = static_cast<std::size_t>(kind);
  return unit_specs()[i < k_unit_kind_count ? i : 0];
}

// ---------------------------------------------------------------- map

const RegionGeo* RegionMap::find(std::string_view id) const noexcept {
  const auto i = index(id);
  return i == k_no_region ? nullptr : &regions[i];
}

std::uint32_t RegionMap::index(std::string_view id) const noexcept {
  const auto it = index_of.find(std::string(id));
  return it == index_of.end() ? k_no_region : it->second;
}

std::shared_ptr<RegionMap> parse_region_map(std::string_view text) {
  auto map = std::make_shared<RegionMap>();
  std::vector<std::vector<std::string>> neighbor_ids;
  bool header = true;
  std::size_t pos = 0;
  while (pos <= text.size()) {
    auto end = text.find('\n', pos);
    if (end == std::string_view::npos) {
      end = text.size();
    }
    const auto line = trim(text.substr(pos, end - pos));
    pos = end + 1;
    if (line.empty() || line.front() == '#') {
      if (end == text.size()) break;
      continue;
    }
    if (header) {
      header = false;
      if (line.substr(0, 9) == "region_id") {
        if (end == text.size()) break;
        continue;
      }
    }
    const auto cols = split(line, ',');
    if (cols.size() < 6) {
      throw std::runtime_error("region_geo: too few columns");
    }
    RegionGeo g;
    g.id = std::string(trim(cols[0]));
    g.lat = to_double(cols[1]);
    g.lon = to_double(cols[2]);
    g.area_km2 = to_double(cols[3]);
    g.terrain = terrain_from_name(cols[4]);
    for (std::size_t k = 0; k < k_resource_kind_count && 6 + k < cols.size(); ++k) {
      g.deposits[k] = clamp01(to_double(cols[6 + k]));
    }
    std::vector<std::string> nbrs;
    const auto nb = trim(cols[5]);
    if (!nb.empty()) {
      for (const auto part : split(nb, ';')) {
        const auto t = trim(part);
        if (!t.empty()) {
          nbrs.emplace_back(t);
        }
      }
    }
    map->index_of.emplace(g.id, static_cast<std::uint32_t>(map->regions.size()));
    map->regions.push_back(std::move(g));
    neighbor_ids.push_back(std::move(nbrs));
    if (end == text.size()) break;
  }
  for (std::size_t i = 0; i < map->regions.size(); ++i) {
    for (const auto& n : neighbor_ids[i]) {
      const auto j = map->index(n);
      if (j != k_no_region && j != i) {
        map->regions[i].neighbors.push_back(j);
      }
    }
  }
  return map;
}

std::shared_ptr<RegionMap> load_region_map(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    throw std::runtime_error("region_geo: cannot open " + path);
  }
  std::ostringstream buf;
  buf << in.rdbuf();
  auto map = parse_region_map(buf.str());
  // Its towns, from the file next to it (absent in small test worlds).
  const auto slash = path.find_last_of("/\\");
  const std::string dir = slash == std::string::npos ? std::string{} : path.substr(0, slash + 1);
  if (std::ifstream towns(dir + "region_towns.csv", std::ios::binary); towns) {
    std::ostringstream text;
    text << towns.rdbuf();
    add_region_towns(*map, text.str());
  }
  // Its sea lanes, likewise.
  if (std::ifstream lanes(dir + "sea_lanes.csv", std::ios::binary); lanes) {
    std::ostringstream text;
    text << lanes.rdbuf();
    map->sea = parse_sea_map(text.str(), *map);
  }
  if (std::ifstream grid(dir + "sea_grid.txt", std::ios::binary); grid) {
    std::ostringstream text;
    text << grid.rdbuf();
    map->grid = parse_sea_grid(text.str(), *map);
  }
  return map;
}

void add_region_towns(RegionMap& map, std::string_view text) {
  bool header = true;
  for (const auto raw : split(text, '\n')) {
    const auto line = trim(raw);
    if (line.empty() || line.front() == '#') continue;
    if (std::exchange(header, false) && line.substr(0, 9) == "region_id") continue;
    const auto cols = split(line, ',');
    if (cols.size() != 4) {
      throw std::runtime_error("region_towns: expected 4 columns");
    }
    const auto i = map.index(trim(cols[0]));
    if (i == k_no_region) continue;
    map.regions[i].towns.push_back({std::string(trim(cols[1])), to_double(cols[2]), to_double(cols[3])});
  }
}

double region_output_scale(const RegionGeo& geo) noexcept {
  const double s = geo.area_km2 / 20000.0;
  return s < 0.25 ? 0.25 : (s > 4.0 ? 4.0 : s);
}

double site_scale(const RegionGeo& geo, double gdp_musd) noexcept {
  const double smallest =
      std::clamp(gdp_musd * ForcesParams::k_small_site_per_musd, 0.005, 0.25);
  return std::clamp(geo.area_km2 / 20000.0, smallest, 4.0);
}

double region_distance_km(const RegionGeo& a, const RegionGeo& b) noexcept {
  return distance_km(a.lat, a.lon, b.lat, b.lon);
}

double distance_km(double lat1, double lon1, double lat2, double lon2) noexcept {
  const double la1 = lat1 * k_pi / 180.0;
  const double la2 = lat2 * k_pi / 180.0;
  const double dla = la2 - la1;
  const double dlo = (lon2 - lon1) * k_pi / 180.0;
  const double h = std::sin(dla / 2) * std::sin(dla / 2) +
                   std::cos(la1) * std::cos(la2) * std::sin(dlo / 2) * std::sin(dlo / 2);
  return 2.0 * k_earth_km * std::asin(std::sqrt(clamp01(h)));
}

// ---------------------------------------------------------------- company

int Company::full_troops() const noexcept {
  int n = 0;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    n += units[k] * unit_specs()[k].troops;
  }
  return n;
}

int Company::full_vehicles() const noexcept {
  int n = 0;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    n += units[k] * unit_specs()[k].vehicles;
  }
  return n;
}

int Company::unit_count() const noexcept { return units_total(units); }

double Company::site_leg_km() const noexcept {
  return site_moving && has_site() ? distance_km(site_lat, site_lon, site_to_lat, site_to_lon) : 0.0;
}

bool Company::site_now(double& lat, double& lon) const noexcept {
  if (!has_site()) return false;
  lat = site_lat;
  lon = site_lon;
  if (site_moving) {
    const double leg = site_leg_km();
    const double t = leg > 0.0 ? clamp01(site_progress_km / leg) : 1.0;
    double dlon = site_to_lon - site_lon;
    if (dlon > 180.0) dlon -= 360.0;
    if (dlon < -180.0) dlon += 360.0;
    lat = site_lat + (site_to_lat - site_lat) * t;
    lon = site_lon + dlon * t;
  }
  return true;
}

double Company::strength01() const noexcept {
  const int full = full_troops();
  return full > 0 ? clamp01(static_cast<double>(troops) / full) : 0.0;
}

const Company* ForcesState::find_company(std::uint32_t id) const noexcept {
  for (const auto& c : companies_) {
    if (c.id == id) return &c;
  }
  return nullptr;
}

Company* ForcesState::find_company(std::uint32_t id) noexcept {
  for (auto& c : companies_) {
    if (c.id == id) return &c;
  }
  return nullptr;
}

const Fleet* ForcesState::find_fleet(std::uint32_t id) const noexcept {
  for (const auto& f : fleets_) {
    if (f.id == id) return &f;
  }
  return nullptr;
}

Fleet* ForcesState::find_fleet(std::uint32_t id) noexcept {
  for (auto& f : fleets_) {
    if (f.id == id) return &f;
  }
  return nullptr;
}

const Engagement* ForcesState::find_engagement(std::uint32_t id) const noexcept {
  for (const auto& e : engagements_) {
    if (e.id == id) return &e;
  }
  return nullptr;
}

CountryForcesSummary ForcesState::summary_of(std::string_view country) const {
  const auto it = summaries_.find(std::string(country));
  return it == summaries_.end() ? CountryForcesSummary{} : it->second;
}

bool ForcesState::has_depot(std::string_view region) const noexcept {
  return std::binary_search(depots_.begin(), depots_.end(), region,
                            [](const auto& a, const auto& b) { return std::string_view(a) < std::string_view(b); });
}

void ForcesState::clear() noexcept {
  companies_.clear();
  engagements_.clear();
  sites_.clear();
  name_counters_.clear();
  declarations_.clear();
  grievances_.clear();
  crises_.clear();
  crisis_outcomes_.clear();
  war_goals_.clear();
  depots_.clear();
  uprisings_.clear();
  uprising_events_.clear();
  arsenals_.clear();
  licences_.clear();
  fallen_.clear();
  designs_.clear();
  occupations_.clear();
  fleets_.clear();
  next_fleet_id_ = 1;
  fleets_seeded_ = false;
  next_company_id_ = 1;
  next_engagement_id_ = 1;
  day_ = 0;
  reports_.clear();
  peaces_.clear();
  naval_events_.clear();
  summaries_.clear();
}

// ---------------------------------------------------------------- money

double money_per_musd(const WorldState& world, std::string_view country) noexcept {
  return money_per_musd_for_pop(country_population(world, country));
}

double gdp_musd(const WorldState& world, std::string_view country) noexcept {
  return world.national_gdp(country) / money_per_musd(world, country);
}

double site_scale_for(const WorldState& world, std::string_view country,
                      const RegionGeo* geo) noexcept {
  return geo ? site_scale(*geo, gdp_musd(world, country)) : 1.0;
}

double units_cost_musd(const UnitCounts& units) noexcept {
  double cost = 0.0;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    cost += units[k] * unit_specs()[k].cost_musd;
  }
  return cost;
}

double site_cost_musd(ResourceKind kind, int level) noexcept {
  const auto i = static_cast<std::size_t>(kind);
  if (i >= k_resource_kind_count) return 0.0;
  return site_economy(static_cast<ResourceKind>(i)).cost_musd * (1.0 + 0.6 * level);
}

double site_revenue_musd_year(ResourceKind kind, double deposit, int level,
                              double infrastructure) noexcept {
  const auto i = static_cast<std::size_t>(kind);
  if (i >= k_resource_kind_count || level <= 0) return 0.0;
  return site_economy(static_cast<ResourceKind>(i)).revenue_musd_year * clamp01(deposit) * level *
         (0.6 + 0.8 * clamp01(infrastructure));
}

// ---------------------------------------------------------------- purchase

namespace detail {

ForcesError check_own_region(const WorldState& w, std::string_view country, std::string_view region,
                             const RegionState** out) {
  if (!w.find_country(country)) return ForcesError::UnknownCountry;
  const auto* r = region_by_id(w, region);
  if (!r) return ForcesError::UnknownRegion;
  if (r->country != country) return ForcesError::NotOwnRegion;
  if (r->rebelling) return ForcesError::RegionRebelling;
  if (out) *out = r;
  return ForcesError::None;
}

ForcesError check_refit(const WorldState& w, const Company* c) {
  if (!c) return ForcesError::UnknownCompany;
  if (c->engagement != 0) return ForcesError::InCombat;
  if (c->aboard()) return ForcesError::AtSea;
  if (w.market().find(c->id)) return ForcesError::NotOwner;  // hired: not ours to change
  return check_own_region(w, c->owner, c->region);
}

void strike_troops(WorldState& w, const std::string& country, Company* c, int killed, int wounded,
                   int vehicles) {
  if (c) apply_losses(*c, killed, wounded, vehicles);
  if (auto* owner = w.find_country(country)) {
    owner->army_strength =
        std::max(0.0, owner->army_strength - killed * ForcesParams::k_strength_per_soldier);
  }
  add_casualty_exhaustion(w, country, killed, wounded);
}

void strike_region(WorldState& w, const std::string& region, double damage01) {
  apply_battle_damage(w, region, damage01);
}

} // namespace detail

PurchaseResult purchase_company(WorldState& world, std::string_view country,
                                std::string_view region, const UnitCounts& units,
                                std::string name, const GearChoice& gear) {
  PurchaseResult res;
  if (auto e = detail::check_own_region(world, country, region); e != ForcesError::None) {
    res.error = e;
    return res;
  }
  const int n = units_total(units);
  if (n <= 0) {
    res.error = ForcesError::NoUnits;
    return res;
  }
  if (n > k_max_units_per_company) {
    res.error = ForcesError::TooManyUnits;
    return res;
  }
  const auto quote = raise_quote(world, country, units, gear);
  const double cost = quote.cost_musd * money_per_musd(world, country);
  auto* c = world.find_country(country);
  res.cost_money = cost;
  if (quote.error != ForcesError::None) {
    res.error = quote.error;
    return res;
  }
  if (c->treasury < cost) {
    res.error = ForcesError::NotEnoughMoney;
    return res;
  }
  c->treasury -= cost;
  draw_sets(world, country, units, gear);
  auto& f = world.forces();
  Company co;
  co.id = f.next_company_id();
  f.set_counters(co.id + 1, f.next_engagement_id(), f.day());
  co.owner = std::string(country);
  co.region = std::string(region);
  co.units = units;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    if (units[k] > 0 && chosen_equipment(gear, static_cast<UnitKind>(k)).generation !=
                            k_generation_standard) {
      co.gear[k] = gear[k];
    }
  }
  co.troops = co.full_troops();
  co.vehicles = co.full_vehicles();
  // D-055: recruits bring what schools and trust give them, and at least what
  // veteran doctrine passes down (P2e).
  co.experience = training_outlook(world, country).recruit;
  co.morale = ForcesParams::k_rest_morale;
  co.training_days = static_cast<std::uint32_t>(quote.days);
  co.name = name.empty() ? auto_name(f, country, company_role(units)) : std::move(name);
  f.companies().push_back(co);
  settle_arsenal(world, country);
  res.company = co.id;
  return res;
}

PurchaseResult reinforce_company(WorldState& world, std::uint32_t id, const UnitCounts& units) {
  PurchaseResult res;
  auto* co = world.forces().find_company(id);
  if (auto e = detail::check_refit(world, co); e != ForcesError::None) {
    res.error = e;
    return res;
  }
  const int add = units_total(units);
  if (add <= 0) {
    res.error = ForcesError::NoUnits;
    return res;
  }
  if (co->unit_count() + add > k_max_units_per_company) {
    res.error = ForcesError::TooManyUnits;
    return res;
  }
  const auto quote = raise_quote(world, co->owner, units, co->gear);
  const double cost = quote.cost_musd * money_per_musd(world, co->owner);
  res.cost_money = cost;
  if (quote.error != ForcesError::None) {
    res.error = quote.error;
    return res;
  }
  auto* c = world.find_country(co->owner);
  if (!c || c->treasury < cost) {
    res.error = ForcesError::NotEnoughMoney;
    return res;
  }
  c->treasury -= cost;
  const std::string owner = co->owner;
  draw_sets(world, owner, units, co->gear);
  // Refill missing men too (replacements come with the new units).
  const int before = co->troops;
  const int missing = co->full_troops() - co->troops;
  const int missing_v = co->full_vehicles() - co->vehicles;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    co->units[k] = static_cast<std::uint16_t>(co->units[k] + units[k]);
  }
  co->troops = co->full_troops() - missing / 2;
  co->vehicles = co->full_vehicles() - missing_v / 2;
  // D-055: the newcomers water its experience down.
  if (co->troops > before) {
    const double recruits = co->troops - before;
    co->experience =
        (co->experience * before + recruit_experience(world, *co) * recruits) / co->troops;
  }
  co->training_days =
      std::max<std::uint32_t>(co->training_days, static_cast<std::uint32_t>(quote.days));
  settle_arsenal(world, owner);
  res.company = id;
  return res;
}

PurchaseResult develop_site(WorldState& world, std::string_view country, std::string_view region,
                            ResourceKind kind) {
  PurchaseResult res;
  const auto& map = world.forces().map();
  if (!map) {
    res.error = ForcesError::NoMap;
    return res;
  }
  if (auto e = detail::check_own_region(world, country, region); e != ForcesError::None) {
    res.error = e;
    return res;
  }
  const auto* geo = map->find(region);
  const auto k = static_cast<std::size_t>(kind);
  if (!geo || k >= k_resource_kind_count || geo->deposits[k] <= 0.0) {
    res.error = ForcesError::NoDeposit;
    return res;
  }
  auto& levels = world.forces().sites()[std::string(region)];
  if (levels[k] >= k_max_site_level) {
    res.error = ForcesError::MaxLevel;
    return res;
  }
  const double cost =
      site_cost_musd(kind, levels[k]) * site_scale_for(world, country, geo) * money_per_musd(world, country);
  auto* c = world.find_country(country);
  if (c->treasury < cost) {
    res.error = ForcesError::NotEnoughMoney;
    res.cost_money = cost;
    return res;
  }
  c->treasury -= cost;
  levels[k] = static_cast<std::uint8_t>(levels[k] + 1);
  res.cost_money = cost;
  return res;
}

// ---------------------------------------------------------------- movement

std::vector<std::string> find_path(const WorldState& world, std::string_view country,
                                   std::string_view from, std::string_view to) {
  const auto& map = world.forces().map();
  if (!map) return {};
  const auto s = map->index(from);
  const auto t = map->index(to);
  if (s == k_no_region || t == k_no_region || s == t) return {};
  const auto idx = region_index(world);
  const std::size_t n = map->regions.size();
  std::vector<double> dist(n, std::numeric_limits<double>::infinity());
  std::vector<std::uint32_t> prev(n, k_no_region);
  using Item = std::pair<double, std::uint32_t>;
  std::priority_queue<Item, std::vector<Item>, std::greater<>> pq;
  dist[s] = 0.0;
  pq.emplace(0.0, s);
  while (!pq.empty()) {
    const auto [d, u] = pq.top();
    pq.pop();
    if (d > dist[u]) continue;
    if (u == t) break;
    for (const auto v : map->regions[u].neighbors) {
      const auto it = idx.find(map->regions[v].id);
      if (it == idx.end()) continue;
      const auto& owner = world.regions()[it->second].country;
      if (!may_enter(world, country, owner)) continue;
      const double w = region_distance_km(map->regions[u], map->regions[v]) /
                       terrain_speed_factor(map->regions[v].terrain);
      if (d + w < dist[v]) {
        dist[v] = d + w;
        prev[v] = u;
        pq.emplace(dist[v], v);
      }
    }
  }
  if (prev[t] == k_no_region) return {};
  std::vector<std::string> path;
  for (auto v = t; v != s; v = prev[v]) {
    path.push_back(map->regions[v].id);
  }
  std::reverse(path.begin(), path.end());
  return path;
}

namespace {

// Ends a sector move where the company is now.
void stop_site_move(Company& c) noexcept {
  if (!c.site_moving) return;
  double lat = 0.0;
  double lon = 0.0;
  if (c.site_now(lat, lon)) {
    c.site_lat = lat;
    c.site_lon = lon;
  }
  c.site_moving = false;
  c.site_progress_km = 0.0;
}

bool valid_lat_lon(double lat, double lon) noexcept {
  return std::isfinite(lat) && std::isfinite(lon) && lat >= -90.0 && lat <= 90.0 && lon >= -540.0 &&
         lon <= 540.0;
}

} // namespace

ForcesError order_sector(WorldState& world, std::uint32_t id, double from_lat, double from_lon,
                         double to_lat, double to_lon) {
  auto* co = world.forces().find_company(id);
  if (!co) return ForcesError::UnknownCompany;
  if (co->engagement != 0) return ForcesError::InCombat;
  if (co->training_days > 0) return ForcesError::Training;
  if (co->aboard()) return ForcesError::AtSea;
  if (!valid_lat_lon(from_lat, from_lon) || !valid_lat_lon(to_lat, to_lon)) return ForcesError::UnknownRegion;
  stop_site_move(*co);
  leave_fleet(world, *co);
  if (!co->has_site()) {
    co->site_region = co->region;
    co->site_lat = from_lat;
    co->site_lon = from_lon;
  }
  co->path.clear();
  co->progress_km = 0.0;
  if (distance_km(co->site_lat, co->site_lon, to_lat, to_lon) < 0.05) {
    co->order = CompanyOrder::Hold;
    return ForcesError::None;
  }
  co->site_moving = true;
  co->site_to_lat = to_lat;
  co->site_to_lon = to_lon;
  co->site_progress_km = 0.0;
  co->order = CompanyOrder::Move;
  return ForcesError::None;
}

ForcesError order_move(WorldState& world, std::uint32_t id, std::string_view target,
                       std::vector<std::string>* out_path) {
  auto* co = world.forces().find_company(id);
  if (!co) return ForcesError::UnknownCompany;
  if (co->engagement != 0) return ForcesError::InCombat;
  if (co->training_days > 0) return ForcesError::Training;
  stop_site_move(*co);
  if (!world.forces().map()) return ForcesError::NoMap;
  if (!region_by_id(world, target)) return ForcesError::UnknownRegion;
  if (co->aboard()) return order_sea_move(world, id, target);
  if (co->region == target) {
    leave_fleet(world, *co);
    co->path.clear();
    co->order = CompanyOrder::Hold;
    co->progress_km = 0.0;
    return ForcesError::None;
  }
  auto path = find_path(world, co->owner, co->region, target);
  if (path.empty()) return order_sea_move(world, id, target);
  leave_fleet(world, *co);
  if (out_path) *out_path = path;
  co->path = std::move(path);
  co->progress_km = 0.0;
  co->order = CompanyOrder::Move;
  return ForcesError::None;
}

ForcesError order_hold(WorldState& world, std::uint32_t id, bool defend) {
  auto* co = world.forces().find_company(id);
  if (!co) return ForcesError::UnknownCompany;
  if (co->aboard()) return ForcesError::AtSea;
  leave_fleet(world, *co);
  stop_site_move(*co);
  co->path.clear();
  co->progress_km = 0.0;
  co->order = defend ? CompanyOrder::Defend : CompanyOrder::Hold;
  return ForcesError::None;
}

ForcesError order_retreat(WorldState& world, std::uint32_t id) {
  auto* co = world.forces().find_company(id);
  if (!co) return ForcesError::UnknownCompany;
  if (!world.forces().map()) return ForcesError::NoMap;
  if (co->aboard()) return order_fleet_home(world, co->fleet);
  stop_site_move(*co);
  const auto* here = region_by_id(world, co->region);
  if (here && here->country == co->owner) {
    leave_fleet(world, *co);
    co->path.clear();
    co->progress_km = 0.0;
    co->order = CompanyOrder::Defend;
    return ForcesError::None;
  }
  const auto back = retreat_target(world, *co);
  if (co->engagement != 0) return ForcesError::InCombat;
  if (back.empty()) {
    // Back over the beach.
    return evacuate_by_sea(world, *co) ? ForcesError::None : ForcesError::NoPath;
  }
  auto path = find_path(world, co->owner, co->region, back);
  if (path.empty()) return ForcesError::NoPath;
  leave_fleet(world, *co);
  co->path = std::move(path);
  co->progress_km = 0.0;
  co->order = CompanyOrder::Retreat;
  return ForcesError::None;
}

ForcesError order_waypoint(WorldState& world, std::uint32_t id, std::string_view target) {
  auto* co = world.forces().find_company(id);
  if (!co) return ForcesError::UnknownCompany;
  if (co->path.empty() || co->fleet != 0) return order_move(world, id, target);
  if (co->engagement != 0) return ForcesError::InCombat;
  stop_site_move(*co);
  if (co->path.back() == target) return ForcesError::None;
  auto extra = find_path(world, co->owner, co->path.back(), target);
  if (extra.empty()) return ForcesError::NoPath;
  co->path.insert(co->path.end(), extra.begin(), extra.end());
  co->order = CompanyOrder::Move;
  return ForcesError::None;
}

std::string company_destination(const Company& c) {
  if (c.fleet != 0 && !c.sea_target.empty()) return c.sea_target;
  return c.path.empty() ? c.region : c.path.back();
}

double company_speed_km_day(const WorldState& world, const Company& c) noexcept {
  const double speed = company_road_speed(c);
  const auto* r = region_by_id(world, c.region);
  const double infra = r ? clamp01(r->infrastructure) : 0.5;
  // P2d: tanks and mechanized infantry run on Energy.
  const bool armour = c.units[static_cast<std::size_t>(UnitKind::Tank)] > 0 ||
                      c.units[static_cast<std::size_t>(UnitKind::Mechanized)] > 0;
  double energy = 1.0;
  if (armour) {
    double stock = 0.0;
    double reference = 0.0;
    for (const auto& reg : world.regions()) {
      if (reg.country == c.owner) {
        stock += reg.energy;
        reference += army_reference_stock(reg, &RegionState::energy);
      }
    }
    const double coverage = reference > 0.0 ? clamp01(stock / reference) : 1.0;
    energy = ForcesParams::k_armour_energy_floor +
             (1.0 - ForcesParams::k_armour_energy_floor) * coverage;
  }
  return speed * (0.6 + 0.8 * infra) * energy;
}

double company_eta_days(const WorldState& world, const Company& c) noexcept {
  const auto& map = world.forces().map();
  if (c.fleet != 0) return voyage_eta_days(world, c);
  if (c.path.empty() && c.site_moving && c.has_site()) {
    const double speed = company_speed_km_day(world, c);
    return speed > 0.0 ? std::max(0.0, c.site_leg_km() - c.site_progress_km) / speed : 0.0;
  }
  if (!map || c.path.empty()) return 0.0;
  const auto* cur = map->find(c.region);
  double km = -c.progress_km;
  for (const auto& id : c.path) {
    const auto* nxt = map->find(id);
    if (!cur || !nxt) break;
    km += region_distance_km(*cur, *nxt) / terrain_speed_factor(nxt->terrain);
    cur = nxt;
  }
  const double speed = company_speed_km_day(world, c);
  return speed > 0.0 ? std::max(0.0, km) / speed : 0.0;
}

// ---------------------------------------------------------------- engagements

EngagementOutcome auto_resolve_engagement(const EngagementInput& in) noexcept {
  EngagementOutcome out;
  const auto& a = in.attacker;
  const auto& d = in.defender;
  if (d.troops <= 0) {
    out.winner = EngagementWinner::Attacker;
    out.territory_secured01 = 1.0;
    return out;
  }
  if (a.troops <= 0) {
    out.winner = EngagementWinner::Defender;
    return out;
  }
  // Anti-tank weapons punch above their weight against vehicles.
  const double at_bonus_a = d.vehicles > 0 ? 1.0 + 0.4 * a.units[static_cast<std::size_t>(UnitKind::AntiTank)] : 1.0;
  const double at_bonus_d = a.vehicles > 0 ? 1.0 + 0.4 * d.units[static_cast<std::size_t>(UnitKind::AntiTank)] : 1.0;
  const double a_base = a.attack > 0.0 ? a.attack : a.troops / 30.0;
  const double d_base = d.defense > 0.0 ? d.defense : d.troops / 25.0;
  const double pa = a_base * at_bonus_a * (0.4 + 0.6 * a.quality01) * (0.5 + 0.5 * a.morale01);
  const double pd = d_base * at_bonus_d * (0.4 + 0.6 * d.quality01) * (0.5 + 0.5 * d.morale01) *
                    terrain_defense_factor(in.terrain);
  const std::uint64_t h1 = mix64(in.seed ^ 0xA5A5A5A5ULL);
  const std::uint64_t h2 = mix64(h1);
  const double swing = 0.85 + 0.30 * unit_from(h1);
  const double ratio = (pa * swing) / (pa * swing + pd);
  // Losses: the side that loses the exchange pays more.
  const double a_frac = 0.04 + 0.28 * (1.0 - ratio);
  const double d_frac = 0.04 + 0.28 * ratio;
  const double kill_share = 0.3 + 0.1 * unit_from(h2);
  const int a_cas = static_cast<int>(std::lround(a.troops * a_frac));
  const int d_cas = static_cast<int>(std::lround(d.troops * d_frac));
  out.attacker_killed = static_cast<int>(std::lround(a_cas * kill_share));
  out.attacker_wounded = a_cas - out.attacker_killed;
  out.defender_killed = static_cast<int>(std::lround(d_cas * kill_share));
  out.defender_wounded = d_cas - out.defender_killed;
  out.attacker_vehicles_lost = static_cast<int>(std::floor(a.vehicles * a_frac * 0.8 + 0.5 * unit_from(h2)));
  out.defender_vehicles_lost = static_cast<int>(std::floor(d.vehicles * d_frac * 0.8 + 0.5 * unit_from(h1)));
  if (ratio > 0.55) {
    out.winner = EngagementWinner::Attacker;
  } else if (ratio < 0.45) {
    out.winner = EngagementWinner::Defender;
  } else {
    out.winner = EngagementWinner::Inconclusive;
  }
  out.territory_secured01 = clamp01((ratio - 0.3) / 0.5);
  // Heavier fighting wrecks more of the ground it is fought over.
  out.damage01 = clamp01(0.5 * (a_frac + d_frac));
  return out;
}

EngagementInput engagement_input(const WorldState& world, const Engagement& e) {
  EngagementInput in;
  in.id = e.id;
  in.region = e.region;
  if (const auto* r = region_by_id(world, e.region)) in.region_name = r->name;
  if (const auto& map = world.forces().map()) {
    if (const auto* g = map->find(e.region)) in.terrain = g->terrain;
  }
  in.seed = e.seed;
  if (!e.place.empty()) {
    // Civil war: the fight is in the streets of a town.
    in.place = e.place;
    in.terrain = Terrain::Urban;
  }
  const auto& f = world.forces();
  const auto rebel_side = [&] {
    ForceSide g;
    const auto* r = region_by_id(world, e.region);
    g.name = (r ? r->name : e.region) + " rebels";
    g.troops = e.garrison_troops;
    // The soldiers who changed sides brought vehicles and training with them.
    // An Uprising (named place) is the only kind that organises.
    g.vehicles = r && !e.place.empty() ? rebel_vehicles(*r) : 0;
    g.defense = e.garrison_troops / 25.0;
    g.attack = e.garrison_troops / 35.0;
    g.quality01 = r && !e.place.empty() ? rebel_quality(*r) : CivilWarParams::k_militia_quality;
    g.morale01 = 0.75;
    return g;
  };
  if (const auto* a = f.find_company(e.attacker)) {
    in.attacker = side_from_company(world, *a);
  } else if (e.rebels) {
    in.attacker = rebel_side();
  }
  if (e.defender != 0) {
    if (const auto* d = f.find_company(e.defender)) in.defender = side_from_company(world, *d);
  } else if (e.rebels) {
    in.defender = rebel_side();
  } else {
    ForceSide g;
    g.country = e.defender_country;
    const auto* c = world.find_country(e.defender_country);
    g.name = (c ? c->name : e.defender_country) + " garrison";
    g.troops = e.garrison_troops;
    g.vehicles = 0;
    g.defense = e.garrison_troops / 25.0;
    g.attack = e.garrison_troops / 40.0;
    g.quality01 = clamp01(country_readiness(world, e.defender_country) * 0.8);
    g.morale01 = 0.6;
    in.defender = g;
  }
  const auto& player = world.player_country();
  in.player_is_attacker = !player.empty() && e.attacker_country == player;
  in.player_involved = !player.empty() &&
                       (e.attacker_country == player || e.defender_country == player);
  return in;
}

bool resolve_engagement(WorldState& world, std::uint32_t id, const EngagementOutcome& out) {
  auto& f = world.forces();
  auto& es = f.engagements();
  const auto it = std::find_if(es.begin(), es.end(), [&](const Engagement& e) { return e.id == id; });
  if (it == es.end()) return false;
  const Engagement e = *it;
  es.erase(it);

  EngagementReport rep;
  rep.id = e.id;
  rep.region = e.region;
  rep.attacker_country = e.attacker_country;
  rep.defender_country = e.defender_country;
  rep.outcome = out;
  rep.day = f.day();
  rep.rebels = e.rebels;
  rep.place = e.place;

  Company* atk = f.find_company(e.attacker);
  Company* def = e.defender ? f.find_company(e.defender) : nullptr;
  const auto gain = [](double g) {
    return g < 0.0 ? ForcesParams::k_default_experience_gain : g;
  };
  if (atk) {
    rep.attacker_name = atk->name;
    apply_losses(*atk, out.attacker_killed, out.attacker_wounded, out.attacker_vehicles_lost);
    atk->engagement = 0;
    if (out.attacker_squad_known) atk->lead_squad = out.attacker_squad;
    rep.attacker_promoted = record_battle(*atk, e.region, out.winner == EngagementWinner::Attacker,
                                          gain(out.attacker_experience_gain));
  } else if (e.rebels) {
    const auto* r = region_by_id(world, e.region);
    rep.attacker_name = (r ? r->name : e.region) + " rebels";
  }
  if (def) {
    rep.defender_name = def->name;
    apply_losses(*def, out.defender_killed, out.defender_wounded, out.defender_vehicles_lost);
    def->engagement = 0;
    if (out.defender_squad_known) def->lead_squad = out.defender_squad;
    rep.defender_promoted = record_battle(*def, e.region, out.winner == EngagementWinner::Defender,
                                          gain(out.defender_experience_gain));
  } else if (e.rebels) {
    const auto* r = region_by_id(world, e.region);
    rep.defender_name = (r ? r->name : e.region) + " rebels";
  } else {
    const auto* c = world.find_country(e.defender_country);
    rep.defender_name = (c ? c->name : e.defender_country) + " garrison";
  }
  // Strategic feedback: the dead are gone from national strength.
  if (auto* c = world.find_country(e.attacker_country)) {
    c->army_strength = std::max(0.0, c->army_strength - out.attacker_killed *
                                                          ForcesParams::k_strength_per_soldier);
  }
  if (auto* c = world.find_country(e.defender_country)) {
    c->army_strength = std::max(0.0, c->army_strength - out.defender_killed *
                                                          ForcesParams::k_strength_per_soldier);
  }

  apply_battle_damage(world, e.region, out.damage01);
  rep.attacker_materials_used =
      consume_vehicle_materials(world, e.attacker_country, atk ? out.attacker_vehicles_lost : 0);
  rep.defender_materials_used =
      consume_vehicle_materials(world, e.defender_country, def ? out.defender_vehicles_lost : 0);
  // Fix log item 19: the ammunition each company fired.
  const auto ammo = [](const Company* c, int killed, int wounded) {
    if (!c) return 0.0;
    const int fought = c->troops + killed + wounded;
    return fought * ForcesParams::k_ammo_per_soldier_battle +
           c->units[static_cast<std::size_t>(UnitKind::Artillery)] *
               ForcesParams::k_ammo_per_battery_battle;
  };
  rep.attacker_ammo_used = draw_national_stock(
      world, e.attacker_country, &RegionState::materials,
      ammo(atk, out.attacker_killed, out.attacker_wounded));
  rep.defender_ammo_used = draw_national_stock(
      world, e.defender_country, &RegionState::materials,
      ammo(def, out.defender_killed, out.defender_wounded));
  // P2d: casualties and Materials strain weigh on each side's will to fight.
  if (!e.rebels) {
    add_casualty_exhaustion(world, e.attacker_country, out.attacker_killed, out.attacker_wounded);
    add_casualty_exhaustion(world, e.defender_country, out.defender_killed, out.defender_wounded);
    add_materials_exhaustion(world, e.attacker_country, rep.attacker_materials_used);
    add_materials_exhaustion(world, e.defender_country, rep.defender_materials_used);
    if (decisive_region(world, e.region) && out.winner != EngagementWinner::Inconclusive) {
      const std::string& loser = out.winner == EngagementWinner::Attacker ? e.defender_country
                                                                          : e.attacker_country;
      add_exhaustion(world, loser,
                     ForcesParams::k_exhaustion_decisive * clamp01(out.territory_secured01));
    }
  }

  const bool attacker_won = out.winner == EngagementWinner::Attacker;
  if (atk) atk->morale = clamp01(atk->morale + (attacker_won ? 0.1 : -0.2));
  if (def) def->morale = clamp01(def->morale + (attacker_won ? -0.2 : 0.1));

  if (attacker_won && def) {
    // Defender falls back.
    const auto back = e.rebels ? retreat_from_rebels(world, *def) : retreat_target(world, *def);
    def->path.clear();
    def->progress_km = 0.0;
    if (back.empty()) {
      // Surrounded: off by sea, or the company surrenders.
      if (!evacuate_by_sea(world, *def)) def->troops = 0;
    } else {
      def->region = back;
      def->order = CompanyOrder::Retreat;
    }
  } else if (!attacker_won && atk) {
    const auto back = e.rebels ? retreat_from_rebels(world, *atk) : retreat_target(world, *atk);
    atk->path.clear();
    atk->progress_km = 0.0;
    if (out.winner == EngagementWinner::Defender) {
      if (!back.empty()) {
        atk->region = back;
      } else {
        (void)evacuate_by_sea(world, *atk);
      }
      atk->order = CompanyOrder::Retreat;
    } else {
      atk->order = CompanyOrder::Hold; // inconclusive: stays in contact
    }
  }

  // Rebels (fix log item 2): the owner fights for its own region. Rebel dead
  // leave the rebel force; securing ground calms the region, losing to the
  // rebels emboldens them. The region never changes hands here.
  if (e.rebels) {
    // The rebels may be on either side (civil_war.hpp).
    const bool rebels_attacked = e.attacker == 0;
    const Company* own = rebels_attacked ? def : atk;
    const bool decided = out.winner != EngagementWinner::Inconclusive;
    const bool owner_won = decided && attacker_won != rebels_attacked;
    const int rebels_killed = rebels_attacked ? out.attacker_killed : out.defender_killed;
    // Holding a town the rebels threw themselves at secures all of it that
    // they did not take.
    const double secured = rebels_attacked ? 1.0 - clamp01(out.territory_secured01)
                                           : clamp01(out.territory_secured01);
    if (decided && !e.place.empty()) {
      settle_place(world, e.region, e.place, owner_won && own && own->troops > 0);
    }
    begin_regroup(f, e.region, rebels_attacked ? out.attacker_killed + out.attacker_wounded
                                              : out.defender_killed + out.defender_wounded);
    for (auto& r : world.regions()) {
      if (r.id != e.region) continue;
      r.rebel_strength = std::max(0.0, r.rebel_strength - rebels_killed *
                                                              ForcesParams::k_strength_per_soldier);
      if (owner_won && own && own->troops > 0) {
        r.unrest = clamp01(r.unrest - ForcesParams::k_secure_unrest_relief * secured);
      } else if (decided && !owner_won) {
        r.unrest = clamp01(r.unrest + ForcesParams::k_rebel_win_unrest);
      }
      // P2d (D-019 reopened): the destruction of the fight turns people
      // against the side that brought it, win or lose.
      r.unrest = clamp01(r.unrest + ForcesParams::k_collateral_unrest * clamp01(out.damage01));
      break;
    }
    remove_dead_companies(world);
    push_report(f, std::move(rep));
    return true;
  }

  // Capture: an attacker win in a region of the defender country with no
  // other defending company left takes the region.
  if (attacker_won && atk && atk->troops > 0) {
    bool other_defenders = false;
    for (const auto& c : f.companies()) {
      if (c.region == e.region && c.owner == e.defender_country && c.troops > 0 &&
          (!def || c.id != def->id)) {
        other_defenders = true;
        break;
      }
    }
    auto& regions = world.regions();
    for (auto& r : regions) {
      if (r.id != e.region) continue;
      if (r.country == e.defender_country && !other_defenders &&
          out.territory_secured01 >= 0.5) {
        (void)capture_region(world, r, e.attacker_country);
        rep.region_captured = true;
      }
      break;
    }
    if (rep.region_captured) {
      // A loser with no region left makes peace. The player decides on the
      // terms itself; an AI victor keeps what it came for (D-046).
      bool any = false;
      for (const auto& r : regions) {
        if (r.country == e.defender_country) {
          any = true;
          break;
        }
      }
      if (!any && e.attacker_country != world.player_country()) {
        (void)apply_settlement(world, e.attacker_country, e.defender_country,
                               settlement_terms(world, e.attacker_country, e.defender_country));
      }
    }
  }
  remove_dead_companies(world);
  push_report(f, std::move(rep));
  return true;
}

bool auto_resolve_pending(WorldState& world, std::uint32_t id) {
  const auto* e = world.forces().find_engagement(id);
  if (!e) return false;
  const auto in = engagement_input(world, *e);
  EngagementOutcome out;
  // Resolver is a std::function copy so a callback cannot invalidate it.
  if (world.forces().has_resolver()) {
    const EngagementResolver r = world.forces().resolver();
    out = r(in);
  } else {
    out = auto_resolve_engagement(in);
  }
  out.played_manually = false;
  return resolve_engagement(world, id, out);
}

// ---------------------------------------------------------------- seeding

void seed_starting_forces(WorldState& world) {
  auto& f = world.forces();
  // Group regions by country once, biggest population first.
  std::unordered_map<std::string, std::vector<const RegionState*>> owned;
  for (const auto& r : world.regions()) {
    if (!r.rebelling) owned[r.country].push_back(&r);
  }
  for (auto& [id, list] : owned) {
    std::sort(list.begin(), list.end(), [](const RegionState* a, const RegionState* b) {
      if (a->population != b->population) return a->population > b->population;
      return a->id < b->id;
    });
  }
  for (const auto& country : world.countries()) {
    const auto it = owned.find(country.id);
    if (it == owned.end() || it->second.empty()) continue;
    const auto& list = it->second;
    double pop = 0.0;
    double gdp = 0.0;
    for (const auto* r : list) {
      pop += r->population;
      gdp += r->gdp;
    }
    const double mpop = pop / 1.0e6;
    int count = mpop < 2.0 ? 1 : mpop < 10.0 ? 2 : mpop < 40.0 ? 3 : mpop < 100.0 ? 4 : 5;
    count = std::min<int>(count, static_cast<int>(list.size()) + 1);
    const bool rich = gdp > 1500.0;
    const bool mid = gdp > 400.0;
    std::vector<std::string> spots;
    const std::string capital =
        country.capital_region.empty() ? list.front()->id : country.capital_region;
    spots.push_back(capital);
    // Border regions (touching another country) next, then the most populous.
    if (const auto& map = f.map()) {
      const auto idx = region_index(world);
      for (const auto* r : list) {
        const auto* g = map->find(r->id);
        if (!g || r->id == capital) continue;
        for (const auto n : g->neighbors) {
          const auto jt = idx.find(map->regions[n].id);
          if (jt != idx.end() && world.regions()[jt->second].country != country.id) {
            spots.push_back(r->id);
            break;
          }
        }
      }
    }
    for (const auto* r : list) spots.push_back(r->id);
    for (int i = 0; i < count; ++i) {
      UnitCounts u{};
      const auto at = [&](UnitKind k) -> std::uint16_t& { return u[static_cast<std::size_t>(k)]; };
      const int pick = i % 4;
      if (pick == 0) {
        at(UnitKind::Rifle) = 3;
        at(rich ? UnitKind::Mechanized : UnitKind::AntiTank) = 1;
      } else if (pick == 1) {
        if (rich) {
          at(UnitKind::Tank) = 3;
          at(UnitKind::Mechanized) = 1;
        } else if (mid) {
          at(UnitKind::Mechanized) = 2;
          at(UnitKind::Rifle) = 1;
        } else {
          at(UnitKind::Rifle) = 3;
          at(UnitKind::AntiTank) = 1;
        }
      } else if (pick == 2) {
        at(UnitKind::Recon) = 2;
        at(UnitKind::Rifle) = 1;
      } else {
        at(UnitKind::Artillery) = 2;
        at(UnitKind::Rifle) = 1;
      }
      Company co;
      co.units = u;
      // A country that cannot pay for that starts with cheap weapons, then
      // with fewer platoons (D-071).
      const double can_pay =
          ForcesParams::k_start_upkeep_share * gdp_musd(world, country.id) / count;
      if (company_upkeep_musd_year(co) > can_pay) co.gear = gear_of_generation(k_generation_basic);
      while (company_upkeep_musd_year(co) > can_pay && co.unit_count() > 1) {
        // Anything that isn't a rifle platoon goes first.
        auto& rifles = co.units[static_cast<std::size_t>(UnitKind::Rifle)];
        const auto other = std::find_if(co.units.begin() + 1, co.units.end(),
                                        [](const auto n) { return n > 0; });
        --(other != co.units.end() ? *other : rifles);
      }
      co.id = f.next_company_id();
      f.set_counters(co.id + 1, f.next_engagement_id(), f.day());
      co.owner = country.id;
      co.region = spots[static_cast<std::size_t>(i) % spots.size()];
      co.troops = co.full_troops();
      co.vehicles = co.full_vehicles();
      co.experience = 0.3;
      co.morale = ForcesParams::k_rest_morale;
      co.order = i == 0 ? CompanyOrder::Defend : CompanyOrder::Hold;
      co.name = auto_name(f, country.id, company_role(co.units));
      f.companies().push_back(std::move(co));
    }
  }
  seed_starting_fleets(world);
}

// ---------------------------------------------------------------- day

namespace {

void start_engagement(WorldState& world, Company& atk, std::uint32_t defender_id,
                      const std::string& defender_country, int garrison,
                      bool rebels = false, std::string place = {}) {
  auto& f = world.forces();
  Engagement e;
  e.id = f.next_engagement_id();
  f.set_counters(f.next_company_id(), e.id + 1, f.day());
  e.region = atk.region;
  e.attacker = atk.id;
  e.defender = defender_id;
  e.attacker_country = atk.owner;
  e.defender_country = defender_country;
  e.garrison_troops = garrison;
  e.rebels = rebels;
  e.place = std::move(place);
  e.seed = mix64(f.day() * 0x100000001B3ULL ^ hash_text(atk.region) ^ e.id);
  e.day_started = f.day();
  atk.engagement = e.id;
  stop_site_move(atk);
  if (Company* d = defender_id ? f.find_company(defender_id) : nullptr) {
    d->engagement = e.id;
    d->path.clear();
    stop_site_move(*d);
  }
  const auto& player = world.player_country();
  e.awaiting_player = !f.auto_resolve_player() && !player.empty() &&
                      (atk.owner == player || defender_country == player);
  f.engagements().push_back(e);
}

/// The rebels of a region assault the place its owner's company holds.
void start_rebel_attack(WorldState& world, Company& def, int fighters, std::string place) {
  auto& f = world.forces();
  Engagement e;
  e.id = f.next_engagement_id();
  f.set_counters(f.next_company_id(), e.id + 1, f.day());
  e.region = def.region;
  e.attacker = 0;
  e.defender = def.id;
  e.defender_country = def.owner;
  e.garrison_troops = fighters;
  e.rebels = true;
  e.place = std::move(place);
  e.seed = mix64(f.day() * 0x100000001B3ULL ^ hash_text(def.region) ^ e.id);
  e.day_started = f.day();
  def.engagement = e.id;
  def.path.clear();
  stop_site_move(def);
  const auto& player = world.player_country();
  e.awaiting_player = !f.auto_resolve_player() && !player.empty() && def.owner == player;
  f.engagements().push_back(std::move(e));
}

void march(WorldState& world, const std::unordered_map<std::string_view, std::size_t>& idx) {
  auto& f = world.forces();
  const auto& map = f.map();
  if (!map) return;
  for (auto& c : f.companies()) {
    if (c.engagement != 0 || c.training_days > 0) continue;
    if (c.path.empty() && c.site_moving) {
      // Sector move inside the region.
      if (!c.has_site()) {
        c.site_moving = false;
      } else {
        c.site_progress_km += company_speed_km_day(world, c);
        if (c.site_progress_km >= c.site_leg_km()) {
          c.site_lat = c.site_to_lat;
          c.site_lon = c.site_to_lon;
          c.site_moving = false;
          c.site_progress_km = 0.0;
        }
      }
      if (!c.site_moving && c.order == CompanyOrder::Move) c.order = CompanyOrder::Hold;
      continue;
    }
    if (c.path.empty()) continue;
    double budget = company_speed_km_day(world, c);
    while (!c.path.empty() && budget > 0.0) {
      const auto* cur = map->find(c.region);
      const auto* nxt = map->find(c.path.front());
      const auto it = idx.find(c.path.front());
      if (!cur || !nxt || it == idx.end()) {
        c.path.clear();
        break;
      }
      const auto& owner = world.regions()[it->second].country;
      if (!may_enter(world, c.owner, owner)) {
        // Peace or a lost alliance closed the route.
        c.path.clear();
        c.progress_km = 0.0;
        break;
      }
      const double leg = region_distance_km(*cur, *nxt) / terrain_speed_factor(nxt->terrain);
      const double need = leg - c.progress_km;
      if (budget < need) {
        c.progress_km += budget;
        budget = 0.0;
        break;
      }
      budget -= need;
      c.progress_km = 0.0;
      c.region = c.path.front();
      c.path.erase(c.path.begin());
      // Entering enemy ground, the owner's own rebel ground, or meeting
      // enemies stops the march.
      if (world.at_war(c.owner, owner)) break;
      if (owner == c.owner && rebel_troops(f, world.regions()[it->second]) > 0) break;
      bool hostile = false;
      for (const auto& o : f.companies()) {
        if (o.region == c.region && o.id != c.id && world.at_war(c.owner, o.owner)) {
          hostile = true;
          break;
        }
      }
      if (hostile) break;
    }
    if (c.path.empty() && c.order == CompanyOrder::Move) c.order = CompanyOrder::Hold;
  }
}

/// The day's fight between a region's rebels and the owner's companies there.
/// The strongest company meets a rebel attack; the strongest one that is
/// trained and not told to defend goes for the next town.
void meet_rebels(WorldState& world, const RegionState& region) {
  auto& f = world.forces();
  Company* strongest = nullptr;
  Company* striker = nullptr;
  for (auto& c : f.companies()) {
    if (c.region != region.id || c.owner != region.country || c.engagement != 0 || c.troops <= 0) {
      continue;
    }
    if (!strongest || c.troops > strongest->troops) strongest = &c;
    const bool holds = c.training_days > 0 ||
                       (c.order == CompanyOrder::Defend && c.owner == world.player_country());
    if (!holds && (!striker || c.troops > striker->troops)) striker = &c;
  }
  for (Company* c : {strongest, striker}) {
    if (!c) return;
    auto plan = plan_rebel_contact(world, region, *c);
    if (plan.kind == RebelContact::RebelsAttack) {
      start_rebel_attack(world, *c, rebel_troops(f, region), std::move(plan.place));
      return;
    }
    if (plan.kind == RebelContact::OwnerAttacks && c == striker) {
      start_engagement(world, *c, 0, std::string{}, rebel_troops(f, region), true,
                       std::move(plan.place));
      return;
    }
  }
}

void detect_contact(WorldState& world,
                    const std::unordered_map<std::string_view, std::size_t>& idx) {
  auto& f = world.forces();
  auto& cs = f.companies();
  for (std::size_t i = 0; i < cs.size(); ++i) {
    Company& a = cs[i];
    if (a.engagement != 0 || a.troops <= 0) continue;
    // Enemy companies in the same region: the one that moved in attacks;
    // if both hold, the one with the lower id attacks (deterministic).
    Company* target = nullptr;
    for (auto& b : cs) {
      if (b.id == a.id || b.engagement != 0 || b.region != a.region || b.troops <= 0) continue;
      if (!world.at_war(a.owner, b.owner)) continue;
      if (!target || b.troops > target->troops) target = &b;
    }
    const auto it = idx.find(a.region);
    if (it == idx.end()) continue;
    const RegionState& region = world.regions()[it->second];
    if (target) {
      // Defender is whoever owns the ground, else the one holding.
      const bool a_attacks = region.country != a.owner;
      if (a_attacks) {
        start_engagement(world, a, target->id, target->owner, 0);
      } else {
        start_engagement(world, *target, a.id, a.owner, 0);
      }
      continue;
    }
    if (region.country == a.owner && rebel_troops(f, region) > 0) {
      // The owner's company is on rebel ground: it fights the rebels, one
      // engagement at a time per region.
      const bool busy = std::any_of(
          f.engagements().begin(), f.engagements().end(),
          [&](const Engagement& e) { return e.rebels && e.region == a.region; });
      if (!busy) meet_rebels(world, region);
      continue;
    }
    if (region.country != a.owner && world.at_war(a.owner, region.country)) {
      // One assault on a region's garrison at a time.
      bool busy = false;
      for (const auto& e : f.engagements()) {
        if (e.region == a.region && e.defender == 0) {
          busy = true;
          break;
        }
      }
      if (busy) continue;
      const int g = garrison_troops(world, region);
      start_engagement(world, a, 0, region.country, g);
    }
  }
}

/// Stable string hash for seeded rolls (same on every platform).
[[nodiscard]] std::uint64_t fnv1a(std::string_view s) noexcept {
  std::uint64_t h = 1469598103934665603ULL;
  for (const char ch : s) {
    h ^= static_cast<unsigned char>(ch);
    h *= 1099511628211ULL;
  }
  return h;
}

/// P2d: what a declared war is for. An ally's regions the target has taken,
/// a breakaway's regions next to the aggressor, or the target's border region
/// with the most output (its capital only if there is no other: a peace never
/// signs a capital away). At most k_war_goal_regions, dearest first.
WarGoal war_goal_for(const WorldState& world,
                     const std::unordered_map<std::string_view, std::size_t>& idx,
                     const WarDeclaration& d) {
  WarGoal goal;
  goal.aggressor = d.aggressor;
  goal.target = d.target;
  goal.reason = d.reason;
  goal.day = d.day;
  const auto& map = world.forces().map();
  if (!map) return goal;
  std::vector<std::pair<double, std::string>> border;
  if (d.reason == WarReason::DefendAlly) {
    for (const auto& o : world.forces().occupations()) {
      if (o.holder != d.target || !world.allied(d.aggressor, o.owner)) continue;
      if (const auto* r = region_by_id(world, o.region)) border.emplace_back(r->gdp, r->id);
    }
  }
  const bool for_ally = !border.empty();
  const auto* target = world.find_country(d.target);
  for (const auto& r : world.regions()) {
    if (for_ally) break;
    if (r.country != d.target) continue;
    const auto* g = map->find(r.id);
    if (!g) continue;
    for (const auto n : g->neighbors) {
      const auto it = idx.find(map->regions[n].id);
      if (it != idx.end() && world.regions()[it->second].country == d.aggressor) {
        const bool capital = target && r.id == target->capital_region;
        border.emplace_back(capital ? -1.0 : r.gdp, r.id);
        break;
      }
    }
  }
  std::stable_sort(border.begin(), border.end(),
                   [](const auto& x, const auto& y) { return x.first > y.first; });
  const std::size_t keep = for_ally || d.reason == WarReason::ReclaimBreakaway
                               ? ForcesParams::k_war_goal_regions
                               : std::size_t{1};
  for (std::size_t i = 0; i < border.size() && i < keep; ++i) {
    goal.regions.push_back(border[i].second);
  }
  return goal;
}

/// Fix log item 8, with P2f crises: whether this AI country declares war
/// now, and on whom. Same rules the player plays by (set_war), with a stated
/// reason, and rare: a grace period, a cooldown, enough ready companies and a
/// shared border. An ally under attack next door is answered on a seeded
/// roll as before. Every other reason first builds a grievance while it
/// holds; at 1 the grievance surfaces as a crisis the target can defuse, and
/// only a crisis that survives its k_crisis_days can end in war, on a seeded
/// roll. Updates this country's grievances and crises as it goes.
std::optional<WarDeclaration> ai_war_decision(
    WorldState& world, const std::unordered_map<std::string_view, std::size_t>& idx,
    const CountryState& country, std::size_t ci) {
  auto& f = world.forces();
  const auto& map = f.map();
  const std::uint64_t day = f.day();
  if (!map) return std::nullopt;
  const bool gates = ai_can_declare_war(world, country, day);

  // Neighbours across a land border, in region order (deterministic).
  std::vector<std::string> neighbours;
  for (const auto& r : world.regions()) {
    if (r.country != country.id) continue;
    const auto* g = map->find(r.id);
    if (!g) continue;
    for (const auto n : g->neighbors) {
      const auto it = idx.find(map->regions[n].id);
      if (it == idx.end()) continue;
      const auto& other = world.regions()[it->second].country;
      if (other.empty() || other == country.id) continue;
      if (std::find(neighbours.begin(), neighbours.end(), other) == neighbours.end()) {
        neighbours.push_back(other);
      }
    }
  }
  const auto roll = [&](std::string_view target, WarReason reason) {
    const std::uint64_t h = mix64(day * 0x9E3779B97F4A7C15ULL ^ fnv1a(country.id) ^
                                  (fnv1a(target) << 1) ^ (static_cast<std::uint64_t>(reason) + ci));
    return unit_from(h);
  };
  const auto open_war = [&](const std::string& target) {
    return !world.at_war(country.id, target) && !world.allied(country.id, target);
  };
  // 1. An ally under attack next door.
  if (gates) {
    for (const auto& target : neighbours) {
      for (const auto& ally : world.countries()) {
        if (ally.id == country.id || ally.id == target) continue;
        if (world.allied(country.id, ally.id) && world.at_war(ally.id, target)) {
          if (open_war(target) &&
              roll(target, WarReason::DefendAlly) < ForcesParams::k_ai_war_chance_ally) {
            return WarDeclaration{day, country.id, target, WarReason::DefendAlly};
          }
          break;
        }
      }
    }
  }
  // 2-4. Which grievances hold today.
  std::vector<std::pair<std::string, WarReason>> holding;
  const double own_strength = country.army_strength;
  const bool militarist = country_personality(country) ==
                          GovernmentPersonality::militarist;
  for (const auto& target : neighbours) {
    const auto* t = world.find_country(target);
    if (!t || !open_war(target) || in_respite(world, country.id, target)) continue;
    // 2. A breakaway of ours. One that stands firm or is backed in the open
    // crisis is weighed with that (crisis.hpp).
    const auto open_reclaim = std::find_if(
        f.crises().begin(), f.crises().end(), [&](const Crisis& c) {
          return c.aggressor == country.id && c.target == target &&
                 c.reason == WarReason::ReclaimBreakaway &&
                 (c.stood_firm || !c.guarantor.empty());
        });
    if (t->seceded_from == country.id &&
        (open_reclaim != f.crises().end() ? crisis_reason_holds(world, *open_reclaim)
                                          : own_strength > t->army_strength)) {
      holding.emplace_back(target, WarReason::ReclaimBreakaway);
      continue;
    }
    // P2f: the target's credible defence and its allies count (assessment.hpp).
    const bool deterred = war_readiness(world, country, *t).deterred;
    // 3. A hostile neighbour we far outgun.
    if (!deterred &&
        world.relation_between(country.id, target) <= EconomyParams::k_relation_hostile_threshold) {
      holding.emplace_back(target, WarReason::BorderHostility);
      continue;
    }
    // 4. A militarist government preys on a neighbour in turmoil.
    if (militarist && !deterred) {
      bool turmoil = t->approval < ForcesParams::k_ai_war_turmoil_approval;
      for (const auto& r : world.regions()) {
        if (turmoil) break;
        turmoil = r.country == target && r.rebelling;
      }
      if (turmoil) holding.emplace_back(target, WarReason::Opportunism);
    }
  }
  // Grievances build while their reason holds and fade when it doesn't.
  auto& grievances = f.grievances();
  for (auto& g : grievances) {
    if (g.aggressor != country.id) continue;
    const bool holds = std::any_of(holding.begin(), holding.end(), [&](const auto& h) {
      return h.first == g.target && h.second == g.reason;
    });
    g.value += holds ? ForcesParams::k_grievance_step : -ForcesParams::k_grievance_relief;
  }
  for (const auto& [target, reason] : holding) {
    const bool known = std::any_of(grievances.begin(), grievances.end(), [&](const Grievance& g) {
      return g.aggressor == country.id && g.target == target && g.reason == reason;
    });
    if (!known && grievances.size() < ForcesParams::k_grievance_keep) {
      grievances.push_back({country.id, target, reason, ForcesParams::k_grievance_step});
    }
  }
  grievances.erase(std::remove_if(grievances.begin(), grievances.end(),
                                  [](const Grievance& g) { return !(g.value > 0.0); }),
                   grievances.end());
  for (auto& g : grievances) {
    g.value = std::min(g.value, ForcesParams::k_grievance_max);
  }
  // A grievance at 1 surfaces as a crisis; a crisis lasts k_crisis_days.
  auto& crises = f.crises();
  const auto grievance_of = [&](const Crisis& c) -> double {
    for (const auto& g : grievances) {
      if (g.aggressor == c.aggressor && g.target == c.target && g.reason == c.reason) {
        return g.value;
      }
    }
    return 0.0;
  };
  for (const auto& g : grievances) {
    if (g.aggressor != country.id || g.value < ForcesParams::k_crisis_threshold) continue;
    const bool open = std::any_of(crises.begin(), crises.end(), [&](const Crisis& c) {
      return c.aggressor == g.aggressor && c.target == g.target;
    });
    if (!open && crises.size() < ForcesParams::k_grievance_keep) {
      const auto id = static_cast<std::uint32_t>(
          mix64(day ^ fnv1a(g.aggressor) ^ (fnv1a(g.target) << 1)) & 0x7FFFFFFFu);
      crises.push_back({id, g.aggressor, g.target, g.reason, day,
                        day + ForcesParams::k_crisis_days, g.value});
    }
  }
  std::optional<WarDeclaration> decision;
  for (auto& c : crises) {
    if (c.aggressor != country.id) continue;
    c.grievance = grievance_of(c);
    if (day < c.day_ends || decision) continue;
    // The crisis is over: it survived if the grievance still stands.
    if (gates && open_war(c.target) &&
        roll(c.target, c.reason) < crisis_outlook(world, c).war_chance) {
      decision = WarDeclaration{day, country.id, c.target, c.reason};
    }
  }
  // Ended crises close, defused ones (grievance gone) at once.
  std::vector<std::pair<std::uint32_t, CrisisEnd>> ended;
  for (const auto& c : crises) {
    if (c.aggressor != country.id || (day < c.day_ends && c.grievance > 0.0)) continue;
    if (decision && decision->target == c.target) continue;  // closes with the declaration
    ended.emplace_back(c.id, peaceful_end(world, c));
  }
  for (const auto& [id, how] : ended) close_crisis(world, id, how);
  return decision;
}

/// D-055: an AI country lives by the same rules. It refills battered
/// companies, favors its best one, and gives that one modern sets, one unit
/// type at a time: what its industry can build in peace, what it bought
/// abroad at any time. What the best one doesn't need goes to the others.
void ai_tend_companies(WorldState& world, const std::string& country, bool at_war) {
  auto& f = world.forces();
  std::uint32_t best = 0;
  double best_experience = -1.0;
  std::vector<std::uint32_t> own;
  for (const auto& c : f.companies()) {
    if (c.owner != country || world.market().find(c.id)) continue;
    own.push_back(c.id);
    if (c.experience > best_experience) {
      best_experience = c.experience;
      best = c.id;
    }
  }
  if (best == 0) return;
  for (const auto id : own) {
    auto* c = f.find_company(id);
    c->favored = id == best;
    if (c->path.empty() && c->strength01() < CompanyParams::k_ai_refill_strength) {
      (void)refill_company(world, id);
    }
  }
  if (!at_war) ai_start_design(world, country);
  const auto* owner = world.find_country(country);
  const double per_musd = money_per_musd(world, country);
  const auto equip = [&](std::uint32_t id, bool build) {
    double top_cost = -1.0;  // sets it has bought cost nothing to issue
    UnitKind top = UnitKind::Rifle;
    std::string top_id;
    for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
      const auto kind = static_cast<UnitKind>(k);
      // The best sets it can get that are clearly better: its own design, the
      // ordinary modern set or what it bought.
      const auto now = company_equipment(*f.find_company(id), kind);
      const EquipmentSpec* pick = nullptr;
      double pick_cost = 0.0;
      for (const auto* e : equipment_choices(world, country, kind)) {
        if (e->generation < k_generation_modern || !is_upgrade(now, *e)) continue;
        if (pick && e->attack + e->defense <= pick->attack + pick->defense) continue;
        const auto q = refit_quote(world, id, kind, e->id);
        if (q.error != ForcesError::None || (!build && q.from_stock < q.sets) ||
            !(owner->treasury > q.cost_musd * per_musd * CompanyParams::k_ai_gear_reserve)) {
          continue;
        }
        pick = e;
        pick_cost = q.cost_musd;
      }
      if (pick && pick_cost > top_cost) {
        top_cost = pick_cost;
        top = kind;
        top_id = pick->id;
      }
    }
    return top_cost >= 0.0 && refit_company(world, id, top, top_id).error == ForcesError::None;
  };
  // At war it only hands out sets it already has.
  if (equip(best, /*build=*/!at_war)) return;
  std::stable_sort(own.begin(), own.end(), [&](std::uint32_t a, std::uint32_t b) {
    return f.find_company(a)->experience > f.find_company(b)->experience;
  });
  for (const auto id : own) {
    if (id != best && equip(id, /*build=*/false)) return;  // one company a visit
  }
}

void ai_turn(WorldState& world, const std::unordered_map<std::string_view, std::size_t>& idx) {
  auto& f = world.forces();
  // A crisis whose war came some other way is over, and so is one whose
  // deadline passed while the aggressor was busy fighting someone else.
  {
    std::vector<std::pair<std::uint32_t, CrisisEnd>> ended;
    for (const auto& c : f.crises()) {
      if (world.at_war(c.aggressor, c.target)) {
        const bool attacked = std::any_of(
            f.war_goals().begin(), f.war_goals().end(), [&](const WarGoal& g) {
              return g.aggressor == c.aggressor && g.target == c.target;
            });
        ended.emplace_back(c.id, attacked ? CrisisEnd::War : CrisisEnd::TargetStruck);
      } else if (f.day() >= c.day_ends + ForcesParams::k_ai_period_days) {
        ended.emplace_back(c.id, peaceful_end(world, c));
      }
    }
    for (const auto& [id, how] : ended) close_crisis(world, id, how);
  }
  // P2d: a goal lasts only as long as its war.
  {
    auto& goals = f.war_goals();
    goals.erase(std::remove_if(goals.begin(), goals.end(),
                               [&](const WarGoal& g) { return !world.at_war(g.aggressor, g.target); }),
                goals.end());
  }
  const auto& player = world.player_country();
  const auto& map = f.map();
  const std::uint64_t day = f.day();
  for (std::size_t ci = 0; ci < world.countries().size(); ++ci) {
    if ((day + ci) % ForcesParams::k_ai_period_days != 0) continue;
    const CountryState& country = world.countries()[ci];
    if (country.id == player) continue;
    int own = 0;
    for (const auto& c : f.companies()) {
      if (c.owner == country.id) ++own;
    }
    const double per_musd = money_per_musd(world, country.id);
    // Procurement: keep a small standing force if the budget allows.
    bool at_war_any = false;
    for (const auto& other : world.countries()) {
      if (other.id != country.id && world.at_war(country.id, other.id)) {
        at_war_any = true;
        break;
      }
    }
    // P2d: the ceiling at war grows with mass, so a superpower can field more
    // than a city state.
    const int cap =
        ForcesParams::k_ai_max_companies +
        static_cast<int>(std::lround(ForcesParams::k_ai_mass_companies *
                                     (country.inertia.seeded ? country.inertia.mass : 0.0)));
    const int want =
        at_war_any
            ? std::min(cap, ForcesParams::k_ai_war_companies_base +
                                static_cast<int>(country.army_strength /
                                                 ForcesParams::k_ai_strength_per_company))
            : ForcesParams::k_ai_peace_companies;
    if (own < want) {
      UnitCounts u{};
      u[static_cast<std::size_t>(UnitKind::Rifle)] = 3;
      u[static_cast<std::size_t>(UnitKind::AntiTank)] = 1;
      const double cost = units_cost_musd(u) * per_musd;
      if (country.treasury > cost * 4.0) {
        const std::string spot = country.capital_region;
        if (!spot.empty()) (void)purchase_company(world, country.id, spot, u);
      }
    }
    ai_tend_companies(world, country.id, at_war_any);
    // Fix log item 17: supply depots behind an army at war.
    if (map && at_war_any) ai_build_depot(world, country.id);
    // Resources: develop the best affordable deposit.
    if (map && !at_war_any) {
      const CountryState& c2 = world.countries()[ci];
      double best = 0.0;
      std::string best_region;
      ResourceKind best_kind = ResourceKind::Oil;
      const double economy = gdp_musd(world, c2.id);
      for (const auto& r : world.regions()) {
        if (r.country != c2.id || r.rebelling) continue;
        const auto* g = map->find(r.id);
        if (!g) continue;
        const auto sit = f.sites().find(r.id);
        for (std::size_t k = 0; k < k_resource_kind_count; ++k) {
          const int lvl = sit == f.sites().end() ? 0 : sit->second[k];
          if (g->deposits[k] <= 0.0 || lvl >= k_max_site_level) continue;
          const auto kind = static_cast<ResourceKind>(k);
          const double cost = site_cost_musd(kind, lvl) * site_scale(*g, economy);
          const double rev = site_revenue_musd_year(kind, g->deposits[k], 1, r.infrastructure) *
                             site_scale(*g, economy);
          const double score = rev / cost;
          if (score > best && c2.treasury > cost * per_musd * 5.0) {
            best = score;
            best_region = r.id;
            best_kind = kind;
          }
        }
      }
      if (!best_region.empty() && best > 0.25) {
        (void)develop_site(world, c2.id, best_region, best_kind);
      }
    }
    // A threat against it, or against an ally it can protect (crisis.hpp).
    ai_answer_crises(world, country.id);
    // War: an AI with a reason may declare, rarely (fix log item 8).
    if (!at_war_any && map) {
      if (const auto d = ai_war_decision(world, idx, country, ci)) {
        if (ai_declare_war(world, *d)) {
          for (const auto& c : f.crises()) {
            if (c.aggressor == d->aggressor && c.target == d->target) {
              close_crisis(world, c.id, CrisisEnd::War);
              break;
            }
          }
          at_war_any = true;
        }
      }
    }
    // Rebels: send idle companies, all but one kept at the capital, at the
    // largest rebel force on the country's own ground.
    {
      std::string target;
      int strongest = 0;
      for (const auto& r : world.regions()) {
        if (r.country != country.id) continue;
        const int troops = rebel_troops(f, r);
        if (troops > strongest) {
          strongest = troops;
          target = r.id;
        }
      }
      if (!target.empty()) {
        bool kept_one = false;
        for (auto& c : f.companies()) {
          if (c.owner != country.id || c.engagement != 0 || c.training_days > 0 ||
              !c.path.empty() || c.fleet != 0 || c.region == target) {
            continue;
          }
          if (!kept_one && c.region == country.capital_region) {
            kept_one = true;
            continue;
          }
          (void)order_move(world, c.id, target);
        }
      }
    }
    // War: send idle companies at the weakest enemy border region.
    if (at_war_any && map) {
      std::string target;
      int weakest = std::numeric_limits<int>::max();
      for (const auto& r : world.regions()) {
        if (r.country != country.id) continue;
        const auto* g = map->find(r.id);
        if (!g) continue;
        for (const auto n : g->neighbors) {
          const auto it = idx.find(map->regions[n].id);
          if (it == idx.end()) continue;
          const auto& nr = world.regions()[it->second];
          if (!world.at_war(country.id, nr.country)) continue;
          int defenders = garrison_troops(world, nr);
          for (const auto& c : f.companies()) {
            if (c.region == nr.id && c.owner == nr.country) defenders += c.troops;
          }
          if (defenders < weakest) {
            weakest = defenders;
            target = nr.id;
          }
        }
      }
      if (!target.empty()) {
        bool kept_one = false;
        for (auto& c : f.companies()) {
          if (c.owner != country.id || c.engagement != 0 || c.training_days > 0 ||
              !c.path.empty() || c.fleet != 0) {
            continue;
          }
          if (!kept_one && c.region == country.capital_region) {
            kept_one = true;
            continue;
          }
          (void)order_move(world, c.id, target);
        }
      }
      if (target.empty()) ai_naval_turn(world, country.id);
      // Sue for peace once the capital has fallen.
      const auto* cap = region_by_id(world, country.capital_region);
      if (cap && cap->country != country.id) {
        for (const auto& other : world.countries()) {
          if (other.id != country.id && world.at_war(country.id, other.id) && other.id != player) {
            (void)apply_settlement(world, other.id, country.id,
                                   settlement_terms(world, other.id, country.id));
          }
        }
      }
      // P2d: two AI countries make peace when either is exhausted or the
      // aggressor holds its goal (D-021 reopened); the old one-year timer is
      // now a three-year safety stop.
      for (const auto& d : f.war_declarations()) {
        if ((d.aggressor != country.id && d.target != country.id) || d.aggressor == player ||
            d.target == player || !world.at_war(d.aggressor, d.target)) {
          continue;
        }
        const auto* a = world.find_country(d.aggressor);
        const auto* t = world.find_country(d.target);
        const bool tired =
            (a && (a->inertia.war_exhaustion >= ForcesParams::k_peace_exhaustion ||
                   war_support(world, a->id) < WarSupportParams::k_peace)) ||
            (t && (t->inertia.war_exhaustion >= ForcesParams::k_peace_exhaustion ||
                   war_support(world, t->id) < WarSupportParams::k_peace));
        const bool won = goal_achieved(world, d.aggressor, d.target);
        if (tired || won || day >= d.day + ForcesParams::k_ai_war_exhaustion_days) {
          (void)apply_settlement(world, d.aggressor, d.target,
                                 settlement_terms(world, d.aggressor, d.target));
        }
      }
    }
  }
}

void send_strays_home(WorldState& world,
                      const std::unordered_map<std::string_view, std::size_t>& idx) {
  for (auto& c : world.forces().companies()) {
    if (c.engagement != 0 || !c.path.empty() || c.region.empty()) continue;
    const auto it = idx.find(c.region);
    if (it == idx.end()) continue;
    const auto& owner = world.regions()[it->second].country;
    if (owner == c.owner || world.allied(c.owner, owner) || world.at_war(c.owner, owner)) {
      continue;
    }
    const auto home = retreat_target(world, c);
    if (!home.empty()) {
      c.region = home; // withdrawn at peace
      c.order = CompanyOrder::Hold;
    } else if (const auto* country = world.find_country(c.owner)) {
      if (!country->capital_region.empty()) c.region = country->capital_region;
    }
  }
}

} // namespace

// ---------------------------------------------------------------- war

bool ai_declare_war(WorldState& world, const WarDeclaration& d) {
  if (!world.set_war(d.aggressor, d.target, true)) return false;
  auto& f = world.forces();
  f.war_goals().push_back(war_goal_for(world, region_index(world), d));
  auto& decl = f.war_declarations();
  decl.push_back(d);
  if (decl.size() > ForcesParams::k_war_declaration_keep) decl.erase(decl.begin());
  return true;
}

bool declare_war(WorldState& world, std::string_view from, std::string_view to) {
  const auto* a = world.find_country(from);
  const auto* b = world.find_country(to);
  if (!a || !b || a == b || world.at_war(a->id, b->id)) return false;
  WarGoal goal;
  goal.aggressor = a->id;
  goal.target = b->id;
  goal.day = world.forces().day();
  if (!world.set_war(a->id, b->id, true)) return false;
  world.forces().war_goals().push_back(std::move(goal));
  return true;
}

void apply_forces_day(WorldState& world) noexcept {
  auto& f = world.forces();
  f.set_counters(f.next_company_id(), f.next_engagement_id(), f.day() + 1);
  advance_designs(world);
  sweep_occupations(world);
  if (f.companies().empty() && f.sites().empty() && f.engagements().empty() && f.depots().empty() &&
      f.fleets().empty()) {
    f.summaries().clear();
    return;
  }
  try {
    seed_starting_fleets(world); // a save from before there were ships
    const auto idx = region_index(world);
    // Population per country for money conversion, and GDP (as national_gdp)
    // for the size of its resource sites.
    std::unordered_map<std::string, double> pop;
    std::unordered_map<std::string, double> gdp;
    for (const auto& r : world.regions()) {
      pop[r.country] += r.population > 0.0 ? r.population : 0.0;
      if (!r.rebelling) gdp[r.country] += r.gdp;
    }
    auto& sums = f.summaries();
    sums.clear();

    // P2d: how fast each country's wounded return (national healthcare,
    // population-weighted, and Universal Healthcare).
    std::unordered_map<std::string, double> health_sum;
    std::unordered_map<std::string, double> school_sum;
    for (const auto& r : world.regions()) {
      school_sum[r.country] += (r.population > 0.0 ? r.population : 0.0) * clamp01(r.education);
      health_sum[r.country] += (r.population > 0.0 ? r.population : 0.0) * clamp01(r.healthcare);
    }
    const auto return_scale = [&](const std::string& owner) {
      const double p = pop[owner];
      const double health = p > 0.0 ? health_sum[owner] / p : EconomyParams::k_default_healthcare;
      double scale = 0.5 + health;
      if (const auto* oc = world.find_country(owner)) {
        if (is_adopted(oc->government, "universal_healthcare")) {
          scale *= ForcesParams::k_universal_healthcare_heal;
        }
      }
      return scale;
    };

    // Fix log item 17: each owner's supply network, traced once a day.
    std::unordered_map<std::string, SupplyMap> supply;
    std::optional<SupplyIndex> supply_index;
    const auto supply_at = [&](const Company& c) {
      if (!f.map()) return 1.0;
      auto it = supply.find(c.owner);
      if (it == supply.end()) {
        if (!supply_index) supply_index.emplace(world);
        it = supply.emplace(c.owner, trace_supply(world, *supply_index, c.owner)).first;
      }
      return it->second.at(*f.map(), c.region);
    };
    std::unordered_map<std::string, bool> owner_at_war;
    const auto at_war_any = [&](const std::string& owner) {
      const auto it = owner_at_war.find(owner);
      if (it != owner_at_war.end()) return it->second;
      return owner_at_war.emplace(owner, world.at_war_with_anyone(owner)).first->second;
    };

    // Fix log item 19: national Food and Energy each owner's armies live on,
    // summed once; what the companies eat and burn is drawn after the loop.
    struct Goods {
      double food{0.0};
      double energy{0.0};
      double food_reference{0.0};
      double food_need{0.0};
      double fuel_need{0.0};
    };
    std::unordered_map<std::string, Goods> goods;
    for (const auto& c : f.companies()) goods.try_emplace(c.owner);
    for (const auto& r : world.regions()) {
      const auto it = goods.find(r.country);
      if (it == goods.end()) continue;
      it->second.food += std::max(0.0, r.food);
      it->second.energy += std::max(0.0, r.energy);
      it->second.food_reference += army_reference_stock(r, &RegionState::food);
    }
    const auto fed = [&](const Goods& g) {
      if (!(g.food_reference > 0.0)) return 1.0;
      return clamp01(g.food / (ForcesParams::k_army_short_coverage * g.food_reference));
    };

    // D-055: each country trains only so much a day, shared among its
    // companies. Counted once per owner.
    struct Drill {
      TrainingOutlook outlook;
      int companies{0};
      int favored{0};
    };
    std::unordered_map<std::string, Drill> drills;
    for (const auto& c : f.companies()) {
      auto [it, fresh] = drills.try_emplace(c.owner);
      if (fresh) {
        if (const auto* oc = world.find_country(c.owner)) {
          const double p = pop[c.owner];
          it->second.outlook = training_outlook(
              *oc, p > 0.0 ? school_sum[c.owner] / p : EconomyParams::k_default_education);
        }
      }
      ++it->second.companies;
      if (c.favored) ++it->second.favored;
    }

    // Training, supply, morale, upkeep.
    for (auto& c : f.companies()) {
      if (c.training_days > 0) --c.training_days;
      auto& g = goods[c.owner];
      g.food_need += c.troops * ForcesParams::k_food_per_soldier_day;
      if (c.vehicles > 0 && (c.engagement != 0 || !c.path.empty() || c.site_moving)) {
        g.fuel_need += c.vehicles * (c.engagement != 0 ? ForcesParams::k_fuel_per_vehicle_combat
                                                       : ForcesParams::k_fuel_per_vehicle_march);
      }
      // Hungry troops count as under-supplied.
      const double sup = std::min(supply_at(c), fed(g));
      const bool rear = !at_front(world, idx, c) && sup >= ForcesParams::k_refit_supply;
      heal_wounded(c, return_scale(c.owner) * sup, rear);
      if (rear && c.engagement == 0) {
        refit_vehicles(world, c, at_war_any(c.owner));
        // Drill, up to what training alone can teach.
        const auto& d = drills[c.owner];
        if (c.path.empty() && c.experience < d.outlook.ceiling) {
          c.experience = std::min(d.outlook.ceiling,
                                  c.experience + d.outlook.per_day *
                                                     training_share(c.favored, d.companies, d.favored));
        }
      }
      if (sup < ForcesParams::k_attrition_supply && c.troops > 0 &&
          (f.day() + c.id) % ForcesParams::k_attrition_period_days == 0) {
        // Out of supply: men fall out sick or hurt, counted every few days so
        // a small company loses whole men.
        const int out = std::min(
            c.troops, static_cast<int>(std::lround(c.troops * ForcesParams::k_supply_attrition_per_day *
                                                   ForcesParams::k_attrition_period_days * (1.0 - sup))));
        c.troops -= out;
        c.wounded += out;
      }
      if (c.engagement == 0) {
        const auto tier = company_tier(c);
        const double pride = tier == CompanyTier::Elite     ? 2.0 * CompanyParams::k_veteran_morale
                             : tier == CompanyTier::Veteran ? CompanyParams::k_veteran_morale
                                                            : 0.0;
        const double rest = (ForcesParams::k_rest_morale + pride) *
                            (1.0 - ForcesParams::k_supply_morale * (1.0 - sup));
        c.morale += (rest - c.morale) * ForcesParams::k_morale_recovery;
        if (c.order == CompanyOrder::Retreat && c.path.empty()) c.order = CompanyOrder::Hold;
      }
      const double upkeep = company_upkeep_musd_year(c);
      auto& s = sums[c.owner];
      s.companies += 1;
      s.troops += c.troops;
      s.vehicles += c.vehicles;
      s.upkeep_musd_year += upkeep;
    }
    // Draw the food and fuel, from each owner's regions in proportion to
    // their stocks.
    for (auto& r : world.regions()) {
      const auto it = goods.find(r.country);
      if (it == goods.end()) continue;
      const auto& g = it->second;
      if (g.food > 0.0 && r.food > 0.0) {
        r.food -= r.food * std::min(1.0, g.food_need / g.food);
      }
      if (g.energy > 0.0 && r.energy > 0.0) {
        r.energy -= r.energy * std::min(1.0, g.fuel_need / g.energy);
      }
    }

    // Depots cost their holder upkeep.
    for (const auto& d : f.depots()) {
      const auto it = idx.find(d);
      if (it == idx.end()) continue;
      const auto& holder = world.regions()[it->second].country;
      if (!holder.empty()) sums[holder].upkeep_musd_year += ForcesParams::k_depot_upkeep_musd_year;
    }
    // And so do ships.
    for (const auto& fleet : f.fleets()) {
      if (fleet.building()) continue;
      auto& s = sums[fleet.owner];
      s.ships += ship_count(fleet);
      s.upkeep_musd_year += fleet_upkeep_musd_year(fleet);
    }
    for (auto& [owner, s] : sums) {
      const double m = money_per_musd_for_pop(pop[owner]) * s.upkeep_musd_year / 365.0;
      if (auto* c = world.find_country(owner)) {
        c->treasury -= m;
        s.last_upkeep = m;
      }
    }

    // Resource income goes to whoever owns the region today.
    if (const auto& map = f.map()) {
      for (const auto& [rid, levels] : f.sites()) {
        const auto it = idx.find(rid);
        if (it == idx.end()) continue;
        const RegionState& r = world.regions()[it->second];
        if (r.rebelling) continue;
        const auto* g = map->find(rid);
        if (!g) continue;
        double musd = 0.0;
        for (std::size_t k = 0; k < k_resource_kind_count; ++k) {
          musd += site_revenue_musd_year(static_cast<ResourceKind>(k), g->deposits[k], levels[k],
                                         r.infrastructure) *
                  site_scale(*g, gdp[r.country] / money_per_musd_for_pop(pop[r.country]));
        }
        if (musd <= 0.0) continue;
        auto& s = sums[r.country];
        s.resource_revenue_musd_year += musd;
        const double m = money_per_musd_for_pop(pop[r.country]) * musd / 365.0;
        if (auto* c = world.find_country(r.country)) {
          c->treasury += m;
          s.last_resource_income += m;
        }
      }
    }

    // A bill larger than the cash left is borrowed in the morning, so the army
    // is paid. Only when lenders are cutting the budget do they cut this too.
    for (auto& [owner, s] : sums) {
      auto* c = world.find_country(owner);
      if (!c || c->treasury >= 0.0 || s.last_upkeep <= 0.0) continue;
      const double unpaid = (1.0 - lender_share(*c)) * std::min(-c->treasury, s.last_upkeep);
      if (unpaid <= 0.0) continue;
      c->treasury += unpaid;
      s.unpaid01 = unpaid / s.last_upkeep;
      s.last_upkeep -= unpaid;
      for (auto& co : f.companies()) {
        if (co.owner == owner) co.morale = clamp01(co.morale - ForcesParams::k_unpaid_morale * s.unpaid01);
      }
    }

    march(world, idx);
    apply_naval_day(world);
    send_strays_home(world, idx);
    detect_contact(world, idx);

    // Resolve what does not wait for the player.
    std::vector<std::uint32_t> ready;
    for (const auto& e : f.engagements()) {
      if (!e.awaiting_player) ready.push_back(e.id);
    }
    for (const auto id : ready) (void)auto_resolve_pending(world, id);

    ai_turn(world, idx);
    remove_dead_companies(world);
    apply_war_support_day(world);
  } catch (...) {
    // Allocation failure: skip the forces day rather than abort the sim.
  }
}

} // namespace gsg
