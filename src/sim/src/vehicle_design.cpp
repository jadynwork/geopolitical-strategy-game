#include "gsg/sim/vehicle_design.hpp"

#include "gsg/sim/company_quality.hpp"
#include "gsg/sim/rules.hpp"
#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <optional>

namespace gsg {

namespace {

using P = DesignParams;

[[nodiscard]] std::size_t at(UnitKind kind) noexcept { return static_cast<std::size_t>(kind); }

/// Unit names inside ids, in UnitKind order.
constexpr std::array<std::string_view, k_unit_kind_count> k_unit_ids{"rifle", "mechanized", "tank",
                                                                     "recon", "artillery",  "anti_tank"};

/// Names by what the design is best at: firepower, armor, speed, nothing.
constexpr std::array<std::array<std::string_view, 4>, k_unit_kind_count> k_names{{
    {"Rifle", "Rifle", "Rifle", "Rifle"},
    {"Viper", "Rampart", "Dart", "Warden"},
    {"Hammer", "Bastion", "Lynx", "Sabre"},
    {"Falcon", "Badger", "Swift", "Ranger"},
    {"Thunder", "Citadel", "Gale", "Mortar"},
    {"Lance", "Lance", "Lance", "Lance"},
}};

[[nodiscard]] bool valid(const DesignChoice& c) noexcept {
  const auto trait = [](int v) { return v >= 1 && v <= k_design_trait_max; };
  return can_design(c.unit) && c.generation >= k_generation_basic && c.generation <= k_generation_next &&
         trait(c.firepower) && trait(c.armor) && trait(c.speed);
}

[[nodiscard]] std::string id_of(std::string_view owner, const DesignChoice& c, int serial) {
  std::string id(owner);
  id += ':';
  id += k_unit_ids[at(c.unit)];
  id += ':' + std::to_string(c.generation) + ':' + std::to_string(100 * c.firepower + 10 * c.armor + c.speed) + ':' +
        std::to_string(serial);
  return id;
}

struct Parsed {
  std::string owner;
  DesignChoice choice;
  int serial{0};
};

/// "USA:tank:4:532:1", read from the right: an owner's id may hold anything.
[[nodiscard]] std::optional<Parsed> parse(std::string_view id) {
  std::array<std::string_view, 4> part; // unit, generation, traits, serial
  for (std::size_t i = part.size(); i-- > 0;) {
    const auto colon = id.rfind(':');
    if (colon == std::string_view::npos) return std::nullopt;
    part[i] = id.substr(colon + 1);
    id = id.substr(0, colon);
  }
  const auto whole = [](std::string_view s, int& out) {
    const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size();
  };
  Parsed p;
  p.owner = id;
  const auto unit = std::find(k_unit_ids.begin(), k_unit_ids.end(), part[0]);
  int traits = 0;
  if (p.owner.empty() || unit == k_unit_ids.end() || !whole(part[1], p.choice.generation) ||
      !whole(part[2], traits) || !whole(part[3], p.serial) || p.serial < 1) {
    return std::nullopt;
  }
  p.choice.unit = static_cast<UnitKind>(unit - k_unit_ids.begin());
  p.choice.firepower = traits / 100;
  p.choice.armor = traits / 10 % 10;
  p.choice.speed = traits % 10;
  if (!valid(p.choice)) return std::nullopt;
  return p;
}

[[nodiscard]] double set_cost(const DesignChoice& c) {
  return equipment_set_cost_musd(design_spec("", c, 1));
}

[[nodiscard]] double develop_days(int generation) noexcept {
  return P::k_develop_days * generation / k_generation_modern;
}

/// Progress a day: twice as fast at full research spending as without any.
[[nodiscard]] double develop_pace(const CountryState& c) noexcept {
  return 0.5 + 0.5 * std::clamp(c.research_spending, 0.0, 1.0);
}

} // namespace

bool can_design(UnitKind kind) noexcept {
  return at(kind) < k_unit_kind_count && unit_spec(kind).vehicles > 0;
}

std::string_view generation_name(int generation) noexcept {
  switch (generation) {
  case k_generation_basic: return "Basic";
  case k_generation_standard: return "Standard";
  case k_generation_modern: return "Modern";
  default: return "Next-gen";
  }
}

EquipmentSpec design_spec(std::string_view owner, const DesignChoice& c, int serial) {
  const bool next = c.generation >= k_generation_next;
  const auto& base = equipment_of(c.unit, std::min(c.generation, k_generation_modern));
  const double power = next ? P::k_next_power : 1.0;
  const int extra = c.points() - 3 * k_design_ordinary;
  const double price = (next ? P::k_next_price : 1.0) *
                       std::max(0.1, 1.0 + (extra > 0 ? P::k_price_step : P::k_saving_step) * extra);
  const auto trait = [](int points, double step) {
    return std::max(0.1, 1.0 + step * (points - k_design_ordinary));
  };
  EquipmentSpec s;
  s.id = id_of(owner, c, serial);
  s.unit = c.unit;
  s.generation = c.generation;
  s.cost_musd = base.cost_musd * price;
  s.upkeep_musd_year = base.upkeep_musd_year * price;
  s.attack = base.attack * power * trait(c.firepower, P::k_power_step);
  s.defense = base.defense * power * trait(c.armor, P::k_power_step);
  s.speed_km_day = base.speed_km_day * trait(c.speed, P::k_speed_step);
  s.build_days = std::max(1, static_cast<int>(std::lround(base.build_days * price)));  // dearer takes longer
  s.maker = owner;
  const int best = std::max({c.firepower, c.armor, c.speed});
  const bool even = c.firepower == c.armor && c.armor == c.speed;
  const std::size_t name = even ? 3u : c.firepower == best ? 0u : c.armor == best ? 1u : 2u;
  s.name = std::string(k_names[at(c.unit)][name]) + " " + std::to_string(serial);
  return s;
}

const EquipmentSpec* find_design_spec(std::string_view id) {
  if (id.find(':') == std::string_view::npos) return nullptr;
  // One spec per id for the life of the program, so callers can keep the
  // pointer as they do for the catalogue. Worlds run on several threads in
  // the proof runs. The rules only change while loading.
  struct Entry {
    EquipmentSpec base; // the row it was worked out from
    std::unique_ptr<EquipmentSpec> spec;
  };
  static std::mutex mutex;
  static std::map<std::string, Entry, std::less<>> known;
  const std::scoped_lock lock(mutex);
  auto it = known.find(id);
  if (it == known.end()) {
    const auto p = parse(id);
    if (!p) return nullptr;
    it = known.emplace(std::string(id), Entry{}).first;
    it->second.spec = std::make_unique<EquipmentSpec>();
  }
  auto& e = it->second;
  const auto p = parse(id);
  const auto& base = equipment_of(p->choice.unit, std::min(p->choice.generation, k_generation_modern));
  if (!(e.base == base)) {
    e.base = base;
    *e.spec = design_spec(p->owner, p->choice, p->serial);
  }
  return e.spec.get();
}

std::optional<DesignChoice> design_choice_of(std::string_view id) {
  const auto p = parse(id);
  return p ? std::optional(p->choice) : std::nullopt;
}

double design_tech(const WorldState& w, std::string_view country) noexcept {
  const auto* c = w.find_country(country);
  if (!c) return 0.0;
  const auto& n = c->inertia;
  return std::max(0.0, c->research_level) +
         (n.seeded ? P::k_tech_industry * n.industrial_depth + P::k_tech_size * n.mass * n.mass : 0.0);
}

double generation_tech(int generation) noexcept {
  if (generation < k_generation_modern) return 0.0;
  return generation == k_generation_modern ? P::k_modern_tech : P::k_next_tech;
}

int best_generation(const WorldState& w, std::string_view country) noexcept {
  const double tech = design_tech(w, country);
  int best = k_generation_standard;
  for (int g = k_generation_modern; g <= k_generation_next; ++g) {
    if (tech + 1e-9 >= generation_tech(g)) best = g;
  }
  return best;
}

int design_points(const WorldState& w, std::string_view country, int generation) noexcept {
  if (generation < k_generation_basic || generation > best_generation(w, country)) return 0;
  const double over = design_tech(w, country) - generation_tech(generation);
  const int bonus = std::clamp(static_cast<int>(std::floor(over / std::max(1e-6, P::k_point_tech) + 1e-9)), 0,
                               k_design_bonus_max);
  return 3 * k_design_ordinary + bonus;
}

DesignQuote design_quote(const WorldState& w, std::string_view country, const DesignChoice& choice) {
  DesignQuote q;
  const auto* c = w.find_country(country);
  if (!c) {
    q.error = ForcesError::UnknownCountry;
    return q;
  }
  if (!valid(choice)) {
    q.error = ForcesError::UnknownEquipment;
    return q;
  }
  q.cost_musd = P::k_develop_sets * set_cost(choice);
  q.days = std::max(1, static_cast<int>(std::ceil(develop_days(choice.generation) / develop_pace(*c))));
  int kept = 0;
  for (const auto& d : w.forces().designs()) {
    if (d.owner != country || d.retired) continue;
    if (d.progress01 < 1.0) {
      q.error = ForcesError::DesignersBusy;
      return q;
    }
    const auto* s = find_design_spec(d.id);
    if (s && s->unit == choice.unit) ++kept;
  }
  if (choice.points() > design_points(w, country, choice.generation)) {
    q.error = ForcesError::NoEquipment;
  } else if (kept >= k_designs_per_unit) {
    q.error = ForcesError::TooManyDesigns;
  } else if (c->treasury < q.cost_musd * money_per_musd(w, country)) {
    q.error = ForcesError::NotEnoughMoney;
  }
  return q;
}

PurchaseResult start_design(WorldState& w, std::string_view country, const DesignChoice& choice) {
  PurchaseResult res;
  const auto q = design_quote(w, country, choice);
  res.error = q.error;
  res.cost_money = q.cost_musd * money_per_musd(w, country);
  if (q.error != ForcesError::None) return res;
  int serial = 1;
  for (const auto& d : w.forces().designs()) {
    const auto p = parse(d.id);
    if (p && p->owner == country && p->choice.unit == choice.unit) serial = std::max(serial, p->serial + 1);
  }
  w.find_country(country)->treasury -= res.cost_money;
  w.forces().designs().push_back({id_of(country, choice, serial), std::string(country), 0.0, false});
  return res;
}

const VehicleDesign* current_design(const WorldState& w, std::string_view country) noexcept {
  for (const auto& d : w.forces().designs()) {
    if (d.owner == country && d.progress01 < 1.0 && !d.retired) return &d;
  }
  return nullptr;
}

int design_days_left(const WorldState& w, const VehicleDesign& d) noexcept {
  const auto* c = w.find_country(d.owner);
  const auto p = parse(d.id);
  if (!c || !p || d.progress01 >= 1.0) return 0;
  return std::max(1, static_cast<int>(std::ceil((1.0 - d.progress01) * develop_days(p->choice.generation) /
                                                    develop_pace(*c) - 1e-6)));
}

bool design_ready(const WorldState& w, std::string_view id) noexcept {
  for (const auto& d : w.forces().designs()) {
    if (d.id == id) return d.progress01 >= 1.0 && !d.retired;
  }
  return false;
}

bool retire_design(WorldState& w, std::string_view id) {
  for (auto& d : w.forces().designs()) {
    if (d.id != id || d.retired) continue;
    d.retired = true;
    return true;
  }
  return false;
}

void advance_designs(WorldState& w) {
  for (auto& d : w.forces().designs()) {
    if (d.retired || d.progress01 >= 1.0) continue;
    const auto* c = w.find_country(d.owner);
    const auto p = parse(d.id);
    if (!c || !p) continue;
    d.progress01 = std::min(1.0, d.progress01 + develop_pace(*c) / std::max(1.0, develop_days(p->choice.generation)));
    if (d.progress01 > 1.0 - 1e-9) d.progress01 = 1.0;
  }
}

void ai_start_design(WorldState& w, std::string_view country) {
  const auto* c = w.find_country(country);
  const int generation = best_generation(w, country);
  if (!c || generation < k_generation_modern || current_design(w, country)) return;
  // The vehicle its companies use most.
  std::array<int, k_unit_kind_count> used{};
  for (const auto& co : w.forces().companies()) {
    if (co.owner != country) continue;
    for (std::size_t k = 0; k < k_unit_kind_count; ++k) used[k] += co.units[k];
  }
  std::optional<UnitKind> unit;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    const auto kind = static_cast<UnitKind>(k);
    if (!can_design(kind) || used[k] == 0 || (unit && used[k] <= used[at(*unit)])) continue;
    const bool has = std::any_of(w.forces().designs().begin(), w.forces().designs().end(), [&](const auto& d) {
      const auto* s = d.owner == country && !d.retired ? find_design_spec(d.id) : nullptr;
      return s && s->unit == kind && s->generation >= generation;
    });
    if (!has) unit = kind;
  }
  if (!unit) return;
  DesignChoice choice;
  choice.unit = *unit;
  choice.generation = generation;
  // A country builds for firepower or for armor, the same one every time, and
  // gives up speed for it: a balanced design hardly beats the ordinary set.
  unsigned lean = 0;
  for (const char ch : country) lean = lean * 31u + static_cast<unsigned char>(ch);
  int& lead = lean % 2 == 0 ? choice.firepower : choice.armor;
  int& other = lean % 2 == 0 ? choice.armor : choice.firepower;
  lead = k_design_trait_max;
  choice.speed = 1;
  for (int extra = design_points(w, country, generation) - choice.points(); extra > 0; --extra) {
    ++(other < k_design_trait_max ? other : choice.speed);
  }
  const auto q = design_quote(w, country, choice);
  if (q.error != ForcesError::None ||
      c->treasury < q.cost_musd * money_per_musd(w, country) * CompanyParams::k_ai_gear_reserve) {
    return;
  }
  (void)start_design(w, country, choice);
}

} // namespace gsg
