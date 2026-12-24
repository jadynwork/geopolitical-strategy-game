#include "gsg/sim/equipment.hpp"

#include "forces_detail.hpp"
#include "gsg/sim/company_quality.hpp"
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/market.hpp"
#include "gsg/sim/rules.hpp"
#include "gsg/sim/vehicle_design.hpp"
#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace gsg {

namespace {

constexpr int k_no_limit = std::numeric_limits<int>::max() / 4;

[[nodiscard]] std::size_t at(UnitKind kind) noexcept { return static_cast<std::size_t>(kind); }

[[nodiscard]] const ArsenalEntry* entry(const WorldState& w, std::string_view country,
                                        std::string_view id) noexcept {
  const auto& all = w.forces().arsenals();
  const auto c = all.find(country);
  if (c == all.end()) return nullptr;
  const auto e = c->second.find(id);
  return e == c->second.end() ? nullptr : &e->second;
}

/// Whose company this is: a hired one still belongs to its own country.
[[nodiscard]] std::string_view home_of(const WorldState& w, const Company& c) noexcept {
  const auto* h = w.market().find(c.id);
  return h ? std::string_view(h->home) : std::string_view(c.owner);
}

/// Sets of `id` the owner's companies use, at home or lent out.
[[nodiscard]] int issued(const WorldState& w, std::string_view country, const EquipmentSpec& s) noexcept {
  int n = 0;
  for (const auto& c : w.forces().companies()) {
    if (c.units[at(s.unit)] > 0 && home_of(w, c) == country && company_equipment(c, s.unit).id == s.id) {
      n += c.units[at(s.unit)];
    }
  }
  return n;
}

/// Modern sets its own industry supports, licences aside.
[[nodiscard]] int own_capacity(const WorldState& w, std::string_view country) noexcept {
  const auto* c = w.find_country(country);
  if (!c || !c->inertia.seeded) return 0;
  const auto& n = c->inertia;
  return static_cast<int>(std::floor(CompanyParams::k_modern_sets * n.industrial_depth * n.mass * n.mass));
}

/// Sets of `s` it built itself and still has.
[[nodiscard]] int built_of(const WorldState& w, std::string_view country, const EquipmentSpec& s) noexcept {
  const auto* own = entry(w, country, s.id);
  return std::max(0, equipment_held(w, country, s.id) - (own ? own->bought : 0));
}

/// Calls `f` for every modern type the country can have built.
template <typename F>
void each_modern(const WorldState& w, std::string_view country, F&& f) {
  for (const auto& e : equipment_catalogue()) {
    if (e.generation >= k_generation_modern) f(e);
  }
  // Its own designs, and foreign ones built under licence.
  for (const auto& d : w.forces().designs()) {
    if (d.owner != country && !has_licence(w, country, d.id)) continue;
    const auto* e = find_design_spec(d.id);
    if (e && e->generation >= k_generation_modern) f(*e);
  }
}

/// Sets a licence for `s` still allows on top of the country's industry.
[[nodiscard]] int licence_free(const WorldState& w, std::string_view country, const EquipmentSpec& s) noexcept {
  return has_licence(w, country, s.id)
             ? std::max(0, static_cast<int>(CompanyParams::k_licence_sets) - built_of(w, country, s))
             : 0;
}

/// Modern sets its own industry still has room for.
[[nodiscard]] int industry_free(const WorldState& w, std::string_view country) noexcept {
  int used = 0;
  each_modern(w, country, [&](const EquipmentSpec& e) {
    const int licensed = has_licence(w, country, e.id) ? static_cast<int>(CompanyParams::k_licence_sets) : 0;
    used += std::max(0, built_of(w, country, e) - licensed);
  });
  return std::max(0, own_capacity(w, country) - used);
}

[[nodiscard]] int refit_days(const EquipmentSpec& s) noexcept {
  return std::max(1, static_cast<int>(std::lround(s.build_days * CompanyParams::k_refit_days)));
}

} // namespace

const EquipmentSpec* find_equipment(std::string_view id) noexcept {
  for (const auto& e : equipment_catalogue()) {
    if (e.id == id) return &e;
  }
  return find_design_spec(id);
}

std::vector<const EquipmentSpec*> equipment_choices(const WorldState& w, std::string_view country, UnitKind kind) {
  std::vector<const EquipmentSpec*> out;
  const auto add = [&](const EquipmentSpec* e) {
    if (e && e->unit == kind && std::find(out.begin(), out.end(), e) == out.end()) out.push_back(e);
  };
  for (const auto& e : equipment_catalogue()) {
    if (e.maker.empty() || e.maker == country) add(&e);
  }
  for (const auto& d : w.forces().designs()) {
    if (d.owner == country && design_ready(w, d.id)) add(find_equipment(d.id));
  }
  if (const auto it = w.forces().licences().find(country); it != w.forces().licences().end()) {
    for (const auto& id : it->second) add(find_equipment(id));
  }
  if (const auto it = w.forces().arsenals().find(country); it != w.forces().arsenals().end()) {
    for (const auto& [id, sets] : it->second) {
      if (sets.sets > 0 || sets.bought > 0) add(find_equipment(id));
    }
  }
  std::stable_sort(out.begin(), out.end(), [](const auto* a, const auto* b) { return a->generation < b->generation; });
  return out;
}

const EquipmentSpec& standard_equipment(UnitKind kind) noexcept {
  return equipment_of(kind, k_generation_standard);
}

const EquipmentSpec& equipment_of(UnitKind kind, int generation) noexcept {
  const EquipmentSpec* standard = nullptr;
  for (const auto& e : equipment_catalogue()) {
    if (e.unit != kind || !e.maker.empty()) continue;
    if (e.generation == generation) return e;
    if (e.generation == k_generation_standard) standard = &e;
  }
  return standard ? *standard : equipment_catalogue().front();
}

double equipment_set_cost_musd(const EquipmentSpec& s) noexcept {
  const double men = unit_spec(s.unit).troops * CompanyParams::k_recruit_musd;
  return std::max(0.1 * s.cost_musd, s.cost_musd - men);
}

bool is_upgrade(const EquipmentSpec& now, const EquipmentSpec& next) noexcept {
  return next.attack + next.defense >= (1.0 + CompanyParams::k_ai_upgrade) * (now.attack + now.defense);
}

// ---------------------------------------------------------------- arsenal

int arsenal_sets(const WorldState& w, std::string_view country, std::string_view id) noexcept {
  const auto* e = entry(w, country, id);
  return e ? e->sets : 0;
}

int equipment_held(const WorldState& w, std::string_view country, std::string_view id) noexcept {
  const auto* s = find_equipment(id);
  return arsenal_sets(w, country, id) + (s ? issued(w, country, *s) : 0);
}

bool add_to_arsenal(WorldState& w, std::string_view country, std::string_view id, int sets, bool bought) {
  if (sets <= 0 || !find_equipment(id) || !w.find_country(country)) return false;
  auto& e = w.forces().arsenals()[std::string(country)][std::string(id)];
  e.sets += sets;
  if (bought) e.bought += sets;
  return true;
}

bool take_from_arsenal(WorldState& w, std::string_view country, std::string_view id, int sets) {
  if (sets <= 0 || arsenal_sets(w, country, id) < sets) return false;
  w.forces().arsenals().find(country)->second.find(id)->second.sets -= sets;
  settle_arsenal(w, country);
  return true;
}

void settle_arsenal(WorldState& w, std::string_view country) {
  auto& all = w.forces().arsenals();
  const auto c = all.find(country);
  if (c == all.end()) return;
  for (auto it = c->second.begin(); it != c->second.end();) {
    auto& e = it->second;
    e.bought = std::clamp(e.bought, 0, equipment_held(w, country, it->first));
    it = e.sets <= 0 && e.bought <= 0 ? c->second.erase(it) : std::next(it);
  }
  if (c->second.empty()) all.erase(c);
}

// ------------------------------------------------------------- production

bool has_licence(const WorldState& w, std::string_view country, std::string_view id) noexcept {
  const auto& all = w.forces().licences();
  const auto it = all.find(country);
  return it != all.end() && it->second.find(id) != it->second.end();
}

bool grant_licence(WorldState& w, std::string_view country, std::string_view id) {
  if (!find_equipment(id) || !w.find_country(country)) return false;
  w.forces().licences()[std::string(country)].insert(std::string(id));
  return true;
}

bool can_make(const WorldState& w, std::string_view country, const EquipmentSpec& s) {
  if (has_licence(w, country, s.id)) return true;
  if (!s.maker.empty() && s.maker != country) return false;
  if (find_design_spec(s.id) && !design_ready(w, s.id)) return false;
  return s.generation < k_generation_modern || own_capacity(w, country) > 0;
}

bool can_make(const WorldState& w, std::string_view country, std::string_view id) {
  const auto* s = find_equipment(id);
  return s && can_make(w, country, *s);
}

int modern_capacity(const WorldState& w, std::string_view country) noexcept {
  if (!w.find_country(country)) return 0;
  int sets = own_capacity(w, country);
  const auto& all = w.forces().licences();
  if (const auto it = all.find(country); it != all.end()) {
    for (const auto& id : it->second) {
      const auto* s = find_equipment(id);
      if (s && s->generation >= k_generation_modern) sets += static_cast<int>(CompanyParams::k_licence_sets);
    }
  }
  return sets;
}

int modern_built(const WorldState& w, std::string_view country) noexcept {
  int n = 0;
  each_modern(w, country, [&](const EquipmentSpec& e) { n += built_of(w, country, e); });
  return n;
}

int sets_buildable(const WorldState& w, std::string_view country, const EquipmentSpec& s) {
  if (!can_make(w, country, s)) return 0;
  if (s.generation < k_generation_modern) return k_no_limit;
  return licence_free(w, country, s) + industry_free(w, country);
}

double equipment_parts01(const WorldState& world, std::string_view owner,
                         std::string_view id) noexcept {
  return parts_supply(world, owner, id);
}

// ---------------------------------------------------------------- company

const EquipmentSpec& chosen_equipment(const GearChoice& gear, UnitKind kind) noexcept {
  const auto& id = gear[at(kind)];
  if (!id.empty()) {
    const auto* s = find_equipment(id);
    if (s && s->unit == kind) return *s;
  }
  return standard_equipment(kind);
}

const EquipmentSpec& company_equipment(const Company& c, UnitKind kind) noexcept {
  return chosen_equipment(c.gear, kind);
}

GearChoice gear_of_generation(int generation) {
  GearChoice g;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    const auto kind = static_cast<UnitKind>(k);
    const auto& e = equipment_of(kind, generation);
    if (e.generation != k_generation_standard) g[k] = e.id;
  }
  return g;
}

namespace {

template <typename F>
[[nodiscard]] double sum_units(const Company& c, F&& value) noexcept {
  double total = 0.0;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    if (c.units[k] > 0) total += c.units[k] * value(company_equipment(c, static_cast<UnitKind>(k)));
  }
  return total;
}

} // namespace

double company_attack(const WorldState& w, const Company& c) noexcept {
  return sum_units(c, [&](const EquipmentSpec& e) {
    return e.attack * equipment_parts01(w, c.owner, e.id);
  });
}

double company_defense(const WorldState& w, const Company& c) noexcept {
  return sum_units(c, [&](const EquipmentSpec& e) {
    return e.defense * equipment_parts01(w, c.owner, e.id);
  });
}

double company_upkeep_musd_year(const Company& c) noexcept {
  return sum_units(c, [](const EquipmentSpec& e) { return e.upkeep_musd_year; });
}

double company_road_speed(const Company& c) noexcept {
  double speed = 0.0;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    if (c.units[k] == 0) continue;
    const double s = company_equipment(c, static_cast<UnitKind>(k)).speed_km_day;
    speed = speed > 0.0 ? std::min(speed, s) : s;
  }
  return speed > 0.0 ? speed : standard_equipment(UnitKind::Rifle).speed_km_day;
}

double company_gear_quality(const WorldState& w, const Company& c) noexcept {
  const double standard = sum_units(c, [](const EquipmentSpec& e) {
    const auto& s = standard_equipment(e.unit);
    return s.attack + s.defense;
  });
  if (!(standard > 0.0)) return 1.0;
  const double own = company_attack(w, c) + company_defense(w, c);
  // Square root: in a battle better gear raises aim and armour together, so
  // twice the firepower on paper is not twice the soldier.
  return std::clamp(std::sqrt(own / standard), 0.5, 1.5);
}

// ------------------------------------------------------------------ refit

RefitQuote refit_quote(const WorldState& w, std::uint32_t company, UnitKind kind, std::string_view id,
                       bool take) {
  RefitQuote q;
  const auto* c = w.forces().find_company(company);
  if (q.error = detail::check_refit(w, c); q.error != ForcesError::None) return q;
  const auto* next = find_equipment(id);
  if (!next || next->unit != kind) {
    q.error = ForcesError::UnknownEquipment;
    return q;
  }
  q.sets = c->units[at(kind)];
  if (q.sets == 0) {
    q.error = ForcesError::NoUnits;
    return q;
  }
  const auto& old = company_equipment(*c, kind);
  if (old.id == next->id) {
    q.error = ForcesError::SameEquipment;
    return q;
  }
  q.days = refit_days(*next);
  const int stock = arsenal_sets(w, c->owner, next->id);
  q.from_stock = std::min(q.sets, stock);
  const int build = q.sets - q.from_stock;
  if (build <= sets_buildable(w, c->owner, *next)) {
    q.cost_musd = build * equipment_set_cost_musd(*next);
  } else {
    // Take them from the company that will miss them least.
    const Company* donor = nullptr;
    if (take) {
      const auto before = [](const Company& a, const Company& b) {
        if (a.favored != b.favored) return b.favored;
        return a.experience != b.experience ? a.experience < b.experience : a.id < b.id;
      };
      for (const auto& d : w.forces().companies()) {
        if (d.owner != c->owner || d.id == c->id || d.units[at(kind)] < build ||
            company_equipment(d, kind).id != next->id ||
            detail::check_refit(w, &d) != ForcesError::None) {
          continue;
        }
        if (!donor || before(d, *donor)) donor = &d;
      }
    }
    // It gets this company's old sets, and new ones of the kind for the rest.
    const int short_of =
        donor ? std::max(0, donor->units[at(kind)] - q.sets - arsenal_sets(w, c->owner, old.id)) : 0;
    if (!donor || short_of > sets_buildable(w, c->owner, old)) {
      q.error = ForcesError::NoEquipment;
      return q;
    }
    q.donor = donor->id;
    q.cost_musd = short_of * equipment_set_cost_musd(old);
  }
  const auto* owner = w.find_country(c->owner);
  if (!owner || owner->treasury < q.cost_musd * money_per_musd(w, c->owner)) {
    q.error = ForcesError::NotEnoughMoney;
  }
  return q;
}

PurchaseResult refit_company(WorldState& w, std::uint32_t company, UnitKind kind, std::string_view id,
                             bool take) {
  PurchaseResult res;
  const auto q = refit_quote(w, company, kind, id, take);
  res.error = q.error;
  if (q.error == ForcesError::NotEnoughMoney || q.error == ForcesError::None) {
    if (const auto* c = w.forces().find_company(company)) {
      res.cost_money = q.cost_musd * money_per_musd(w, c->owner);
    }
  }
  if (q.error != ForcesError::None) return res;
  auto& c = *w.forces().find_company(company);
  const std::string owner = c.owner;
  const std::string next = find_equipment(id)->id;
  const std::string old = company_equipment(c, kind).id;
  const auto k = at(kind);
  auto& depot = w.forces().arsenals()[owner];
  auto issue = [&](Company& to, const std::string& what, int days) {
    // Sets come from the depots; what they lack is built.
    auto& e = depot[what];
    e.sets = std::max(0, e.sets - static_cast<int>(to.units[k]));
    to.gear[k] = what == standard_equipment(kind).id ? std::string{} : what;
    to.training_days = std::max(to.training_days, static_cast<std::uint32_t>(days));
  };
  depot[old].sets += c.units[k];
  Company* donor = q.donor ? w.forces().find_company(q.donor) : nullptr;
  if (donor) depot[next].sets += donor->units[k];
  issue(c, next, q.days);
  if (donor) issue(*donor, old, refit_days(*find_equipment(old)));
  w.find_country(owner)->treasury -= res.cost_money;
  settle_arsenal(w, owner);
  res.company = company;
  return res;
}

// ------------------------------------------------------------------ raise

RaiseQuote raise_quote(const WorldState& w, std::string_view country, const UnitCounts& units,
                       const GearChoice& gear) {
  RaiseQuote q;
  int modern = 0;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    if (units[k] == 0) continue;
    const auto kind = static_cast<UnitKind>(k);
    if (!gear[k].empty()) {
      const auto* wanted = find_equipment(gear[k]);
      if (!wanted || wanted->unit != kind) {
        q.error = ForcesError::UnknownEquipment;
        return q;
      }
    }
    const auto& e = chosen_equipment(gear, kind);
    const int stock = std::min<int>(units[k], arsenal_sets(w, country, e.id));
    const int build = units[k] - stock;
    q.cost_musd += build * e.cost_musd + stock * (e.cost_musd - equipment_set_cost_musd(e));
    q.days = std::max(q.days, e.build_days);
    if (build == 0) continue;
    if (!can_make(w, country, e)) q.error = ForcesError::NoEquipment;
    if (e.generation >= k_generation_modern) modern += std::max(0, build - licence_free(w, country, e));
  }
  if (modern > 0 && modern > industry_free(w, country)) q.error = ForcesError::NoEquipment;
  return q;
}

void draw_sets(WorldState& w, std::string_view country, const UnitCounts& units, const GearChoice& gear) {
  auto& all = w.forces().arsenals();
  const auto depot = all.find(country);
  if (depot == all.end()) return;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    if (units[k] == 0) continue;
    const auto e = depot->second.find(chosen_equipment(gear, static_cast<UnitKind>(k)).id);
    if (e != depot->second.end()) e->second.sets = std::max(0, e->second.sets - static_cast<int>(units[k]));
  }
}

} // namespace gsg
