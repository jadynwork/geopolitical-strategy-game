#include "gsg/sim/rules.hpp"

#include "gsg/sim/naval.hpp"
#include "gsg/sim/tuning.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <deque>
#include <fstream>
#include <sstream>
#include <system_error>
#include <vector>

namespace gsg {

namespace {

using L = PolicyLever;

// PLACEHOLDER values. Shipped as data/world/rules/units.csv.
constexpr std::array<UnitSpec, k_unit_kind_count> k_default_specs{{
    {"Rifle platoon", "Rifle", 30, 0, 6.0, 3.0, 1.0, 1.2, 60.0, 14},
    {"Mechanized platoon", "Mech", 30, 4, 40.0, 8.0, 2.2, 2.0, 90.0, 30},
    {"Tank platoon", "Tank", 16, 4, 50.0, 10.0, 3.5, 2.5, 70.0, 45},
    {"Recon section", "Recon", 12, 2, 10.0, 3.0, 0.8, 0.6, 120.0, 14},
    {"Artillery battery", "Arty", 40, 4, 35.0, 7.0, 3.0, 0.8, 60.0, 40},
    {"Anti-tank team", "AT", 10, 0, 4.0, 1.5, 1.2, 1.5, 60.0, 10},
}};

/// What the standard sets are called (their figures are the unit specs').
constexpr std::array<std::string_view, k_unit_kind_count> k_standard_names{
    "Service rifles", "Infantry carriers", "Battle tanks", "Scout cars", "Field guns", "Missile teams"};

struct EquipmentRow {
  std::string_view id;
  UnitKind unit;
  std::string_view name;
  int generation;
  double cost_musd;
  double upkeep_musd_year;
  double attack;
  double defense;
  double speed_km_day;
  int build_days;
};

// PLACEHOLDER values (D-055). Shipped as data/world/rules/equipment.csv.
constexpr std::array<EquipmentRow, 12> k_default_equipment{{
    {"surplus_rifles", UnitKind::Rifle, "Surplus rifles", 1, 4.0, 2.0, 0.7, 0.9, 60.0, 7},
    {"modern_infantry", UnitKind::Rifle, "Modern infantry", 3, 14.0, 4.5, 1.5, 1.7, 60.0, 21},
    {"armed_pickups", UnitKind::Mechanized, "Armed pickups", 1, 9.0, 3.0, 1.3, 0.9, 110.0, 10},
    {"modern_ifv", UnitKind::Mechanized, "Modern IFVs", 3, 75.0, 13.0, 3.2, 2.9, 90.0, 45},
    {"old_tanks", UnitKind::Tank, "Old tanks", 1, 18.0, 6.0, 2.2, 1.5, 60.0, 25},
    {"modern_tanks", UnitKind::Tank, "Modern tanks", 3, 95.0, 16.0, 5.0, 3.7, 75.0, 60},
    {"scout_bikes", UnitKind::Recon, "Scout bikes", 1, 4.0, 2.0, 0.5, 0.4, 130.0, 7},
    {"drone_scouts", UnitKind::Recon, "Drone scouts", 3, 22.0, 5.0, 1.3, 0.9, 120.0, 21},
    {"mortar_trucks", UnitKind::Artillery, "Mortar trucks", 1, 12.0, 4.0, 1.8, 0.6, 80.0, 15},
    {"guided_rockets", UnitKind::Artillery, "Guided rockets", 3, 80.0, 13.0, 4.5, 1.1, 80.0, 50},
    {"rocket_launchers", UnitKind::AntiTank, "Rocket launchers", 1, 2.0, 1.0, 0.8, 1.0, 60.0, 5},
    {"smart_missiles", UnitKind::AntiTank, "Smart missiles", 3, 12.0, 3.0, 1.8, 2.2, 60.0, 15},
}};

// PLACEHOLDER values. Shipped as data/world/rules/sites.csv.
constexpr std::array<SiteEconomy, k_resource_kind_count> k_default_sites{{
    {800.0, 600.0}, // oil
    {600.0, 420.0}, // gas
    {400.0, 260.0}, // minerals
    {150.0, 90.0},  // farmland
    {120.0, 70.0},  // timber
    {200.0, 100.0}, // tourism
}};

// PLACEHOLDER values (docs/INERTIA_ARCHITECTURE.md 2.6). Shipped as
// data/world/rules/laws.csv.
constexpr std::array<LawDef, 9> k_default_laws{{
    {"industrial_policy_act", "Industrial Policy Act", 0, 3.0,
     {{{L::Energy, 0.40, 1.0}, {L::Materials, 0.40, 1.0}}}, 1.25, 1.0, -0.0003, ""},
    {"strategic_reserves_act", "Strategic Reserves Act", 0, 2.0,
     {{{L::Energy, 0.30, 1.0}, {L::Materials, 0.30, 1.0}}}, 1.10, 1.0, 0.0,
     "more blocked trade re-routed"},
    {"export_promotion", "Export Promotion", 0, 2.0, {{{L::TaxRate, 0.0, 0.55}, {}}}, 1.10, 1.0,
     0.0, ""},
    {"fiscal_rule", "Fiscal Rule", 1, 3.0, {{{L::DebtRepayment, 0.10, 1.0}, {}}}, 1.15, 1.0, 0.0,
     "cheaper credit, no debt brake"},
    {"civil_service_reform", "Civil Service Reform", 1, 4.0, {{{L::AntiCorruption, 0.20, 1.0}, {}}},
     1.30, 0.85, 0.0, ""},
    {"universal_healthcare", "Universal Healthcare", 1, 3.0, {{{L::Healthcare, 0.40, 1.0}, {}}},
     1.10, 1.0, 0.0002, "wounded heal faster"},
    {"professional_army", "Professional Army", 2, 3.0, {{{L::Military, 0.30, 1.0}, {}}}, 1.40, 1.0,
     0.0, "army upkeep +10%"},
    {"conscription", "Conscription", 2, 2.0, {{{}, {}}}, 1.10, 1.0, -0.0005,
     "bigger army possible"},
    {"forward_basing", "Forward Basing", 2, 3.0, {{{L::Military, 0.35, 1.0}, {}}}, 1.15, 1.0, 0.0,
     "guards trade routes and allies"},
}};

// PLACEHOLDER values (D-072). Shipped as data/world/rules/ships.csv.
constexpr std::array<ShipSpec, k_ship_class_count> k_default_ships{{
    {"Transport boat", "transport boats", 1, 6, 3.0, 0.2, 0.0, 0.5, 350.0, 20, false},
    {"Landing craft", "landing craft", 2, 16, 20.0, 1.0, 0.2, 1.0, 450.0, 45, false},
    {"Landing ship", "landing ships", 3, 40, 150.0, 6.0, 0.5, 4.0, 650.0, 120, false},
    {"Assault ship", "assault ships", 4, 100, 900.0, 30.0, 2.0, 10.0, 900.0, 270, true},
    {"Patrol boat", "patrol boats", 1, 0, 15.0, 1.0, 1.0, 1.5, 900.0, 45, false},
    {"Frigate", "frigates", 2, 0, 300.0, 12.0, 5.0, 6.0, 1000.0, 180, false},
    {"Destroyer", "destroyers", 3, 0, 1100.0, 40.0, 12.0, 12.0, 1100.0, 300, true},
}};
constexpr std::array<std::string_view, k_ship_class_count> k_ship_ids{
    "transport_boat", "landing_craft", "landing_ship", "assault_ship",
    "patrol_boat",    "frigate",       "destroyer"};

constexpr std::array<std::string_view, k_unit_kind_count> k_unit_ids{
    "rifle", "mechanized", "tank", "recon", "artillery", "anti_tank"};
constexpr std::array<std::string_view, k_resource_kind_count> k_resource_ids{
    "oil", "gas", "minerals", "farmland", "timber", "tourism"};
constexpr std::array<std::string_view, 8> k_lever_ids{
    "none", "tax_rate", "military", "anti_corruption", "healthcare", "energy", "materials",
    "debt_repayment"};

std::vector<EquipmentSpec> default_equipment() {
  std::vector<EquipmentSpec> out;
  for (const auto& e : k_default_equipment) {
    out.push_back({std::string(e.id), e.unit, std::string(e.name), e.generation, e.cost_musd,
                   e.upkeep_musd_year, e.attack, e.defense, e.speed_km_day, e.build_days, {}});
  }
  return out;
}

/// The unit specs as standard sets, then `rows`, by unit type and generation.
std::vector<EquipmentSpec> catalogue_of(const std::array<UnitSpec, k_unit_kind_count>& units,
                                        const std::vector<EquipmentSpec>& rows) {
  std::vector<EquipmentSpec> out;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    const auto& u = units[k];
    out.push_back({std::string(k_unit_ids[k]), static_cast<UnitKind>(k),
                   std::string(k_standard_names[k]), k_generation_standard, u.cost_musd,
                   u.upkeep_musd_year, u.attack, u.defense, u.speed_km_day, u.build_days, {}});
  }
  out.insert(out.end(), rows.begin(), rows.end());
  std::stable_sort(out.begin(), out.end(), [](const EquipmentSpec& a, const EquipmentSpec& b) {
    return a.unit != b.unit ? a.unit < b.unit : a.generation < b.generation;
  });
  return out;
}

struct Store {
  std::array<UnitSpec, k_unit_kind_count> units{k_default_specs};
  std::array<ShipSpec, k_ship_class_count> ships{k_default_ships};
  std::array<SiteEconomy, k_resource_kind_count> sites{k_default_sites};
  std::vector<LawDef> laws{k_default_laws.begin(), k_default_laws.end()};
  std::vector<EquipmentSpec> equipment_rows{default_equipment()};
  std::vector<EquipmentSpec> equipment{catalogue_of(units, equipment_rows)};
  std::vector<StartingArsenal> arsenals{default_starting_arsenals()};
  std::vector<UnMember> un{default_un_members()};
  /// Text the loaded tables point into; kept for the life of the program so
  /// a view taken before a reload stays valid.
  std::deque<std::string> text;
};

Store& store() {
  static Store s;
  return s;
}

std::string_view keep(std::string_view s) { return store().text.emplace_back(s); }

std::string_view trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
  return s;
}

/// Data rows of a CSV: comments (#) and blank lines skipped, the first row
/// (header) checked against `header`.
bool rows_of(std::string_view text, std::string_view header, std::vector<std::vector<std::string>>& out,
             std::string& error, std::vector<std::string>* lines = nullptr) {
  bool seen_header = false;
  std::size_t pos = 0;
  while (pos < text.size()) {
    auto end = text.find('\n', pos);
    if (end == std::string_view::npos) end = text.size();
    const auto line = trim(text.substr(pos, end - pos));
    pos = end + 1;
    if (line.empty() || line.front() == '#') continue;
    if (!seen_header) {
      seen_header = true;
      if (line != header) {
        error = "header should be: " + std::string(header);
        return false;
      }
      continue;
    }
    std::vector<std::string> cols;
    std::size_t start = 0;
    while (true) {
      const auto comma = line.find(',', start);
      cols.emplace_back(trim(line.substr(start, comma == std::string_view::npos ? std::string_view::npos
                                                                               : comma - start)));
      if (comma == std::string_view::npos) break;
      start = comma + 1;
    }
    out.push_back(std::move(cols));
    if (lines) lines->emplace_back(line);
  }
  if (!seen_header) {
    error = "empty file";
    return false;
  }
  return true;
}

bool number(const std::string& s, double& out) {
  const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
  return r.ec == std::errc{} && r.ptr == s.data() + s.size() && std::isfinite(out);
}

bool whole(const std::string& s, int& out) {
  const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
  return r.ec == std::errc{} && r.ptr == s.data() + s.size();
}

std::string num(double v) {
  char buf[64];
  const auto r = std::to_chars(buf, buf + sizeof(buf), v, std::chars_format::fixed);
  return std::string(buf, r.ptr);
}

template <std::size_t N>
int index_in(const std::array<std::string_view, N>& ids, std::string_view id) {
  for (std::size_t i = 0; i < N; ++i) {
    if (ids[i] == id) return static_cast<int>(i);
  }
  return -1;
}

constexpr std::string_view k_units_header =
    "unit,name,short_name,troops,vehicles,cost_musd,upkeep_musd_year,attack,defense,"
    "speed_km_day,build_days";
constexpr std::string_view k_equipment_header =
    "id,unit,name,generation,cost_musd,upkeep_musd_year,attack,defense,speed_km_day,build_days";
constexpr std::string_view k_ships_header =
    "ship,name,plural,tier,room,cost_musd,upkeep_musd_year,power,hull,speed_km_day,build_days,modern";
/// Longest equipment name the loadout card has room for.
constexpr std::size_t k_equipment_name_max = 18;
constexpr std::string_view k_sites_header = "resource,cost_musd,revenue_musd_year";
constexpr std::string_view k_arsenals_header = "country,warheads";
constexpr std::string_view k_council_header = "country,group,seat";
constexpr std::string_view k_laws_header =
    "id,name,engine,political_capital_cost,lever_1,min_1,max_1,lever_2,min_2,max_2,"
    "gain_multiplier,lag_multiplier,approval_daily_delta,effect";

RulesLoadResult fail(std::string_view file, std::size_t row, const std::string& what) {
  RulesLoadResult r;
  r.ok = false;
  r.error = std::string(file) + (row > 0 ? " row " + std::to_string(row) : std::string()) + ": " + what;
  return r;
}

} // namespace

std::span<const UnitSpec, k_unit_kind_count> default_unit_specs() noexcept { return k_default_specs; }
std::span<const LawDef> default_law_catalogue() noexcept { return k_default_laws; }
std::span<const SiteEconomy, k_resource_kind_count> default_site_economy() noexcept {
  return k_default_sites;
}

std::span<const UnitSpec, k_unit_kind_count> unit_specs() noexcept { return store().units; }

std::span<const ShipSpec, k_ship_class_count> default_ship_specs() noexcept { return k_default_ships; }
std::span<const ShipSpec, k_ship_class_count> ship_specs() noexcept { return store().ships; }
std::string_view ship_class_id(ShipClass ship) noexcept {
  const auto i = static_cast<std::size_t>(ship);
  return i < k_ship_class_count ? k_ship_ids[i] : std::string_view{};
}

std::span<const EquipmentSpec> equipment_catalogue() noexcept { return store().equipment; }

const SiteEconomy& site_economy(ResourceKind kind) noexcept {
  const auto i = static_cast<std::size_t>(kind);
  return store().sites[i < k_resource_kind_count ? i : 0];
}

std::span<const LawDef> law_catalogue() noexcept { return store().laws; }

std::string_view unit_kind_id(UnitKind kind) noexcept {
  const auto i = static_cast<std::size_t>(kind);
  return i < k_unit_kind_count ? k_unit_ids[i] : std::string_view{};
}

std::string_view policy_lever_id(PolicyLever lever) noexcept {
  const auto i = static_cast<std::size_t>(lever);
  return i < k_lever_ids.size() ? k_lever_ids[i] : std::string_view{};
}

RulesLoadResult load_unit_specs_csv(std::string_view text) {
  constexpr std::string_view file = "units.csv";
  std::vector<std::vector<std::string>> rows;
  std::string err;
  if (!rows_of(text, k_units_header, rows, err)) return fail(file, 0, err);
  std::array<UnitSpec, k_unit_kind_count> units{};
  std::array<bool, k_unit_kind_count> seen{};
  for (std::size_t r = 0; r < rows.size(); ++r) {
    const auto& c = rows[r];
    if (c.size() != 11) return fail(file, r + 1, "needs 11 columns");
    const int k = index_in(k_unit_ids, c[0]);
    if (k < 0) return fail(file, r + 1, "unknown unit " + c[0]);
    if (seen[static_cast<std::size_t>(k)]) return fail(file, r + 1, "unit listed twice");
    UnitSpec u{};
    if (c[1].empty() || c[2].empty()) return fail(file, r + 1, "name missing");
    if (!whole(c[3], u.troops) || !whole(c[4], u.vehicles) || !number(c[5], u.cost_musd) ||
        !number(c[6], u.upkeep_musd_year) || !number(c[7], u.attack) || !number(c[8], u.defense) ||
        !number(c[9], u.speed_km_day) || !whole(c[10], u.build_days)) {
      return fail(file, r + 1, "bad number");
    }
    if (u.troops <= 0 || u.vehicles < 0 || u.cost_musd <= 0.0 || u.upkeep_musd_year < 0.0 ||
        u.attack < 0.0 || u.defense < 0.0 || u.speed_km_day <= 0.0 || u.build_days < 0) {
      return fail(file, r + 1, "value out of range");
    }
    u.name = c[1];
    u.short_name = c[2];
    units[static_cast<std::size_t>(k)] = u;
    seen[static_cast<std::size_t>(k)] = true;
  }
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    if (!seen[k]) return fail(file, 0, "missing unit " + std::string(k_unit_ids[k]));
  }
  for (auto& u : units) {
    u.name = keep(u.name);
    u.short_name = keep(u.short_name);
  }
  store().units = units;
  store().equipment = catalogue_of(units, store().equipment_rows);
  return {};
}

RulesLoadResult load_ships_csv(std::string_view text) {
  constexpr std::string_view file = "ships.csv";
  std::vector<std::vector<std::string>> rows;
  std::string err;
  if (!rows_of(text, k_ships_header, rows, err)) return fail(file, 0, err);
  std::array<ShipSpec, k_ship_class_count> ships{};
  std::array<bool, k_ship_class_count> seen{};
  for (std::size_t r = 0; r < rows.size(); ++r) {
    const auto& c = rows[r];
    if (c.size() != 12) return fail(file, r + 1, "needs 12 columns");
    const int k = index_in(k_ship_ids, c[0]);
    if (k < 0) return fail(file, r + 1, "unknown ship " + c[0]);
    const auto i = static_cast<std::size_t>(k);
    if (seen[i]) return fail(file, r + 1, "ship listed twice");
    if (c[1].empty() || c[2].empty()) return fail(file, r + 1, "name missing");
    ShipSpec s{};
    int modern = 0;
    if (!whole(c[3], s.tier) || !whole(c[4], s.room) || !number(c[5], s.cost_musd) ||
        !number(c[6], s.upkeep_musd_year) || !number(c[7], s.power) || !number(c[8], s.hull) ||
        !number(c[9], s.speed_km_day) || !whole(c[10], s.build_days) || !whole(c[11], modern)) {
      return fail(file, r + 1, "bad number");
    }
    if (s.tier < 1 || s.room < 0 || s.room > 1000 || s.cost_musd <= 0.0 || s.upkeep_musd_year < 0.0 ||
        s.power < 0.0 || s.hull <= 0.0 || s.speed_km_day <= 0.0 || s.build_days < 1 || modern < 0 ||
        modern > 1) {
      return fail(file, r + 1, "value out of range");
    }
    // The code tells carriers from warships by their room.
    if ((s.room > 0) != (k_default_ships[i].room > 0)) {
      return fail(file, r + 1, "a warship carries nobody and a transport does");
    }
    s.modern = modern != 0;
    s.name = c[1];
    s.plural = c[2];
    ships[i] = s;
    seen[i] = true;
  }
  for (std::size_t k = 0; k < k_ship_class_count; ++k) {
    if (!seen[k]) return fail(file, 0, "missing ship " + std::string(k_ship_ids[k]));
  }
  for (auto& s : ships) {
    s.name = keep(s.name);
    s.plural = keep(s.plural);
  }
  store().ships = ships;
  return {};
}

RulesLoadResult load_equipment_csv(std::string_view text) {
  constexpr std::string_view file = "equipment.csv";
  std::vector<std::vector<std::string>> rows;
  std::string err;
  if (!rows_of(text, k_equipment_header, rows, err)) return fail(file, 0, err);
  std::vector<EquipmentSpec> out;
  for (std::size_t r = 0; r < rows.size(); ++r) {
    const auto& c = rows[r];
    if (c.size() != 10) return fail(file, r + 1, "needs 10 columns");
    EquipmentSpec e;
    e.id = c[0];
    // Saves keep ids in ';' lists.
    if (e.id.empty() || e.id.find_first_of(";=|") != std::string::npos) return fail(file, r + 1, "bad id");
    if (index_in(k_unit_ids, e.id) >= 0 ||
        std::any_of(out.begin(), out.end(), [&](const EquipmentSpec& o) { return o.id == e.id; })) {
      return fail(file, r + 1, "id already used: " + e.id);
    }
    const int k = index_in(k_unit_ids, c[1]);
    if (k < 0) return fail(file, r + 1, "unknown unit " + c[1]);
    e.unit = static_cast<UnitKind>(k);
    e.name = c[2];
    if (e.name.empty() || e.name.size() > k_equipment_name_max) {
      return fail(file, r + 1, "name must have 1 to 18 characters");
    }
    if (!whole(c[3], e.generation) || !number(c[4], e.cost_musd) || !number(c[5], e.upkeep_musd_year) ||
        !number(c[6], e.attack) || !number(c[7], e.defense) || !number(c[8], e.speed_km_day) ||
        !whole(c[9], e.build_days)) {
      return fail(file, r + 1, "bad number");
    }
    if (e.generation < 1 || e.cost_musd <= 0.0 || e.upkeep_musd_year < 0.0 || e.attack < 0.0 ||
        e.defense < 0.0 || e.speed_km_day <= 0.0 || e.build_days < 0) {
      return fail(file, r + 1, "value out of range");
    }
    out.push_back(std::move(e));
  }
  store().equipment_rows = std::move(out);
  store().equipment = catalogue_of(store().units, store().equipment_rows);
  return {};
}

RulesLoadResult load_sites_csv(std::string_view text) {
  constexpr std::string_view file = "sites.csv";
  std::vector<std::vector<std::string>> rows;
  std::string err;
  if (!rows_of(text, k_sites_header, rows, err)) return fail(file, 0, err);
  std::array<SiteEconomy, k_resource_kind_count> sites{};
  std::array<bool, k_resource_kind_count> seen{};
  for (std::size_t r = 0; r < rows.size(); ++r) {
    const auto& c = rows[r];
    if (c.size() != 3) return fail(file, r + 1, "needs 3 columns");
    const int k = index_in(k_resource_ids, c[0]);
    if (k < 0) return fail(file, r + 1, "unknown resource " + c[0]);
    if (seen[static_cast<std::size_t>(k)]) return fail(file, r + 1, "resource listed twice");
    SiteEconomy s;
    if (!number(c[1], s.cost_musd) || !number(c[2], s.revenue_musd_year)) {
      return fail(file, r + 1, "bad number");
    }
    if (s.cost_musd <= 0.0 || s.revenue_musd_year < 0.0) return fail(file, r + 1, "value out of range");
    sites[static_cast<std::size_t>(k)] = s;
    seen[static_cast<std::size_t>(k)] = true;
  }
  for (std::size_t k = 0; k < k_resource_kind_count; ++k) {
    if (!seen[k]) return fail(file, 0, "missing resource " + std::string(k_resource_ids[k]));
  }
  store().sites = sites;
  return {};
}

RulesLoadResult load_laws_csv(std::string_view text) {
  constexpr std::string_view file = "laws.csv";
  std::vector<std::vector<std::string>> rows;
  std::vector<std::string> lines;
  std::string err;
  if (!rows_of(text, k_laws_header, rows, err, &lines)) return fail(file, 0, err);
  std::vector<LawDef> laws;
  std::vector<std::string> names; // id, name, effect per law
  for (std::size_t r = 0; r < rows.size(); ++r) {
    auto c = rows[r];
    // The effect is the last column and may itself hold commas.
    if (c.size() < 14) return fail(file, r + 1, "needs 14 columns");
    {
      std::size_t at = 0;
      for (int commas = 0; commas < 13; ++commas) at = lines[r].find(',', at) + 1;
      c[13] = std::string(trim(std::string_view(lines[r]).substr(at)));
    }
    LawDef d{};
    int engine = 0;
    if (c[0].empty() || c[1].empty()) return fail(file, r + 1, "id or name missing");
    for (std::size_t i = 0; i < names.size(); i += 3) {
      if (names[i] == c[0]) return fail(file, r + 1, "law listed twice");
    }
    if (!whole(c[2], engine) || engine < 0 || engine > 2) return fail(file, r + 1, "engine must be 0, 1 or 2");
    d.engine = static_cast<std::uint8_t>(engine);
    if (!number(c[3], d.political_capital_cost) || d.political_capital_cost < 0.0) {
      return fail(file, r + 1, "bad political_capital_cost");
    }
    for (std::size_t b = 0; b < 2; ++b) {
      const auto& lever = c[4 + 3 * b];
      const int li = index_in(k_lever_ids, lever.empty() ? std::string("none") : lever);
      if (li < 0) return fail(file, r + 1, "unknown lever " + lever);
      d.bands[b].lever = static_cast<PolicyLever>(li);
      if (!number(c[5 + 3 * b], d.bands[b].min) || !number(c[6 + 3 * b], d.bands[b].max) ||
          d.bands[b].min < 0.0 || d.bands[b].max > 1.0 || d.bands[b].min > d.bands[b].max) {
        return fail(file, r + 1, "bad band");
      }
    }
    if (!number(c[10], d.gain_multiplier) || !number(c[11], d.lag_multiplier) ||
        !number(c[12], d.approval_daily_delta) || d.gain_multiplier <= 0.0 || d.lag_multiplier <= 0.0) {
      return fail(file, r + 1, "bad multiplier");
    }
    names.push_back(c[0]);
    names.push_back(c[1]);
    names.push_back(c[13]);
    laws.push_back(d);
  }
  if (laws.empty()) return fail(file, 0, "no laws");
  for (std::size_t i = 0; i < laws.size(); ++i) {
    laws[i].id = keep(names[3 * i]);
    laws[i].name = keep(names[3 * i + 1]);
    laws[i].effect = keep(names[3 * i + 2]);
  }
  store().laws = std::move(laws);
  return {};
}

std::span<const StartingArsenal> starting_arsenals() noexcept { return store().arsenals; }

RulesLoadResult load_arsenals_csv(std::string_view text) {
  constexpr std::string_view file = "arsenals.csv";
  std::vector<std::vector<std::string>> rows;
  std::string err;
  if (!rows_of(text, k_arsenals_header, rows, err)) return fail(file, 0, err);
  std::vector<StartingArsenal> arsenals;
  for (std::size_t r = 0; r < rows.size(); ++r) {
    const auto& c = rows[r];
    if (c.size() != 2 || c[0].empty()) return fail(file, r + 1, "needs a country and a number");
    StartingArsenal a{c[0], 0.0};
    if (!number(c[1], a.warheads)) return fail(file, r + 1, "bad number");
    if (a.warheads < 1.0 || a.warheads > 1.0e5) return fail(file, r + 1, "value out of range");
    for (const auto& other : arsenals) {
      if (other.country == a.country) return fail(file, r + 1, "country listed twice");
    }
    arsenals.push_back(std::move(a));
  }
  store().arsenals = std::move(arsenals);
  return {};
}

std::span<const UnMember> un_members() noexcept { return store().un; }

RulesLoadResult load_council_csv(std::string_view text) {
  constexpr std::string_view file = "council.csv";
  std::vector<std::vector<std::string>> rows;
  std::string err;
  if (!rows_of(text, k_council_header, rows, err)) return fail(file, 0, err);
  std::vector<UnMember> members;
  for (std::size_t r = 0; r < rows.size(); ++r) {
    const auto& c = rows[r];
    if (c.size() != 3 || c[0].empty()) return fail(file, r + 1, "needs 3 columns");
    UnMember m;
    m.country = c[0];
    m.group = UnGroup::Count;
    for (std::size_t g = 0; g < static_cast<std::size_t>(UnGroup::Count); ++g) {
      if (un_group_id(static_cast<UnGroup>(g)) == c[1]) m.group = static_cast<UnGroup>(g);
    }
    if (m.group == UnGroup::Count) return fail(file, r + 1, "unknown group " + c[1]);
    m.permanent = c[2] == "permanent";
    if (!m.permanent && !c[2].empty() &&
        (!whole(c[2], m.until) || m.until < 2026 || m.until > 2100)) {
      return fail(file, r + 1, "seat should be empty, permanent or a year");
    }
    for (const auto& other : members) {
      if (other.country == m.country) return fail(file, r + 1, "country listed twice");
    }
    members.push_back(std::move(m));
  }
  store().un = std::move(members);
  return {};
}

RulesLoadResult load_rules(const std::string& dir) {
  const auto read = [&](const char* name, std::string& out) {
    std::ifstream in(dir + "/" + name, std::ios::binary);
    if (!in) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
  };
  RulesLoadResult first;
  const auto note = [&](const RulesLoadResult& r) {
    if (!r.ok && first.ok) first = r;
  };
  std::string text;
  if (read("units.csv", text)) note(load_unit_specs_csv(text));
  if (read("equipment.csv", text)) note(load_equipment_csv(text));
  if (read("ships.csv", text)) note(load_ships_csv(text));
  if (read("laws.csv", text)) note(load_laws_csv(text));
  if (read("sites.csv", text)) note(load_sites_csv(text));
  if (read("arsenals.csv", text)) note(load_arsenals_csv(text));
  if (read("council.csv", text)) note(load_council_csv(text));
  if (read("tuning.csv", text)) note(load_tuning_csv(text));
  return first;
}

void reset_rules() noexcept {
  auto& s = store();
  s.units = k_default_specs;
  s.sites = k_default_sites;
  s.ships = k_default_ships;
  s.arsenals = default_starting_arsenals();
  s.un = default_un_members();
  s.laws.assign(k_default_laws.begin(), k_default_laws.end());
  s.equipment_rows = default_equipment();
  s.equipment = catalogue_of(s.units, s.equipment_rows);
  reset_tuning();
}

std::string unit_specs_csv() {
  std::string out = "# Unit specs (fix log item 28). One row per unit type; all six are needed.\n"
                    "# cost and upkeep in $M; attack and defense per unit at full strength.\n";
  out += std::string(k_units_header) + "\n";
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    const auto& u = store().units[k];
    out += std::string(k_unit_ids[k]) + "," + std::string(u.name) + "," + std::string(u.short_name) + "," +
           std::to_string(u.troops) + "," + std::to_string(u.vehicles) + "," + num(u.cost_musd) + "," +
           num(u.upkeep_musd_year) + "," + num(u.attack) + "," + num(u.defense) + "," +
           num(u.speed_km_day) + "," + std::to_string(u.build_days) + "\n";
  }
  return out;
}

std::string ships_csv() {
  std::string out =
      "# Ships (D-072). room: platoons on foot a ship carries (one with vehicles takes\n"
      "# two), 0 for a warship. cost and upkeep in $M. modern: 1 needs the industry\n"
      "# that builds modern equipment.\n";
  out += std::string(k_ships_header) + "\n";
  for (std::size_t k = 0; k < k_ship_class_count; ++k) {
    const auto& s = store().ships[k];
    out += std::string(k_ship_ids[k]) + "," + std::string(s.name) + "," + std::string(s.plural) + "," +
           std::to_string(s.tier) + "," + std::to_string(s.room) + "," + num(s.cost_musd) + "," +
           num(s.upkeep_musd_year) + "," + num(s.power) + "," + num(s.hull) + "," + num(s.speed_km_day) +
           "," + std::to_string(s.build_days) + "," + (s.modern ? "1" : "0") + "\n";
  }
  return out;
}

std::string equipment_csv() {
  std::string out =
      "# Equipment (D-055): the cheap and modern choices for each unit type. The\n"
      "# standard ones are the figures in units.csv. One set equips one platoon:\n"
      "# cost and upkeep in $M, attack and defense at full strength. generation: 1\n"
      "# basic, 2 standard, 3 modern (limited by industry). Names up to 18 letters.\n";
  out += std::string(k_equipment_header) + "\n";
  for (const auto& e : store().equipment_rows) {
    out += e.id + "," + std::string(unit_kind_id(e.unit)) + "," + e.name + "," +
           std::to_string(e.generation) + "," + num(e.cost_musd) + "," + num(e.upkeep_musd_year) + "," +
           num(e.attack) + "," + num(e.defense) + "," + num(e.speed_km_day) + "," +
           std::to_string(e.build_days) + "\n";
  }
  return out;
}

std::string sites_csv() {
  std::string out = "# Resource site economics at level 1, $M (fix log item 28).\n";
  out += std::string(k_sites_header) + "\n";
  for (std::size_t k = 0; k < k_resource_kind_count; ++k) {
    const auto& s = store().sites[k];
    out += std::string(k_resource_ids[k]) + "," + num(s.cost_musd) + "," + num(s.revenue_musd_year) + "\n";
  }
  return out;
}

std::string arsenals_csv() {
  std::string out = "# Starting nuclear arsenals (D-052).\n";
  out += std::string(k_arsenals_header) + "\n";
  for (const auto& a : store().arsenals) out += a.country + "," + num(a.warheads) + "\n";
  return out;
}

std::string council_csv() {
  std::string out = "# UN membership: regional group, and the council seat at the start (D-053).\n";
  out += std::string(k_council_header) + "\n";
  for (const auto& m : store().un) {
    out += m.country + "," + std::string(un_group_id(m.group)) + "," +
           (m.permanent ? "permanent" : m.until > 0 ? std::to_string(m.until) : "") + "\n";
  }
  return out;
}

std::string laws_csv() {
  std::string out =
      "# Law catalogue (fix log item 28; docs/INERTIA_ARCHITECTURE.md 2.6).\n"
      "# engine: 0 economy, 1 legitimacy, 2 military. Each band keeps one slider in\n"
      "# [min, max] while the law is in force (lever none = no band). The effect text\n"
      "# is shown to the player; the effect itself lives in the code, keyed by id.\n";
  out += std::string(k_laws_header) + "\n";
  for (const auto& d : store().laws) {
    out += std::string(d.id) + "," + std::string(d.name) + "," + std::to_string(d.engine) + "," +
           num(d.political_capital_cost);
    for (const auto& b : d.bands) {
      out += "," + std::string(policy_lever_id(b.lever)) + "," + num(b.min) + "," + num(b.max);
    }
    out += "," + num(d.gain_multiplier) + "," + num(d.lag_multiplier) + "," +
           num(d.approval_daily_delta) + "," + std::string(d.effect) + "\n";
  }
  return out;
}

} // namespace gsg
