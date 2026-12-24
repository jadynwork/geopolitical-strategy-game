#include "gsg/sim/save.hpp"

#include "gsg/sim/vehicle_design.hpp"

#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <algorithm>
#include <unordered_map>
#include <vector>

namespace gsg {
namespace {

constexpr std::string_view k_magic = "GSGSAVE";
constexpr int k_format_version = 54;
constexpr int k_min_supported_version = 2;

[[nodiscard]] std::unordered_map<std::string, std::string> parse_kv(std::string_view text) {
  std::unordered_map<std::string, std::string> map;
  std::size_t line_start = 0;
  while (line_start <= text.size()) {
    const std::size_t line_end = text.find('\n', line_start);
    std::string_view line = text.substr(
        line_start, line_end == std::string_view::npos ? text.size() - line_start : line_end - line_start);
    if (!line.empty() && line.back() == '\r') {
      line.remove_suffix(1);
    }
    if (!line.empty() && line.front() != '#') {
      const auto eq = line.find('=');
      if (eq != std::string_view::npos) {
        map.emplace(std::string{line.substr(0, eq)}, std::string{line.substr(eq + 1)});
      }
    }
    if (line_end == std::string_view::npos) {
      break;
    }
    line_start = line_end + 1;
  }
  return map;
}

[[nodiscard]] const std::string& require_key(const std::unordered_map<std::string, std::string>& map,
                                             const std::string& key) {
  const auto it = map.find(key);
  if (it == map.end()) {
    throw SaveError(std::string{"missing save field: "} + key);
  }
  return it->second;
}

[[nodiscard]] std::int64_t parse_i64(const std::string& s, const char* field) {
  try {
    std::size_t idx = 0;
    const auto value = std::stoll(s, &idx, 10);
    if (idx != s.size()) {
      throw SaveError(std::string{"invalid integer for "} + field);
    }
    return value;
  } catch (const SaveError&) {
    throw;
  } catch (...) {
    throw SaveError(std::string{"invalid integer for "} + field);
  }
}

[[nodiscard]] std::uint64_t parse_u64(const std::string& s, const char* field) {
  try {
    std::size_t idx = 0;
    const auto value = std::stoull(s, &idx, 10);
    if (idx != s.size()) {
      throw SaveError(std::string{"invalid unsigned integer for "} + field);
    }
    return value;
  } catch (const SaveError&) {
    throw;
  } catch (...) {
    throw SaveError(std::string{"invalid unsigned integer for "} + field);
  }
}

[[nodiscard]] double parse_f64(const std::string& s, const char* field) {
  try {
    std::size_t idx = 0;
    const double value = std::stod(s, &idx);
    if (idx != s.size() || !std::isfinite(value)) {
      throw SaveError(std::string{"invalid float for "} + field);
    }
    return value;
  } catch (const SaveError&) {
    throw;
  } catch (...) {
    throw SaveError(std::string{"invalid float for "} + field);
  }
}

[[nodiscard]] std::string key_for(const char* prefix, std::size_t index, const char* suffix) {
  return std::string{prefix} + std::to_string(index) + "_" + suffix;
}

[[nodiscard]] std::vector<std::string> split_list(const std::string& s, char sep) {
  std::vector<std::string> out;
  if (s.empty()) {
    return out;
  }
  std::size_t start = 0;
  while (true) {
    const auto pos = s.find(sep, start);
    out.push_back(s.substr(start, pos == std::string::npos ? std::string::npos : pos - start));
    if (pos == std::string::npos) {
      return out;
    }
    start = pos + 1;
  }
}

/// Splits a list with one entry per kind of unit, resource, faction and so on.
/// A save from before a kind was added at the end holds fewer: the caller
/// leaves the rest at their defaults. More than `most` is a broken save.
[[nodiscard]] std::vector<std::string> split_kinds(const std::string& s, char sep,
                                                   std::size_t most, const char* field) {
  auto parts = split_list(s, sep);
  if (parts.empty() || parts.size() > most) {
    throw SaveError(std::string{field} + " size mismatch");
  }
  return parts;
}

/// Civil wars (D-056). Optional keys: nothing is written while there are none,
/// and saves without them load with none.
void write_uprisings(std::ostream& out, const ForcesState& f) {
  if (f.uprisings().empty() && f.uprising_events().empty()) {
    return;
  }
  out << "uprising_count=" << f.uprisings().size() << '\n';
  for (std::size_t i = 0; i < f.uprisings().size(); ++i) {
    const auto& u = f.uprisings()[i];
    out << key_for("uprising", i, "region") << '=' << u.region << '\n';
    out << key_for("uprising", i, "country") << '=' << u.country << '\n';
    out << key_for("uprising", i, "days") << '=' << u.day_started << ',' << u.regroup_until << ','
        << u.next_attack << '\n';
    out << key_for("uprising", i, "first_strength") << '=' << u.first_strength << '\n';
    out << key_for("uprising", i, "fallen") << '=' << u.fallen << '\n';
    // name|lat|lon|rebels, places separated by ';'.
    out << key_for("uprising", i, "places") << '=';
    for (std::size_t k = 0; k < u.places.size(); ++k) {
      const auto& p = u.places[k];
      out << (k ? ";" : "") << p.name << '|' << p.lat << '|' << p.lon << '|' << (p.rebels ? 1 : 0);
    }
    out << '\n';
  }
  out << "uprising_event_count=" << f.uprising_events().size() << '\n';
  for (std::size_t i = 0; i < f.uprising_events().size(); ++i) {
    const auto& e = f.uprising_events()[i];
    out << key_for("uprising_event", i, "what") << '=' << e.day << ',' << static_cast<int>(e.kind)
        << ',' << static_cast<int>(e.cause) << '\n';
    out << key_for("uprising_event", i, "country") << '=' << e.country << '\n';
    out << key_for("uprising_event", i, "region") << '=' << e.region << '\n';
    out << key_for("uprising_event", i, "place") << '=' << e.place << '\n';
  }
}

void read_uprisings(const std::unordered_map<std::string, std::string>& map, ForcesState& f) {
  const auto count = map.find("uprising_count");
  if (count == map.end()) {
    return;
  }
  const auto n = parse_u64(count->second, "uprising_count");
  for (std::size_t i = 0; i < n; ++i) {
    Uprising u;
    u.region = require_key(map, key_for("uprising", i, "region"));
    u.country = require_key(map, key_for("uprising", i, "country"));
    const auto days = split_list(require_key(map, key_for("uprising", i, "days")), ',');
    if (days.size() != 3) {
      throw SaveError("uprising days size mismatch");
    }
    u.day_started = parse_u64(days[0], "uprising days");
    u.regroup_until = parse_u64(days[1], "uprising days");
    u.next_attack = parse_u64(days[2], "uprising days");
    u.first_strength =
        parse_f64(require_key(map, key_for("uprising", i, "first_strength")), "uprising strength");
    if (u.first_strength < 0.0) {
      throw SaveError("uprising strength out of range");
    }
    u.fallen = parse_f64(require_key(map, key_for("uprising", i, "fallen")), "uprising fallen");
    if (!(u.fallen >= 0.0)) {
      throw SaveError("uprising fallen out of range");
    }
    for (const auto& entry : split_list(require_key(map, key_for("uprising", i, "places")), ';')) {
      const auto parts = split_list(entry, '|');
      if (parts.size() != 4) {
        throw SaveError("uprising place malformed");
      }
      u.places.push_back({parts[0], parse_f64(parts[1], "uprising place"),
                          parse_f64(parts[2], "uprising place"),
                          parse_u64(parts[3], "uprising place") != 0});
    }
    f.uprisings().push_back(std::move(u));
  }
  const auto n_events = parse_u64(require_key(map, "uprising_event_count"), "uprising_event_count");
  for (std::size_t i = 0; i < n_events; ++i) {
    const auto what = split_list(require_key(map, key_for("uprising_event", i, "what")), ',');
    if (what.size() != 3) {
      throw SaveError("uprising event size mismatch");
    }
    UprisingEvent e;
    e.day = parse_u64(what[0], "uprising event");
    const auto kind = parse_u64(what[1], "uprising event");
    const auto cause = parse_u64(what[2], "uprising event");
    if (kind > static_cast<std::uint64_t>(UprisingEventKind::Overthrown) ||
        cause > k_unrest_cause_count) {
      throw SaveError("uprising event out of range");
    }
    e.kind = static_cast<UprisingEventKind>(kind);
    e.cause = static_cast<std::uint8_t>(cause);
    e.country = require_key(map, key_for("uprising_event", i, "country"));
    e.region = require_key(map, key_for("uprising_event", i, "region"));
    e.place = require_key(map, key_for("uprising_event", i, "place"));
    f.uprising_events().push_back(std::move(e));
  }
}

/// D-055: depots of equipment, licences and the fallen companies (optional
/// keys, so older saves load with none).
void write_equipment(std::ostream& out, const ForcesState& f) {
  std::size_t n = 0;
  for (const auto& [country, sets] : f.arsenals()) {
    for (const auto& [id, e] : sets) {
      out << "arsenal" << n++ << '=' << country << ';' << id << ';' << e.sets << ';' << e.bought << '\n';
    }
  }
  out << "arsenal_count=" << n << '\n';
  n = 0;
  for (const auto& [country, ids] : f.licences()) {
    for (const auto& id : ids) out << "licence" << n++ << '=' << country << ';' << id << '\n';
  }
  out << "licence_count=" << n << '\n';
  out << "design_count=" << f.designs().size() << '\n';
  for (std::size_t i = 0; i < f.designs().size(); ++i) {
    const auto& d = f.designs()[i];
    out << "design" << i << '=' << d.id << ';' << d.owner << ';' << d.progress01 << ';' << (d.retired ? 1 : 0) << '\n';
  }
  out << "fallen_count=" << f.fallen().size() << '\n';
  for (std::size_t i = 0; i < f.fallen().size(); ++i) {
    const auto& c = f.fallen()[i];
    out << key_for("fallen", i, "day") << '=' << c.day << '\n';
    out << key_for("fallen", i, "owner") << '=' << c.owner << '\n';
    out << key_for("fallen", i, "name") << '=' << c.name << '\n';
    out << key_for("fallen", i, "region") << '=' << c.region << '\n';
    out << key_for("fallen", i, "experience") << '=' << c.experience << '\n';
    out << key_for("fallen", i, "record") << '=' << c.battles << ',' << c.wins << '\n';
  }
}

/// D-072: fleets (optional keys; a save without them gets its starting fleets
/// on the next day).
void write_fleets(std::ostream& out, const ForcesState& f) {
  if (!f.fleets_seeded() && f.fleets().empty()) return;
  out << "fleets_seeded=" << (f.fleets_seeded() ? 1 : 0) << '\n';
  out << "next_fleet_id=" << f.next_fleet_id() << '\n';
  out << "fleet_count=" << f.fleets().size() << '\n';
  for (std::size_t i = 0; i < f.fleets().size(); ++i) {
    const auto& v = f.fleets()[i];
    out << key_for("fleet", i, "id") << '=' << v.id << '\n';
    out << key_for("fleet", i, "owner") << '=' << v.owner << '\n';
    out << key_for("fleet", i, "name") << '=' << v.name << '\n';
    out << key_for("fleet", i, "ships") << '=';
    for (std::size_t k = 0; k < v.ships.size(); ++k) {
      out << (k ? "," : "") << v.ships[k];
    }
    out << '\n';
    out << key_for("fleet", i, "damage") << '=' << v.damage << '\n';
    out << key_for("fleet", i, "build_days") << '=' << v.build_days << '\n';
    out << key_for("fleet", i, "port") << '=' << v.port << '\n';
    out << key_for("fleet", i, "to") << '=' << v.to << '\n';
    out << key_for("fleet", i, "course") << '=';
    for (std::size_t k = 0; k < v.course.size(); ++k) {
      out << (k ? ";" : "") << v.course[k].lat << ',' << v.course[k].lon;
    }
    out << '\n';
    out << key_for("fleet", i, "sailed") << '=' << v.sailed_km << '\n';
    out << key_for("fleet", i, "pickup") << '=' << v.pickup << '\n';
    out << key_for("fleet", i, "landing") << '=' << v.landing << '\n';
    out << key_for("fleet", i, "on_station") << '=' << (v.on_station ? 1 : 0) << '\n';
    out << key_for("fleet", i, "battle_after") << '=' << v.battle_after << '\n';
  }
}

void read_fleets(const std::unordered_map<std::string, std::string>& map, ForcesState& f) {
  const auto n = map.find("fleet_count");
  if (n == map.end()) return;
  const auto text = [&](std::size_t i, const char* field) -> const std::string& {
    return require_key(map, key_for("fleet", i, field));
  };
  const auto whole = [&](std::size_t i, const char* field) { return parse_u64(text(i, field), field); };
  const auto real = [&](std::size_t i, const char* field) {
    const double v = parse_f64(text(i, field), field);
    if (!(v >= 0.0)) throw SaveError("fleet value out of range");
    return v;
  };
  f.set_fleets_seeded(parse_u64(require_key(map, "fleets_seeded"), "fleets_seeded") != 0);
  std::uint32_t next = static_cast<std::uint32_t>(parse_u64(require_key(map, "next_fleet_id"), "next_fleet_id"));
  for (std::size_t i = 0, count = static_cast<std::size_t>(parse_u64(n->second, "fleet_count")); i < count; ++i) {
    Fleet v;
    v.id = static_cast<std::uint32_t>(whole(i, "id"));
    if (v.id == 0 || f.find_fleet(v.id) != nullptr) throw SaveError("fleet id repeated");
    next = std::max(next, v.id + 1);
    v.owner = text(i, "owner");
    v.name = text(i, "name");
    // Ship classes added later start at none.
    const auto ships = split_list(text(i, "ships"), ',');
    if (ships.size() > v.ships.size()) throw SaveError("fleet ships size mismatch");
    for (std::size_t k = 0; k < ships.size(); ++k) {
      const auto s = parse_u64(ships[k], "fleet ships");
      if (s > 10'000) throw SaveError("fleet ships out of range");
      v.ships[k] = static_cast<std::uint16_t>(s);
    }
    v.damage = real(i, "damage");
    v.build_days = static_cast<std::uint32_t>(whole(i, "build_days"));
    v.port = text(i, "port");
    v.to = text(i, "to");
    for (const auto& spot : split_list(text(i, "course"), ';')) {
      const auto at = split_list(spot, ',');
      if (at.size() != 2) throw SaveError("fleet course malformed");
      v.course.push_back({parse_f64(at[0], "fleet course"), parse_f64(at[1], "fleet course")});
    }
    if (v.at_sea() && v.course.size() < 2) throw SaveError("fleet at sea without a course");
    v.sailed_km = real(i, "sailed");
    v.pickup = text(i, "pickup");
    v.landing = text(i, "landing");
    v.on_station = whole(i, "on_station") != 0;
    v.battle_after = whole(i, "battle_after");
    f.fleets().push_back(std::move(v));
  }
  f.set_next_fleet_id(next);
}

void read_equipment(const std::unordered_map<std::string, std::string>& map, ForcesState& f) {
  const auto count = [&](const char* key) -> std::size_t {
    const auto it = map.find(key);
    return it == map.end() ? 0 : static_cast<std::size_t>(parse_u64(it->second, key));
  };
  const auto whole = [](const std::string& s, const char* field) {
    const auto v = parse_i64(s, field);
    if (v < 0 || v > 1'000'000) {
      throw SaveError(std::string{field} + " out of range");
    }
    return static_cast<int>(v);
  };
  for (std::size_t i = 0, n = count("arsenal_count"); i < n; ++i) {
    const auto parts = split_list(require_key(map, "arsenal" + std::to_string(i)), ';');
    if (parts.size() != 4) {
      throw SaveError("arsenal entry malformed");
    }
    f.arsenals()[parts[0]][parts[1]] = {whole(parts[2], "arsenal sets"), whole(parts[3], "arsenal bought")};
  }
  for (std::size_t i = 0, n = count("licence_count"); i < n; ++i) {
    const auto parts = split_list(require_key(map, "licence" + std::to_string(i)), ';');
    if (parts.size() != 2) {
      throw SaveError("licence entry malformed");
    }
    f.licences()[parts[0]].insert(parts[1]);
  }
  for (std::size_t i = 0, n = count("design_count"); i < n; ++i) {
    const auto parts = split_list(require_key(map, "design" + std::to_string(i)), ';');
    if (parts.size() != 4 || !find_design_spec(parts[0])) {
      throw SaveError("design entry malformed");
    }
    f.designs().push_back({parts[0], parts[1], parse_f64(parts[2], "design progress"),
                           whole(parts[3], "design retired") != 0});
  }
  for (std::size_t i = 0, n = count("fallen_count"); i < n; ++i) {
    FallenCompany c;
    c.day = parse_u64(require_key(map, key_for("fallen", i, "day")), "fallen day");
    c.owner = require_key(map, key_for("fallen", i, "owner"));
    c.name = require_key(map, key_for("fallen", i, "name"));
    c.region = require_key(map, key_for("fallen", i, "region"));
    c.experience = parse_f64(require_key(map, key_for("fallen", i, "experience")), "fallen experience");
    const auto record = split_list(require_key(map, key_for("fallen", i, "record")), ',');
    if (record.size() != 2) {
      throw SaveError("fallen record malformed");
    }
    c.battles = whole(record[0], "fallen battles");
    c.wins = whole(record[1], "fallen wins");
    f.fallen().push_back(std::move(c));
  }
}

void write_forces(std::ostream& out, const ForcesState& f) {
  out << "forces_day=" << f.day() << '\n';
  out << "forces_next_company=" << f.next_company_id() << '\n';
  out << "forces_next_engagement=" << f.next_engagement_id() << '\n';
  out << "company_count=" << f.companies().size() << '\n';
  for (std::size_t i = 0; i < f.companies().size(); ++i) {
    const auto& c = f.companies()[i];
    out << key_for("company", i, "id") << '=' << c.id << '\n';
    out << key_for("company", i, "owner") << '=' << c.owner << '\n';
    out << key_for("company", i, "name") << '=' << c.name << '\n';
    out << key_for("company", i, "region") << '=' << c.region << '\n';
    out << key_for("company", i, "units") << '=';
    for (std::size_t k = 0; k < c.units.size(); ++k) {
      out << (k ? "," : "") << c.units[k];
    }
    out << '\n';
    out << key_for("company", i, "troops") << '=' << c.troops << '\n';
    out << key_for("company", i, "vehicles") << '=' << c.vehicles << '\n';
    out << key_for("company", i, "experience") << '=' << c.experience << '\n';
    out << key_for("company", i, "morale") << '=' << c.morale << '\n';
    out << key_for("company", i, "order") << '=' << static_cast<int>(c.order) << '\n';
    out << key_for("company", i, "path") << '=';
    for (std::size_t k = 0; k < c.path.size(); ++k) {
      out << (k ? ";" : "") << c.path[k];
    }
    out << '\n';
    out << key_for("company", i, "progress") << '=' << c.progress_km << '\n';
    out << key_for("company", i, "training") << '=' << c.training_days << '\n';
    out << key_for("company", i, "engagement") << '=' << c.engagement << '\n';
    out << key_for("company", i, "wounded") << '=' << c.wounded << '\n';
    // name|role|health|experience, members separated by ';'.
    out << key_for("company", i, "squad") << '=';
    for (std::size_t k = 0; k < c.lead_squad.size(); ++k) {
      const auto& m = c.lead_squad[k];
      out << (k ? ";" : "") << m.name << '|' << static_cast<int>(m.role) << '|' << m.health01
          << '|' << m.experience01;
    }
    out << '\n';
    out << key_for("company", i, "site_region") << '=' << c.site_region << '\n';
    out << key_for("company", i, "site") << '=' << c.site_lat << ',' << c.site_lon << '\n';
    out << key_for("company", i, "site_move") << '=' << (c.site_moving ? 1 : 0) << ',' << c.site_to_lat
        << ',' << c.site_to_lon << ',' << c.site_progress_km << '\n';
    // D-055, optional: gear by unit type, then favored, battles and wins,
    // then the regions it won in.
    out << key_for("company", i, "gear") << '=';
    for (std::size_t k = 0; k < c.gear.size(); ++k) {
      out << (k ? ";" : "") << c.gear[k];
    }
    out << '\n';
    out << key_for("company", i, "record") << '=' << (c.favored ? 1 : 0) << ',' << c.battles << ','
        << c.wins << '\n';
    out << key_for("company", i, "honours") << '=';
    for (std::size_t k = 0; k < c.honours.size(); ++k) {
      out << (k ? ";" : "") << c.honours[k];
    }
    out << '\n';
    // D-072, optional: the fleet it goes with, and where to.
    if (c.fleet != 0) {
      out << key_for("company", i, "fleet") << '=' << c.fleet << '\n';
      out << key_for("company", i, "sea_target") << '=' << c.sea_target << '\n';
    }
  }
  write_equipment(out, f);
  write_fleets(out, f);
  out << "engagement_count=" << f.engagements().size() << '\n';
  for (std::size_t i = 0; i < f.engagements().size(); ++i) {
    const auto& e = f.engagements()[i];
    out << key_for("engagement", i, "id") << '=' << e.id << '\n';
    out << key_for("engagement", i, "region") << '=' << e.region << '\n';
    out << key_for("engagement", i, "attacker") << '=' << e.attacker << '\n';
    out << key_for("engagement", i, "defender") << '=' << e.defender << '\n';
    out << key_for("engagement", i, "attacker_country") << '=' << e.attacker_country << '\n';
    out << key_for("engagement", i, "defender_country") << '=' << e.defender_country << '\n';
    out << key_for("engagement", i, "garrison") << '=' << e.garrison_troops << '\n';
    out << key_for("engagement", i, "seed") << '=' << e.seed << '\n';
    out << key_for("engagement", i, "day") << '=' << e.day_started << '\n';
    out << key_for("engagement", i, "awaiting") << '=' << (e.awaiting_player ? 1 : 0) << '\n';
    out << key_for("engagement", i, "rebels") << '=' << (e.rebels ? 1 : 0) << '\n';
    if (!e.place.empty()) {
      out << key_for("engagement", i, "place") << '=' << e.place << '\n';
    }
  }
  std::vector<std::string> site_keys;
  for (const auto& [k, v] : f.sites()) {
    site_keys.push_back(k);
  }
  std::sort(site_keys.begin(), site_keys.end());
  out << "site_count=" << site_keys.size() << '\n';
  for (std::size_t i = 0; i < site_keys.size(); ++i) {
    const auto& lv = f.sites().at(site_keys[i]);
    out << key_for("site", i, "region") << '=' << site_keys[i] << '\n';
    out << key_for("site", i, "levels") << '=';
    for (std::size_t k = 0; k < lv.size(); ++k) {
      out << (k ? "," : "") << static_cast<int>(lv[k]);
    }
    out << '\n';
  }
  // Supply depots (fix log item 17). Optional keys: saves without them load
  // with no depots, so they need no version bump.
  out << "depot_count=" << f.depots().size() << '\n';
  for (std::size_t i = 0; i < f.depots().size(); ++i) {
    out << key_for("depot", i, "region") << '=' << f.depots()[i] << '\n';
  }
  // Occupied land (D-046). Optional keys, like the depots.
  out << "occupation_count=" << f.occupations().size() << '\n';
  for (std::size_t i = 0; i < f.occupations().size(); ++i) {
    const auto& o = f.occupations()[i];
    out << key_for("occupation", i, "region") << '=' << o.region << '\n';
    out << key_for("occupation", i, "owner") << '=' << o.owner << '\n';
    out << key_for("occupation", i, "holder") << '=' << o.holder << '\n';
    out << key_for("occupation", i, "day") << '=' << o.day << '\n';
  }
  out << "war_declaration_count=" << f.war_declarations().size() << '\n';
  for (std::size_t i = 0; i < f.war_declarations().size(); ++i) {
    const auto& d = f.war_declarations()[i];
    out << key_for("war_declaration", i, "day") << '=' << d.day << '\n';
    out << key_for("war_declaration", i, "aggressor") << '=' << d.aggressor << '\n';
    out << key_for("war_declaration", i, "target") << '=' << d.target << '\n';
    out << key_for("war_declaration", i, "reason") << '=' << static_cast<int>(d.reason) << '\n';
  }
  // v51: grievances, crises and war goals (docs/INERTIA_ARCHITECTURE.md 2.8).
  out << "grievance_count=" << f.grievances().size() << '\n';
  for (std::size_t i = 0; i < f.grievances().size(); ++i) {
    const auto& g = f.grievances()[i];
    out << key_for("grievance", i, "aggressor") << '=' << g.aggressor << '\n';
    out << key_for("grievance", i, "target") << '=' << g.target << '\n';
    out << key_for("grievance", i, "reason") << '=' << static_cast<int>(g.reason) << '\n';
    out << key_for("grievance", i, "value") << '=' << g.value << '\n';
  }
  out << "crisis_count=" << f.crises().size() << '\n';
  for (std::size_t i = 0; i < f.crises().size(); ++i) {
    const auto& c = f.crises()[i];
    out << key_for("crisis", i, "id") << '=' << c.id << '\n';
    out << key_for("crisis", i, "aggressor") << '=' << c.aggressor << '\n';
    out << key_for("crisis", i, "target") << '=' << c.target << '\n';
    out << key_for("crisis", i, "reason") << '=' << static_cast<int>(c.reason) << '\n';
    out << key_for("crisis", i, "day_started") << '=' << c.day_started << '\n';
    out << key_for("crisis", i, "day_ends") << '=' << c.day_ends << '\n';
    out << key_for("crisis", i, "grievance") << '=' << c.grievance << '\n';
    // What has been done about it (D-045). Optional keys, written once
    // something has, so they need no version bump.
    if (c.talks_day > 0) {
      out << key_for("crisis", i, "talks_day") << '=' << c.talks_day << '\n';
      out << key_for("crisis", i, "talks_relief") << '=' << c.talks_relief << '\n';
    }
    if (c.deal_relief > 0.0) {
      out << key_for("crisis", i, "deal_relief") << '=' << c.deal_relief << '\n';
    }
    if (c.stood_firm) out << key_for("crisis", i, "stood_firm") << "=1\n";
    if (!c.guarantor.empty()) {
      out << key_for("crisis", i, "guarantor") << '=' << c.guarantor << '\n';
    }
  }
  out << "crisis_outcome_count=" << f.crisis_outcomes().size() << '\n';
  for (std::size_t i = 0; i < f.crisis_outcomes().size(); ++i) {
    const auto& o = f.crisis_outcomes()[i];
    out << key_for("crisis_outcome", i, "day") << '=' << o.day << '\n';
    out << key_for("crisis_outcome", i, "aggressor") << '=' << o.aggressor << '\n';
    out << key_for("crisis_outcome", i, "target") << '=' << o.target << '\n';
    out << key_for("crisis_outcome", i, "reason") << '=' << static_cast<int>(o.reason) << '\n';
    out << key_for("crisis_outcome", i, "how") << '=' << static_cast<int>(o.how) << '\n';
    out << key_for("crisis_outcome", i, "respite_until") << '=' << o.respite_until << '\n';
    out << key_for("crisis_outcome", i, "guarantor") << '=' << o.guarantor << '\n';
  }
  // Peaces that still bind the two sides. Optional: written once there is one.
  if (!f.peaces().empty()) {
    out << "peace_count=" << f.peaces().size() << '\n';
    for (std::size_t i = 0; i < f.peaces().size(); ++i) {
      const auto& p = f.peaces()[i];
      out << key_for("peace", i, "day") << '=' << p.day << '\n';
      out << key_for("peace", i, "a") << '=' << p.a << '\n';
      out << key_for("peace", i, "b") << '=' << p.b << '\n';
      out << key_for("peace", i, "a_gained") << '=' << p.a_gained << '\n';
      out << key_for("peace", i, "b_gained") << '=' << p.b_gained << '\n';
    }
  }
  out << "war_goal_count=" << f.war_goals().size() << '\n';
  for (std::size_t i = 0; i < f.war_goals().size(); ++i) {
    const auto& g = f.war_goals()[i];
    out << key_for("war_goal", i, "aggressor") << '=' << g.aggressor << '\n';
    out << key_for("war_goal", i, "target") << '=' << g.target << '\n';
    out << key_for("war_goal", i, "reason") << '=' << static_cast<int>(g.reason) << '\n';
    out << key_for("war_goal", i, "day") << '=' << g.day << '\n';
    out << key_for("war_goal", i, "regions") << '=';
    for (std::size_t k = 0; k < g.regions.size(); ++k) {
      out << (k ? ";" : "") << g.regions[k];
    }
    out << '\n';
  }
  write_uprisings(out, f);
  std::vector<std::string> name_keys;
  for (const auto& [k, v] : f.name_counters()) {
    name_keys.push_back(k);
  }
  std::sort(name_keys.begin(), name_keys.end());
  out << "name_counter_count=" << name_keys.size() << '\n';
  for (std::size_t i = 0; i < name_keys.size(); ++i) {
    out << key_for("name_counter", i, "key") << '=' << name_keys[i] << '\n';
    out << key_for("name_counter", i, "value") << '=' << f.name_counters().at(name_keys[i])
        << '\n';
  }
}

/// Offers from AI countries (offers.hpp). Optional keys inside v54: older
/// saves simply have none.
void write_offers(std::ostream& out, const OffersState& s) {
  out << "offer_next_id=" << s.next_id << '\n';
  out << "offer_count=" << s.open.size() << '\n';
  for (std::size_t i = 0; i < s.open.size(); ++i) {
    const auto& o = s.open[i];
    out << key_for("offer", i, "id") << '=' << o.id << '\n';
    out << key_for("offer", i, "from") << '=' << o.from << '\n';
    out << key_for("offer", i, "kind") << '=' << static_cast<int>(o.kind) << '\n';
    out << key_for("offer", i, "reason") << '=' << static_cast<int>(o.reason) << '\n';
    out << key_for("offer", i, "third") << '=' << o.third << '\n';
    out << key_for("offer", i, "good") << '=' << static_cast<int>(o.good) << '\n';
    if (o.kind == OfferKind::Peace) {
      out << key_for("offer", i, "terms") << '=' << peace_terms_to_string(o.terms) << '\n';
    }
    out << key_for("offer", i, "day") << '=' << o.day << '\n';
    out << key_for("offer", i, "day_ends") << '=' << o.day_ends << '\n';
    out << key_for("offer", i, "seen") << '=' << (o.seen ? 1 : 0) << '\n';
  }
  out << "offer_sent_count=" << s.sent.size() << '\n';
  for (std::size_t i = 0; i < s.sent.size(); ++i) {
    out << key_for("offer_sent", i, "country") << '=' << s.sent[i].country << '\n';
    out << key_for("offer_sent", i, "day") << '=' << s.sent[i].day << '\n';
    out << key_for("offer_sent", i, "kind") << '=' << static_cast<int>(s.sent[i].kind) << '\n';
  }
}

void read_offers(const std::unordered_map<std::string, std::string>& map, OffersState& s) {
  if (!map.contains("offer_count")) {
    return;
  }
  const auto u64 = [&](const std::string& key) {
    return parse_u64(require_key(map, key), key.c_str());
  };
  const auto code = [&](const std::string& key, auto count) {
    const auto v = u64(key);
    if (v >= static_cast<std::uint64_t>(count)) {
      throw SaveError(key + " out of range");
    }
    return static_cast<decltype(count)>(v);
  };
  s.next_id = static_cast<std::uint32_t>(u64("offer_next_id"));
  const auto n = u64("offer_count");
  for (std::size_t i = 0; i < n; ++i) {
    DiploOffer o;
    o.id = static_cast<std::uint32_t>(u64(key_for("offer", i, "id")));
    o.from = require_key(map, key_for("offer", i, "from"));
    o.kind = code(key_for("offer", i, "kind"), OfferKind::Count);
    o.reason = code(key_for("offer", i, "reason"), OfferReason::Count);
    o.third = require_key(map, key_for("offer", i, "third"));
    o.good = code(key_for("offer", i, "good"), DealGood::Count);
    if (o.kind == OfferKind::Peace) {
      o.terms = peace_terms_from_string(require_key(map, key_for("offer", i, "terms")));
    }
    o.day = u64(key_for("offer", i, "day"));
    o.day_ends = u64(key_for("offer", i, "day_ends"));
    o.seen = u64(key_for("offer", i, "seen")) != 0;
    s.open.push_back(std::move(o));
  }
  const auto n_sent = u64("offer_sent_count");
  for (std::size_t i = 0; i < n_sent; ++i) {
    const auto kind = key_for("offer_sent", i, "kind");
    s.sent.push_back({require_key(map, key_for("offer_sent", i, "country")),
                      u64(key_for("offer_sent", i, "day")),
                      map.contains(kind) ? code(kind, OfferKind::Count)
                      // Saves from before kinds were kept only marked peace.
                      : map.contains(key_for("offer_sent", i, "peace")) ? OfferKind::Peace
                                                                        : OfferKind::Alliance});
  }
}

/// Market contracts (market.hpp). Optional keys inside v54.
void write_market(std::ostream& out, const MarketState& s) {
  out << "market_hired_count=" << s.hired.size() << '\n';
  for (std::size_t i = 0; i < s.hired.size(); ++i) {
    const auto& h = s.hired[i];
    out << key_for("market_hired", i, "company") << '=' << h.company << '\n';
    out << key_for("market_hired", i, "name") << '=' << h.name << '\n';
    out << key_for("market_hired", i, "hirer") << '=' << h.hirer << '\n';
    out << key_for("market_hired", i, "home") << '=' << h.home << '\n';
    out << key_for("market_hired", i, "home_region") << '=' << h.home_region << '\n';
    out << key_for("market_hired", i, "day_ends") << '=' << h.day_ends << '\n';
    out << key_for("market_hired", i, "fee") << '=' << h.fee_musd << '\n';
  }
  out << "market_order_count=" << s.orders.size() << '\n';
  for (std::size_t i = 0; i < s.orders.size(); ++i) {
    const auto& o = s.orders[i];
    out << key_for("market_order", i, "seller") << '=' << o.seller << '\n';
    out << key_for("market_order", i, "buyer") << '=' << o.buyer << '\n';
    out << key_for("market_order", i, "item") << '=' << o.item << '\n';
    out << key_for("market_order", i, "sets") << '=' << o.sets << '\n';
    out << key_for("market_order", i, "price") << '=' << o.price_musd << '\n';
    out << key_for("market_order", i, "day_arrives") << '=' << o.day_arrives << '\n';
  }
  std::size_t n = 0;
  for (const auto& [buyer, sources] : s.sources) {
    for (const auto& g : sources) {
      out << key_for("market_source", n, "buyer") << '=' << buyer << '\n';
      out << key_for("market_source", n, "seller") << '=' << g.seller << '\n';
      out << key_for("market_source", n, "item") << '=' << g.item << '\n';
      out << key_for("market_source", n, "sets") << '=' << g.sets << '\n';
      out << key_for("market_source", n, "cut") << '=' << (g.cut ? 1 : 0) << '\n';
      out << key_for("market_source", n, "day_cut") << '=' << g.day_cut << '\n';
      ++n;
    }
  }
  out << "market_source_count=" << n << '\n';
}

void read_market(const std::unordered_map<std::string, std::string>& map, MarketState& s) {
  if (!map.contains("market_hired_count")) {
    return;
  }
  const auto u64 = [&](const std::string& key) {
    return parse_u64(require_key(map, key), key.c_str());
  };
  const auto n = u64("market_hired_count");
  for (std::size_t i = 0; i < n; ++i) {
    HiredCompany h;
    h.company = static_cast<std::uint32_t>(u64(key_for("market_hired", i, "company")));
    h.name = require_key(map, key_for("market_hired", i, "name"));
    h.hirer = require_key(map, key_for("market_hired", i, "hirer"));
    h.home = require_key(map, key_for("market_hired", i, "home"));
    h.home_region = require_key(map, key_for("market_hired", i, "home_region"));
    h.day_ends = u64(key_for("market_hired", i, "day_ends"));
    if (const auto fee = map.find(key_for("market_hired", i, "fee")); fee != map.end()) {
      h.fee_musd = parse_f64(fee->second, "market hire fee");
    }
    s.hired.push_back(std::move(h));
  }
  if (!map.contains("market_order_count")) {
    return;
  }
  const auto text = [&](const char* list, std::size_t i, const char* field) -> const std::string& {
    return require_key(map, key_for(list, i, field));
  };
  for (std::size_t i = 0, orders = u64("market_order_count"); i < orders; ++i) {
    GearOrder o;
    o.seller = text("market_order", i, "seller");
    o.buyer = text("market_order", i, "buyer");
    o.item = text("market_order", i, "item");
    o.sets = static_cast<int>(u64(key_for("market_order", i, "sets")));
    o.price_musd = parse_f64(text("market_order", i, "price"), "market order price");
    o.day_arrives = u64(key_for("market_order", i, "day_arrives"));
    s.orders.push_back(std::move(o));
  }
  for (std::size_t i = 0, sources = u64("market_source_count"); i < sources; ++i) {
    GearSource g;
    g.seller = text("market_source", i, "seller");
    g.item = text("market_source", i, "item");
    g.sets = static_cast<int>(u64(key_for("market_source", i, "sets")));
    g.cut = u64(key_for("market_source", i, "cut")) != 0;
    g.day_cut = u64(key_for("market_source", i, "day_cut"));
    s.sources[text("market_source", i, "buyer")].push_back(std::move(g));
  }
}

/// Spies and world standing (espionage.hpp, reputation.hpp). Optional keys
/// inside v54: older saves simply have none.
/// The Security Council and IMF loans (D-053).
void write_bodies(std::ostream& out, const WorldBodiesState& s) {
  const auto put = [&](const char* list, std::size_t i, const char* key, const auto& value) {
    out << key_for(list, i, key) << '=' << value << '\n';
  };
  const auto flag = [](bool b) { return b ? 1 : 0; };
  const auto names = [&](const std::string& list, const std::vector<std::string>& ids) {
    out << list << "_count=" << ids.size() << '\n';
    for (std::size_t i = 0; i < ids.size(); ++i) put(list.c_str(), i, "id", ids[i]);
  };
  out << "council_last_case=" << s.last_case << '\n';
  out << "council_seat_count=" << s.seats.size() << '\n';
  for (std::size_t i = 0; i < s.seats.size(); ++i) {
    put("council_seat", i, "country", s.seats[i].country);
    put("council_seat", i, "permanent", flag(s.seats[i].permanent));
    put("council_seat", i, "from", s.seats[i].from);
    put("council_seat", i, "until", s.seats[i].until);
  }
  out << "council_floor_count=" << s.floor.size() << '\n';
  for (std::size_t i = 0; i < s.floor.size(); ++i) {
    const auto& r = s.floor[i];
    put("council_floor", i, "kind", static_cast<int>(r.kind));
    put("council_floor", i, "proposer", r.proposer);
    put("council_floor", i, "target", r.target);
    put("council_floor", i, "day_vote", r.day_vote);
    put("council_floor", i, "player", static_cast<int>(r.player));
    std::vector<std::string> yes;
    std::vector<std::string> no;
    for (const auto& l : r.lobbied) (l.yes ? yes : no).push_back(l.country);
    names("council_lobbied_yes", yes);
    names("council_lobbied_no", no);
  }
  out << "council_order_count=" << s.orders.size() << '\n';
  for (std::size_t i = 0; i < s.orders.size(); ++i) {
    const auto& o = s.orders[i];
    put("council_order", i, "kind", static_cast<int>(o.kind));
    put("council_order", i, "target", o.target);
    put("council_order", i, "day", o.day);
    put("council_order", i, "until", o.until);
    put("council_order", i, "defied", flag(o.defied));
    names("council_order_by_" + std::to_string(i), o.by);
  }
  out << "council_event_count=" << s.events.size() << '\n';
  for (std::size_t i = 0; i < s.events.size(); ++i) {
    const auto& e = s.events[i];
    put("council_event", i, "day", e.day);
    put("council_event", i, "outcome", static_cast<int>(e.outcome));
    put("council_event", i, "kind", static_cast<int>(e.kind));
    put("council_event", i, "target", e.target);
    put("council_event", i, "country", e.country);
    put("council_event", i, "yes", e.yes);
  }
  out << "imf_loan_count=" << s.loans.size() << '\n';
  for (std::size_t i = 0; i < s.loans.size(); ++i) {
    put("imf_loan", i, "country", s.loans[i].country);
    put("imf_loan", i, "day", s.loans[i].day);
    put("imf_loan", i, "until", s.loans[i].until);
    put("imf_loan", i, "broken", flag(s.loans[i].broken));
  }
  names("council_campaign", s.campaigns);
}

/// A save from before the council gets the seats of the first year. The next
/// election replaces those whose term is over.
void read_bodies(const std::unordered_map<std::string, std::string>& map, WorldState& world) {
  auto& s = world.bodies();
  s = {};
  if (!map.contains("council_seat_count")) {
    seed_council(world);
    return;
  }
  const auto text = [&](const std::string& key) { return require_key(map, key); };
  const auto u64 = [&](const std::string& key) {
    return parse_u64(require_key(map, key), key.c_str());
  };
  const auto code = [&](const std::string& key, auto count) {
    const auto v = u64(key);
    if (v >= static_cast<std::uint64_t>(count)) throw SaveError(key + " out of range");
    return static_cast<decltype(count)>(v);
  };
  const auto number = [&](const std::string& key) {
    const auto v = u64(key);
    if (v > 100000) throw SaveError(key + " out of range");
    return static_cast<int>(v);
  };
  const auto names = [&](const std::string& list) {
    std::vector<std::string> ids;
    const auto count = u64(list + "_count");
    for (std::size_t i = 0; i < count; ++i) ids.push_back(text(key_for(list.c_str(), i, "id")));
    return ids;
  };
  s.last_case = u64("council_last_case");
  const auto seats = u64("council_seat_count");
  for (std::size_t i = 0; i < seats; ++i) {
    s.seats.push_back({text(key_for("council_seat", i, "country")),
                       u64(key_for("council_seat", i, "permanent")) != 0,
                       number(key_for("council_seat", i, "from")),
                       number(key_for("council_seat", i, "until"))});
  }
  const auto floor = u64("council_floor_count");
  if (floor > 1) throw SaveError("council_floor_count out of range");
  for (std::size_t i = 0; i < floor; ++i) {
    Resolution r;
    r.kind = code(key_for("council_floor", i, "kind"), ResolutionKind::Count);
    r.proposer = text(key_for("council_floor", i, "proposer"));
    r.target = text(key_for("council_floor", i, "target"));
    r.day_vote = u64(key_for("council_floor", i, "day_vote"));
    r.player = code(key_for("council_floor", i, "player"), Vote::Count);
    for (auto& id : names("council_lobbied_yes")) r.lobbied.push_back({std::move(id), true});
    for (auto& id : names("council_lobbied_no")) r.lobbied.push_back({std::move(id), false});
    s.floor.push_back(std::move(r));
  }
  const auto orders = u64("council_order_count");
  for (std::size_t i = 0; i < orders; ++i) {
    CouncilOrder o;
    o.kind = code(key_for("council_order", i, "kind"), ResolutionKind::Count);
    o.target = text(key_for("council_order", i, "target"));
    o.day = u64(key_for("council_order", i, "day"));
    o.until = u64(key_for("council_order", i, "until"));
    o.defied = u64(key_for("council_order", i, "defied")) != 0;
    o.by = names("council_order_by_" + std::to_string(i));
    s.orders.push_back(std::move(o));
  }
  const auto events = u64("council_event_count");
  for (std::size_t i = 0; i < events; ++i) {
    s.events.push_back({u64(key_for("council_event", i, "day")),
                        code(key_for("council_event", i, "outcome"), CouncilOutcome::Count),
                        code(key_for("council_event", i, "kind"), ResolutionKind::Count),
                        text(key_for("council_event", i, "target")),
                        text(key_for("council_event", i, "country")),
                        number(key_for("council_event", i, "yes"))});
  }
  const auto loans = u64("imf_loan_count");
  for (std::size_t i = 0; i < loans; ++i) {
    s.loans.push_back({text(key_for("imf_loan", i, "country")), u64(key_for("imf_loan", i, "day")),
                       u64(key_for("imf_loan", i, "until")),
                       u64(key_for("imf_loan", i, "broken")) != 0});
  }
  s.campaigns = names("council_campaign");
}

/// Nuclear weapons (D-052).
void write_nuclear(std::ostream& out, const NuclearState& s) {
  out << "nuclear_count=" << s.arsenals.size() << '\n';
  for (std::size_t i = 0; i < s.arsenals.size(); ++i) {
    const auto& a = s.arsenals[i];
    out << key_for("nuclear", i, "country") << '=' << a.country << '\n';
    out << key_for("nuclear", i, "warheads") << '=' << a.warheads << '\n';
    out << key_for("nuclear", i, "posture") << '=' << static_cast<int>(a.posture) << '\n';
    out << key_for("nuclear", i, "program") << '=' << a.program << '\n';
    out << key_for("nuclear", i, "pursuing") << '=' << (a.pursuing ? 1 : 0) << '\n';
    out << key_for("nuclear", i, "exposed") << '=' << (a.exposed ? 1 : 0) << '\n';
  }
  out << "nuclear_warning_count=" << s.warnings.size() << '\n';
  for (std::size_t i = 0; i < s.warnings.size(); ++i) {
    out << key_for("nuclear_warning", i, "from") << '=' << s.warnings[i].from << '\n';
    out << key_for("nuclear_warning", i, "to") << '=' << s.warnings[i].to << '\n';
    out << key_for("nuclear_warning", i, "until") << '=' << s.warnings[i].until << '\n';
  }
  out << "nuclear_event_count=" << s.events.size() << '\n';
  for (std::size_t i = 0; i < s.events.size(); ++i) {
    const auto& e = s.events[i];
    out << key_for("nuclear_event", i, "day") << '=' << e.day << '\n';
    out << key_for("nuclear_event", i, "kind") << '=' << static_cast<int>(e.kind) << '\n';
    out << key_for("nuclear_event", i, "country") << '=' << e.country << '\n';
    out << key_for("nuclear_event", i, "target") << '=' << e.target << '\n';
    out << key_for("nuclear_event", i, "region") << '=' << e.region << '\n';
  }
}

/// A save from before nuclear weapons gets today's arsenals.
void read_nuclear(const std::unordered_map<std::string, std::string>& map, WorldState& world) {
  auto& s = world.nuclear();
  s = {};
  if (!map.contains("nuclear_count")) {
    seed_arsenals(world);
    return;
  }
  const auto text = [&](const std::string& key) { return require_key(map, key); };
  const auto u64 = [&](const std::string& key) {
    return parse_u64(require_key(map, key), key.c_str());
  };
  const auto positive = [&](const std::string& key, double high) {
    const double v = parse_f64(require_key(map, key), key.c_str());
    if (!(v >= 0.0 && v <= high)) throw SaveError(key + " out of range");
    return v;
  };
  const auto code = [&](const std::string& key, auto count) {
    const auto v = u64(key);
    if (v >= static_cast<std::uint64_t>(count)) throw SaveError(key + " out of range");
    return static_cast<decltype(count)>(v);
  };
  const auto arsenals = u64("nuclear_count");
  for (std::size_t i = 0; i < arsenals; ++i) {
    Arsenal a;
    a.country = text(key_for("nuclear", i, "country"));
    a.warheads = positive(key_for("nuclear", i, "warheads"), 1.0e6);
    a.posture = code(key_for("nuclear", i, "posture"), NuclearPosture::Count);
    a.program = positive(key_for("nuclear", i, "program"), 1.0);
    a.pursuing = u64(key_for("nuclear", i, "pursuing")) != 0;
    a.exposed = u64(key_for("nuclear", i, "exposed")) != 0;
    s.arsenals.push_back(std::move(a));
  }
  const auto warnings = u64("nuclear_warning_count");
  for (std::size_t i = 0; i < warnings; ++i) {
    s.warnings.push_back({text(key_for("nuclear_warning", i, "from")),
                          text(key_for("nuclear_warning", i, "to")),
                          u64(key_for("nuclear_warning", i, "until"))});
  }
  const auto events = u64("nuclear_event_count");
  for (std::size_t i = 0; i < events; ++i) {
    s.events.push_back({u64(key_for("nuclear_event", i, "day")),
                        code(key_for("nuclear_event", i, "kind"), NuclearEventKind::Count),
                        text(key_for("nuclear_event", i, "country")),
                        text(key_for("nuclear_event", i, "target")),
                        text(key_for("nuclear_event", i, "region"))});
  }
}

void write_espionage(std::ostream& out, const EspionageState& s, const ReputationState& rep) {
  out << "spy_network_count=" << s.networks.size() << '\n';
  for (std::size_t i = 0; i < s.networks.size(); ++i) {
    const auto& n = s.networks[i];
    out << key_for("spy_network", i, "owner") << '=' << n.owner << '\n';
    out << key_for("spy_network", i, "target") << '=' << n.target << '\n';
    out << key_for("spy_network", i, "reach") << '=' << n.reach << '\n';
    out << key_for("spy_network", i, "active") << '=' << (n.active ? 1 : 0) << '\n';
    out << key_for("spy_network", i, "op") << '=' << static_cast<int>(n.op) << '\n';
    out << key_for("spy_network", i, "op_ends") << '=' << n.op_ends << '\n';
    out << key_for("spy_network", i, "rest_until") << '=' << n.rest_until << '\n';
  }
  out << "spy_service_count=" << s.services.size() << '\n';
  for (std::size_t i = 0; i < s.services.size(); ++i) {
    out << key_for("spy_service", i, "country") << '=' << s.services[i].country << '\n';
    out << key_for("spy_service", i, "skill") << '=' << s.services[i].skill << '\n';
    out << key_for("spy_service", i, "master") << '=' << (s.services[i].master ? 1 : 0) << '\n';
  }
  out << "spy_report_count=" << s.reports.size() << '\n';
  for (std::size_t i = 0; i < s.reports.size(); ++i) {
    const auto& r = s.reports[i];
    out << key_for("spy_report", i, "day") << '=' << r.day << '\n';
    out << key_for("spy_report", i, "owner") << '=' << r.owner << '\n';
    out << key_for("spy_report", i, "target") << '=' << r.target << '\n';
    out << key_for("spy_report", i, "event") << '=' << static_cast<int>(r.event) << '\n';
    out << key_for("spy_report", i, "op") << '=' << static_cast<int>(r.op) << '\n';
    out << key_for("spy_report", i, "traced") << '=' << (r.traced ? 1 : 0) << '\n';
    out << key_for("spy_report", i, "region") << '=' << r.region << '\n';
  }
  out << "standing_count=" << rep.records.size() << '\n';
  for (std::size_t i = 0; i < rep.records.size(); ++i) {
    const auto& r = rep.records[i];
    out << key_for("standing", i, "country") << '=' << r.country << '\n';
    out << key_for("standing", i, "value") << '=' << r.standing << '\n';
    out << key_for("standing", i, "deed") << '=' << static_cast<int>(r.deed) << '\n';
    out << key_for("standing", i, "toward") << '=' << r.toward << '\n';
    out << key_for("standing", i, "day") << '=' << r.day << '\n';
  }
}

void read_espionage(const std::unordered_map<std::string, std::string>& map, EspionageState& s,
                    ReputationState& rep) {
  s = {};
  rep = {};
  const auto text = [&](const std::string& key) { return require_key(map, key); };
  const auto u64 = [&](const std::string& key) {
    return parse_u64(require_key(map, key), key.c_str());
  };
  const auto code = [&](const std::string& key, auto count) {
    const auto v = u64(key);
    if (v >= static_cast<std::uint64_t>(count)) {
      throw SaveError(key + " out of range");
    }
    return static_cast<decltype(count)>(v);
  };
  const auto within = [&](const std::string& key, double low) {
    const double v = parse_f64(require_key(map, key), key.c_str());
    if (v < low || v > 1.0) {
      throw SaveError(key + " out of range");
    }
    return v;
  };
  if (map.contains("spy_network_count")) {
    const auto networks = u64("spy_network_count");
    for (std::size_t i = 0; i < networks; ++i) {
      SpyNetwork n;
      n.owner = text(key_for("spy_network", i, "owner"));
      n.target = text(key_for("spy_network", i, "target"));
      n.reach = within(key_for("spy_network", i, "reach"), 0.0);
      n.active = u64(key_for("spy_network", i, "active")) != 0;
      n.op = code(key_for("spy_network", i, "op"), SpyOp::Count);
      n.op_ends = u64(key_for("spy_network", i, "op_ends"));
      n.rest_until = u64(key_for("spy_network", i, "rest_until"));
      s.networks.push_back(std::move(n));
    }
    const auto services = u64("spy_service_count");
    for (std::size_t i = 0; i < services; ++i) {
      s.services.push_back({text(key_for("spy_service", i, "country")),
                            within(key_for("spy_service", i, "skill"), 0.0),
                            u64(key_for("spy_service", i, "master")) != 0});
    }
    const auto reports = u64("spy_report_count");
    for (std::size_t i = 0; i < reports; ++i) {
      SpyReport r;
      r.day = u64(key_for("spy_report", i, "day"));
      r.owner = text(key_for("spy_report", i, "owner"));
      r.target = text(key_for("spy_report", i, "target"));
      r.event = code(key_for("spy_report", i, "event"), SpyEvent::Count);
      r.op = code(key_for("spy_report", i, "op"), SpyOp::Count);
      r.traced = u64(key_for("spy_report", i, "traced")) != 0;
      r.region = text(key_for("spy_report", i, "region"));
      s.reports.push_back(std::move(r));
    }
  }
  if (map.contains("standing_count")) {
    const auto n = u64("standing_count");
    for (std::size_t i = 0; i < n; ++i) {
      StandingRecord r;
      r.country = text(key_for("standing", i, "country"));
      r.standing = within(key_for("standing", i, "value"), -1.0);
      r.deed = code(key_for("standing", i, "deed"), Deed::Count);
      r.toward = text(key_for("standing", i, "toward"));
      r.day = u64(key_for("standing", i, "day"));
      rep.records.push_back(std::move(r));
    }
  }
}

void read_forces(const std::unordered_map<std::string, std::string>& map, ForcesState& f) {
  f.clear();
  const auto u64 = [&](const std::string& key) { return parse_u64(require_key(map, key), key.c_str()); };
  const auto i64 = [&](const std::string& key) { return parse_i64(require_key(map, key), key.c_str()); };
  const auto f64 = [&](const std::string& key) { return parse_f64(require_key(map, key), key.c_str()); };
  const auto n_comp = static_cast<std::size_t>(u64("company_count"));
  for (std::size_t i = 0; i < n_comp; ++i) {
    Company c;
    c.id = static_cast<std::uint32_t>(u64(key_for("company", i, "id")));
    c.owner = require_key(map, key_for("company", i, "owner"));
    c.name = require_key(map, key_for("company", i, "name"));
    c.region = require_key(map, key_for("company", i, "region"));
    const auto units = split_kinds(require_key(map, key_for("company", i, "units")), ',',
                                   c.units.size(), "company units");
    for (std::size_t k = 0; k < units.size(); ++k) {
      c.units[k] = static_cast<std::uint16_t>(parse_u64(units[k], "company units"));
    }
    c.troops = static_cast<int>(i64(key_for("company", i, "troops")));
    c.vehicles = static_cast<int>(i64(key_for("company", i, "vehicles")));
    c.experience = f64(key_for("company", i, "experience"));
    c.morale = f64(key_for("company", i, "morale"));
    const auto order = u64(key_for("company", i, "order"));
    if (order > static_cast<std::uint64_t>(CompanyOrder::Retreat)) {
      throw SaveError("company order out of range");
    }
    c.order = static_cast<CompanyOrder>(order);
    c.path = split_list(require_key(map, key_for("company", i, "path")), ';');
    c.progress_km = f64(key_for("company", i, "progress"));
    c.training_days = static_cast<std::uint32_t>(u64(key_for("company", i, "training")));
    c.engagement = static_cast<std::uint32_t>(u64(key_for("company", i, "engagement")));
    // v49: wounded men and the lead squad (fix log item 7). Older saves have
    // neither: nobody wounded, squad named at the next battle.
    if (const auto w = map.find(key_for("company", i, "wounded")); w != map.end()) {
      c.wounded = static_cast<int>(parse_i64(w->second, "company wounded"));
      if (c.wounded < 0) {
        throw SaveError("company wounded out of range");
      }
    }
    if (const auto sq = map.find(key_for("company", i, "squad")); sq != map.end()) {
      for (const auto& entry : split_list(sq->second, ';')) {
        const auto parts = split_list(entry, '|');
        if (parts.size() != 4) {
          throw SaveError("company squad member malformed");
        }
        SquadMember m;
        m.name = parts[0];
        const auto role = parse_u64(parts[1], "squad role");
        if (role > 255) {
          throw SaveError("squad role out of range");
        }
        m.role = static_cast<std::uint8_t>(role);
        m.health01 = parse_f64(parts[2], "squad health");
        m.experience01 = parse_f64(parts[3], "squad experience");
        c.lead_squad.push_back(std::move(m));
      }
    }
    // Spot inside the region and sector moves (absent in older saves).
    if (const auto it = map.find(key_for("company", i, "site_region")); it != map.end()) {
      c.site_region = it->second;
      const auto site = split_list(require_key(map, key_for("company", i, "site")), ',');
      const auto move = split_list(require_key(map, key_for("company", i, "site_move")), ',');
      if (site.size() != 2 || move.size() != 4) throw SaveError("company site size mismatch");
      c.site_lat = parse_f64(site[0], "company site");
      c.site_lon = parse_f64(site[1], "company site");
      c.site_moving = parse_u64(move[0], "company site move") != 0;
      c.site_to_lat = parse_f64(move[1], "company site move");
      c.site_to_lon = parse_f64(move[2], "company site move");
      c.site_progress_km = parse_f64(move[3], "company site move");
    }
    // D-055 (absent in older saves): standard gear and an empty record.
    if (const auto it = map.find(key_for("company", i, "gear")); it != map.end()) {
      const auto gear = split_kinds(it->second, ';', c.gear.size(), "company gear");
      std::copy(gear.begin(), gear.end(), c.gear.begin());
      const auto record = split_list(require_key(map, key_for("company", i, "record")), ',');
      if (record.size() != 3) {
        throw SaveError("company record size mismatch");
      }
      c.favored = parse_u64(record[0], "company favored") != 0;
      c.battles = static_cast<int>(parse_u64(record[1], "company battles"));
      c.wins = static_cast<int>(parse_u64(record[2], "company wins"));
      c.honours = split_list(require_key(map, key_for("company", i, "honours")), ';');
    }
    if (const auto it = map.find(key_for("company", i, "fleet")); it != map.end()) {
      c.fleet = static_cast<std::uint32_t>(parse_u64(it->second, "company fleet"));
      c.sea_target = require_key(map, key_for("company", i, "sea_target"));
    }
    f.companies().push_back(std::move(c));
  }
  read_equipment(map, f);
  read_fleets(map, f);
  const auto n_eng = static_cast<std::size_t>(u64("engagement_count"));
  for (std::size_t i = 0; i < n_eng; ++i) {
    Engagement e;
    e.id = static_cast<std::uint32_t>(u64(key_for("engagement", i, "id")));
    e.region = require_key(map, key_for("engagement", i, "region"));
    e.attacker = static_cast<std::uint32_t>(u64(key_for("engagement", i, "attacker")));
    e.defender = static_cast<std::uint32_t>(u64(key_for("engagement", i, "defender")));
    e.attacker_country = require_key(map, key_for("engagement", i, "attacker_country"));
    e.defender_country = require_key(map, key_for("engagement", i, "defender_country"));
    e.garrison_troops = static_cast<int>(i64(key_for("engagement", i, "garrison")));
    e.seed = u64(key_for("engagement", i, "seed"));
    e.day_started = u64(key_for("engagement", i, "day"));
    e.awaiting_player = u64(key_for("engagement", i, "awaiting")) != 0;
    // v48: engagements against a region's rebels. v47 saves have none.
    if (const auto rb = map.find(key_for("engagement", i, "rebels")); rb != map.end()) {
      e.rebels = parse_u64(rb->second, "engagement rebels") != 0;
    }
    if (const auto pl = map.find(key_for("engagement", i, "place")); pl != map.end()) {
      e.place = pl->second;
    }
    f.engagements().push_back(std::move(e));
  }
  // v50: wars AI countries declared (fix log item 8). Older saves have none.
  if (const auto wd = map.find("war_declaration_count"); wd != map.end()) {
    const auto n_decl = static_cast<std::size_t>(parse_u64(wd->second, "war_declaration_count"));
    for (std::size_t i = 0; i < n_decl; ++i) {
      WarDeclaration d;
      d.day = u64(key_for("war_declaration", i, "day"));
      d.aggressor = require_key(map, key_for("war_declaration", i, "aggressor"));
      d.target = require_key(map, key_for("war_declaration", i, "target"));
      const auto reason = u64(key_for("war_declaration", i, "reason"));
      if (reason > static_cast<std::uint64_t>(WarReason::Opportunism)) {
        throw SaveError("war declaration reason out of range");
      }
      d.reason = static_cast<WarReason>(reason);
      f.war_declarations().push_back(std::move(d));
    }
  }
  // v51: grievances, crises and war goals. Older saves have none.
  const auto war_reason = [&](const std::string& key) {
    const auto reason = u64(key);
    if (reason > static_cast<std::uint64_t>(WarReason::Opportunism)) {
      throw SaveError("war reason out of range");
    }
    return static_cast<WarReason>(reason);
  };
  if (const auto gc = map.find("grievance_count"); gc != map.end()) {
    const auto n = static_cast<std::size_t>(parse_u64(gc->second, "grievance_count"));
    for (std::size_t i = 0; i < n; ++i) {
      Grievance g;
      g.aggressor = require_key(map, key_for("grievance", i, "aggressor"));
      g.target = require_key(map, key_for("grievance", i, "target"));
      g.reason = war_reason(key_for("grievance", i, "reason"));
      g.value = f64(key_for("grievance", i, "value"));
      f.grievances().push_back(std::move(g));
    }
  }
  if (const auto cc = map.find("crisis_count"); cc != map.end()) {
    const auto n = static_cast<std::size_t>(parse_u64(cc->second, "crisis_count"));
    for (std::size_t i = 0; i < n; ++i) {
      Crisis c;
      c.id = static_cast<std::uint32_t>(u64(key_for("crisis", i, "id")));
      c.aggressor = require_key(map, key_for("crisis", i, "aggressor"));
      c.target = require_key(map, key_for("crisis", i, "target"));
      c.reason = war_reason(key_for("crisis", i, "reason"));
      c.day_started = u64(key_for("crisis", i, "day_started"));
      c.day_ends = u64(key_for("crisis", i, "day_ends"));
      c.grievance = f64(key_for("crisis", i, "grievance"));
      // Optional (D-045): a save from before the player could answer a crisis
      // has none of these.
      const auto has = [&](const char* field) { return map.count(key_for("crisis", i, field)) > 0; };
      if (has("talks_day")) {
        c.talks_day = u64(key_for("crisis", i, "talks_day"));
        c.talks_relief = f64(key_for("crisis", i, "talks_relief"));
      }
      if (has("deal_relief")) c.deal_relief = f64(key_for("crisis", i, "deal_relief"));
      c.stood_firm = has("stood_firm") && u64(key_for("crisis", i, "stood_firm")) != 0;
      if (has("guarantor")) c.guarantor = require_key(map, key_for("crisis", i, "guarantor"));
      f.crises().push_back(std::move(c));
    }
  }
  if (const auto oc = map.find("crisis_outcome_count"); oc != map.end()) {
    const auto n = static_cast<std::size_t>(parse_u64(oc->second, "crisis_outcome_count"));
    for (std::size_t i = 0; i < n; ++i) {
      CrisisOutcome o;
      o.day = u64(key_for("crisis_outcome", i, "day"));
      o.aggressor = require_key(map, key_for("crisis_outcome", i, "aggressor"));
      o.target = require_key(map, key_for("crisis_outcome", i, "target"));
      o.reason = war_reason(key_for("crisis_outcome", i, "reason"));
      const auto how = u64(key_for("crisis_outcome", i, "how"));
      if (how > static_cast<std::uint64_t>(CrisisEnd::TargetStruck)) {
        throw SaveError("crisis outcome out of range");
      }
      o.how = static_cast<CrisisEnd>(how);
      o.respite_until = u64(key_for("crisis_outcome", i, "respite_until"));
      o.guarantor = require_key(map, key_for("crisis_outcome", i, "guarantor"));
      f.crisis_outcomes().push_back(std::move(o));
    }
  }
  if (const auto pc = map.find("peace_count"); pc != map.end()) {
    const auto n = static_cast<std::size_t>(parse_u64(pc->second, "peace_count"));
    for (std::size_t i = 0; i < n; ++i) {
      PeaceSigned p;
      p.day = u64(key_for("peace", i, "day"));
      p.a = require_key(map, key_for("peace", i, "a"));
      p.b = require_key(map, key_for("peace", i, "b"));
      p.a_gained = static_cast<int>(u64(key_for("peace", i, "a_gained")));
      p.b_gained = static_cast<int>(u64(key_for("peace", i, "b_gained")));
      f.peaces().push_back(std::move(p));
    }
  }
  if (const auto wg = map.find("war_goal_count"); wg != map.end()) {
    const auto n = static_cast<std::size_t>(parse_u64(wg->second, "war_goal_count"));
    for (std::size_t i = 0; i < n; ++i) {
      WarGoal g;
      g.aggressor = require_key(map, key_for("war_goal", i, "aggressor"));
      g.target = require_key(map, key_for("war_goal", i, "target"));
      g.reason = war_reason(key_for("war_goal", i, "reason"));
      g.day = u64(key_for("war_goal", i, "day"));
      const std::string list = require_key(map, key_for("war_goal", i, "regions"));
      if (!list.empty()) {
        g.regions = split_list(list, ';');
      }
      f.war_goals().push_back(std::move(g));
    }
  }
  const auto n_site = static_cast<std::size_t>(u64("site_count"));
  for (std::size_t i = 0; i < n_site; ++i) {
    const auto region = require_key(map, key_for("site", i, "region"));
    SiteLevels lv{};
    const auto levels = split_kinds(require_key(map, key_for("site", i, "levels")), ',',
                                    lv.size(), "site levels");
    for (std::size_t k = 0; k < levels.size(); ++k) {
      const auto v = parse_u64(levels[k], "site level");
      if (v > static_cast<std::uint64_t>(k_max_site_level)) {
        throw SaveError("site level out of range");
      }
      lv[k] = static_cast<std::uint8_t>(v);
    }
    f.sites()[region] = lv;
  }
  if (const auto dc = map.find("depot_count"); dc != map.end()) {
    const auto n_depot = static_cast<std::size_t>(parse_u64(dc->second, "depot_count"));
    auto& depots = f.depots();
    for (std::size_t i = 0; i < n_depot; ++i) {
      depots.push_back(require_key(map, key_for("depot", i, "region")));
    }
    std::sort(depots.begin(), depots.end());
    depots.erase(std::unique(depots.begin(), depots.end()), depots.end());
  }
  read_uprisings(map, f);
  if (const auto oc = map.find("occupation_count"); oc != map.end()) {
    const auto n_occ = static_cast<std::size_t>(parse_u64(oc->second, "occupation_count"));
    for (std::size_t i = 0; i < n_occ; ++i) {
      Occupation o;
      o.region = require_key(map, key_for("occupation", i, "region"));
      o.owner = require_key(map, key_for("occupation", i, "owner"));
      o.holder = require_key(map, key_for("occupation", i, "holder"));
      o.day = u64(key_for("occupation", i, "day"));
      f.occupations().push_back(std::move(o));
    }
    std::sort(f.occupations().begin(), f.occupations().end(),
              [](const Occupation& a, const Occupation& b) { return a.region < b.region; });
  }
  const auto n_names = static_cast<std::size_t>(u64("name_counter_count"));
  for (std::size_t i = 0; i < n_names; ++i) {
    f.name_counters()[require_key(map, key_for("name_counter", i, "key"))] =
        static_cast<std::uint32_t>(u64(key_for("name_counter", i, "value")));
  }
  f.set_counters(static_cast<std::uint32_t>(u64("forces_next_company")),
                 static_cast<std::uint32_t>(u64("forces_next_engagement")), u64("forces_day"));
}

} // namespace

namespace {

// v51: per-country inertia state and government (docs/INERTIA_ARCHITECTURE.md),
// and per-region war damage.
void write_inertia(std::ostream& out, const WorldState& world) {
  const auto list = [&](const auto& values) {
    std::string text;
    for (std::size_t k = 0; k < values.size(); ++k) {
      std::ostringstream one;
      one << std::hexfloat << std::setprecision(13) << values[k];
      text += (k ? "," : "") + one.str();
    }
    return text;
  };
  for (std::size_t i = 0; i < world.countries().size(); ++i) {
    const auto& c = world.countries()[i];
    const auto& n = c.inertia;
    out << key_for("inertia", i, "seeded") << '=' << (n.seeded ? 1 : 0) << '\n';
    out << key_for("inertia", i, "mass") << '=' << n.mass << '\n';
    out << key_for("inertia", i, "effort") << '=' << list(n.effort) << '\n';
    out << key_for("inertia", i, "input_start") << '=' << list(n.input_start) << '\n';
    out << key_for("inertia", i, "stocks") << '=' << n.industrial_depth << ','
        << n.institutional_trust << ',' << n.doctrine << ',' << n.war_exhaustion << '\n';
    out << key_for("inertia", i, "ratchet_tier") << '=';
    for (std::size_t k = 0; k < n.ratchet_tier.size(); ++k) {
      out << (k ? "," : "") << static_cast<int>(n.ratchet_tier[k]);
    }
    out << '\n';
    out << key_for("inertia", i, "ratchet_day") << '=';
    for (std::size_t k = 0; k < n.ratchet_day.size(); ++k) {
      out << (k ? "," : "") << n.ratchet_day[k];
    }
    out << '\n';
    out << key_for("inertia", i, "gravity") << '=' << n.gravity_slow << ',' << n.gravity_start
        << '\n';
    out << key_for("inertia", i, "anchor") << '=' << list(n.anchor) << '\n';
    out << key_for("inertia", i, "start_sliders") << '=' << list(n.start_sliders) << '\n';
    // D-058 (optional keys): the starting army, its budget, and the workers
    // soldiers beyond it took.
    if (n.army_start >= 0.0) {
      out << key_for("inertia", i, "army_base") << '=' << n.army_start << ','
          << n.army_start_budget << ',' << n.army_labour << '\n';
    }
    out << key_for("government", i, "capital") << '=' << c.government.political_capital << '\n';
    out << key_for("government", i, "cooldown") << '=' << c.government.cooldown_days << '\n';
    out << key_for("government", i, "laws") << '=';
    for (std::size_t k = 0; k < c.government.adopted.size(); ++k) {
      out << (k ? ";" : "") << c.government.adopted[k];
    }
    out << '\n';
    // v53: law day counters and an early repeal's pending trust hit.
    out << key_for("government", i, "law_days") << '=';
    for (std::size_t k = 0; k < c.government.adopted.size(); ++k) {
      out << (k ? "," : "")
          << (k < c.government.days_in_force.size() ? c.government.days_in_force[k] : 0u);
    }
    out << '\n';
    out << key_for("government", i, "since_change") << '=' << c.government.days_since_change
        << '\n';
    out << key_for("government", i, "trust_hit") << '=' << c.government.pending_trust_hit
        << '\n';
    // Fix log item 20 (optional keys): regime and faction support.
    if (c.politics.seeded) {
      out << key_for("politics", i, "regime") << '=' << static_cast<unsigned>(c.politics.regime)
          << '\n';
      out << key_for("politics", i, "support") << '=';
      for (std::size_t k = 0; k < c.politics.support.size(); ++k) {
        out << (k ? "," : "") << c.politics.support[k];
      }
      out << '\n';
      const auto& p = c.politics;
      out << key_for("politics", i, "clock") << '=' << p.next_election_day << ','
          << p.low_approval_days << ',' << p.opposition_days << ',' << p.coup_risk_days << ','
          << p.crackdown_cooldown << ',' << static_cast<unsigned>(p.personality) << '\n';
    }
  }
}

void read_inertia(const std::unordered_map<std::string, std::string>& map, WorldState& world) {
  const auto f64 = [&](const std::string& key) { return parse_f64(require_key(map, key), key.c_str()); };
  const auto doubles = [&](const std::string& key, std::size_t count) {
    const auto parts = split_list(require_key(map, key), ',');
    if (parts.size() != count) {
      throw SaveError(std::string{"wrong number of values for "} + key);
    }
    std::vector<double> values;
    for (const auto& p : parts) {
      values.push_back(parse_f64(p, key.c_str()));
    }
    return values;
  };
  for (std::size_t i = 0; i < world.countries().size(); ++i) {
    auto& c = world.countries()[i];
    auto& n = c.inertia;
    n.seeded = parse_u64(require_key(map, key_for("inertia", i, "seeded")), "inertia seeded") != 0;
    n.mass = f64(key_for("inertia", i, "mass"));
    const auto effort = doubles(key_for("inertia", i, "effort"), k_engine_count);
    const auto start = doubles(key_for("inertia", i, "input_start"), k_engine_count);
    for (std::size_t k = 0; k < k_engine_count; ++k) {
      n.effort[k] = effort[k];
      n.input_start[k] = start[k];
    }
    const auto stocks = doubles(key_for("inertia", i, "stocks"), 4);
    n.industrial_depth = stocks[0];
    n.institutional_trust = stocks[1];
    n.doctrine = stocks[2];
    n.war_exhaustion = stocks[3];
    for (const double v : {n.mass, n.industrial_depth, n.institutional_trust, n.doctrine,
                           n.war_exhaustion}) {
      if (v < 0.0 || v > 1.0) {
        throw SaveError("inertia value out of range");
      }
    }
    const auto tiers = split_kinds(require_key(map, key_for("inertia", i, "ratchet_tier")), ',',
                                   k_ratchet_count, "inertia ratchet");
    const auto days = split_list(require_key(map, key_for("inertia", i, "ratchet_day")), ',');
    if (days.size() != tiers.size()) {
      throw SaveError("inertia ratchet size mismatch");
    }
    for (std::size_t k = 0; k < tiers.size(); ++k) {
      const auto tier = parse_u64(tiers[k], "ratchet tier");
      if (tier > 2) {
        throw SaveError("ratchet tier out of range");
      }
      n.ratchet_tier[k] = static_cast<std::uint8_t>(tier);
      n.ratchet_day[k] = parse_u64(days[k], "ratchet day");
    }
    const auto gravity = doubles(key_for("inertia", i, "gravity"), 2);
    n.gravity_slow = gravity[0];
    n.gravity_start = gravity[1];
    // v52: the stocks' calibration anchors. A v51 save has seeded no country
    // (the stocks only started moving in v52), so the anchors are the stocks.
    if (const auto it = map.find(key_for("inertia", i, "anchor")); it != map.end()) {
      const auto anchor = doubles(key_for("inertia", i, "anchor"), 3);
      for (std::size_t k = 0; k < 3; ++k) {
        if (anchor[k] < 0.0 || anchor[k] > 1.0) {
          throw SaveError("inertia anchor out of range");
        }
        n.anchor[k] = anchor[k];
      }
    } else {
      n.anchor = {n.industrial_depth, n.institutional_trust, n.doctrine};
    }
    // v54: the program sliders at calibration. Older saves take today's.
    if (const auto it = map.find(key_for("inertia", i, "start_sliders")); it != map.end()) {
      const auto start_sliders = doubles(key_for("inertia", i, "start_sliders"), 7);
      for (std::size_t k = 0; k < 7; ++k) {
        if (start_sliders[k] < 0.0 || start_sliders[k] > 1.0) {
          throw SaveError("inertia start_sliders out of range");
        }
        n.start_sliders[k] = start_sliders[k];
      }
    } else {
      n.start_sliders = inertia_start_sliders(c);
    }
    if (const auto it = map.find(key_for("inertia", i, "army_base")); it != map.end()) {
      const auto army = doubles(key_for("inertia", i, "army_base"), 3);
      for (const double v : army) {
        if (v < 0.0 || v > 1.0) {
          throw SaveError("inertia army_base out of range");
        }
      }
      n.army_start = army[0];
      n.army_start_budget = army[1];
      n.army_labour = army[2];
    }
    c.government.political_capital = f64(key_for("government", i, "capital"));
    if (c.government.political_capital < 0.0) {
      throw SaveError("political capital out of range");
    }
    c.government.cooldown_days = static_cast<std::uint32_t>(
        parse_u64(require_key(map, key_for("government", i, "cooldown")), "government cooldown"));
    c.government.adopted.clear();
    const std::string laws = require_key(map, key_for("government", i, "laws"));
    if (!laws.empty()) {
      c.government.adopted = split_list(laws, ';');
    }
    c.government.days_in_force.assign(c.government.adopted.size(), 0);
    c.government.days_since_change = GovernmentState::k_no_change;
    c.government.pending_trust_hit = 0.0;
    if (const auto it = map.find(key_for("government", i, "law_days")); it != map.end()) {
      const auto parts = it->second.empty() ? std::vector<std::string>{}
                                            : split_list(it->second, ',');
      if (parts.size() != c.government.adopted.size()) {
        throw SaveError("government law_days size mismatch");
      }
      for (std::size_t k = 0; k < parts.size(); ++k) {
        c.government.days_in_force[k] =
            static_cast<std::uint32_t>(parse_u64(parts[k], "government law_days"));
      }
      c.government.days_since_change = static_cast<std::uint32_t>(parse_u64(
          require_key(map, key_for("government", i, "since_change")), "government since_change"));
      c.government.pending_trust_hit = f64(key_for("government", i, "trust_hit"));
      if (c.government.pending_trust_hit < 0.0) {
        throw SaveError("government trust_hit out of range");
      }
    }
    const auto prices_key = key_for("country", i, "domestic_prices");
    if (map.find(prices_key) != map.end()) {
      const auto prices = doubles(prices_key, 3);
      for (const double price : prices) {
        if (!(price >= 0.0)) {
          throw SaveError("country domestic_prices out of range");
        }
      }
      c.domestic_food_price = prices[0];
      c.domestic_energy_price = prices[1];
      c.domestic_materials_price = prices[2];
    }
    // Fix log item 20: saves without politics keep Hybrid and even support,
    // unseeded, so they play on as before.
    c.politics = PoliticsState{};
    if (const auto it = map.find(key_for("politics", i, "regime")); it != map.end()) {
      const auto regime = parse_u64(it->second, "politics regime");
      if (regime >= k_regime_count) {
        throw SaveError("politics regime out of range");
      }
      c.politics.regime = static_cast<Regime>(regime);
      const auto support = split_kinds(require_key(map, key_for("politics", i, "support")), ',',
                                       k_faction_count, "politics support");
      for (std::size_t k = 0; k < support.size(); ++k) {
        const double share = parse_f64(support[k], "politics support");
        if (share < 0.0 || share > 1.0) {
          throw SaveError("politics support out of range");
        }
        c.politics.support[k] = share;
      }
      c.politics.seeded = true;
      // Step 2 clocks (optional within politics: absent on step-1 saves).
      if (const auto ck = map.find(key_for("politics", i, "clock")); ck != map.end()) {
        const auto parts = split_list(ck->second, ',');
        if (parts.size() != 6) {
          throw SaveError("politics clock size mismatch");
        }
        auto& p = c.politics;
        p.next_election_day = parse_u64(parts[0], "politics clock");
        p.low_approval_days = static_cast<std::uint32_t>(parse_u64(parts[1], "politics clock"));
        p.opposition_days = static_cast<std::uint32_t>(parse_u64(parts[2], "politics clock"));
        p.coup_risk_days = static_cast<std::uint32_t>(parse_u64(parts[3], "politics clock"));
        p.crackdown_cooldown = static_cast<std::uint32_t>(parse_u64(parts[4], "politics clock"));
        const auto personality = parse_u64(parts[5], "politics clock");
        if (personality > 0xFF) {
          throw SaveError("politics personality out of range");
        }
        p.personality = static_cast<std::uint8_t>(personality);
      }
    }
  }
  for (std::size_t i = 0; i < world.regions().size(); ++i) {
    auto& r = world.regions()[i];
    r.war_damage = f64(key_for("region", i, "war_damage"));
    if (r.war_damage < 0.0 || r.war_damage > 1.0) {
      throw SaveError("region war_damage out of range");
    }
    if (const auto it = map.find(key_for("region", i, "grievances")); it != map.end()) {
      // A save from before a cause was added holds fewer; the rest are 0.
      const auto parts = split_list(it->second, ',');
      if (parts.size() > r.grievances.size()) {
        throw SaveError("region grievances size mismatch");
      }
      for (std::size_t k = 0; k < parts.size(); ++k) {
        r.grievances[k] = parse_f64(parts[k], "region grievances");
      }
    }
    const auto goods_key = key_for("region", i, "goods_yield");
    if (map.find(goods_key) != map.end()) {
      const auto yields = doubles(goods_key, r.goods_yield.size());
      for (std::size_t g = 0; g < yields.size(); ++g) {
        if (!(yields[g] >= 0.0)) {
          throw SaveError("region goods_yield out of range");
        }
        r.goods_yield[g] = yields[g];
      }
      r.goods_yield_set = true;
    }
  }
}

} // namespace

std::string serialize_simulation(const Simulation& sim) {
  const auto& clock = sim.clock();
  const auto& start = clock.start_date();
  const auto& current = clock.current_date();
  const auto& world = sim.world();

  std::ostringstream out;
  out << k_magic << '\n';
  out << "version=" << k_format_version << '\n';
  out << "start_year=" << start.year << '\n';
  out << "start_month=" << static_cast<unsigned>(start.month) << '\n';
  out << "start_day=" << static_cast<unsigned>(start.day) << '\n';
  out << "current_year=" << current.year << '\n';
  out << "current_month=" << static_cast<unsigned>(current.month) << '\n';
  out << "current_day=" << static_cast<unsigned>(current.day) << '\n';
  out << "day_index=" << clock.day_index() << '\n';
  out << "paused=" << (clock.paused() ? 1 : 0) << '\n';
  out << "speed=" << clock.speed() << '\n';
  out << "rng_state=" << sim.rng().state() << '\n';
  out << "player_country=" << world.player_country() << '\n';

  out << "country_count=" << world.country_count() << '\n';
  out << std::hexfloat << std::setprecision(13);
  for (std::size_t i = 0; i < world.countries().size(); ++i) {
    const auto& c = world.countries()[i];
    out << key_for("country", i, "id") << '=' << c.id << '\n';
    out << key_for("country", i, "name") << '=' << c.name << '\n';
    out << key_for("country", i, "iso2") << '=' << c.iso2 << '\n';
    out << key_for("country", i, "capital_region") << '=' << c.capital_region << '\n';
    out << key_for("country", i, "treasury") << '=' << c.treasury << '\n';
    out << key_for("country", i, "debt") << '=' << c.debt << '\n';
    // D-059: tomorrow's inflation, tax and faction support read a price above
    // normal. Optional: absent while nothing is short.
    if (c.domestic_food_price > 1.0 || c.domestic_energy_price > 1.0 ||
        c.domestic_materials_price > 1.0) {
      out << key_for("country", i, "domestic_prices") << '=' << c.domestic_food_price << ','
          << c.domestic_energy_price << ',' << c.domestic_materials_price << '\n';
    }
    out << key_for("country", i, "debt_repayment") << '=' << c.debt_repayment << '\n';
    out << key_for("country", i, "spending_level") << '=' << c.spending_level << '\n';
    out << key_for("country", i, "tax_rate") << '=' << c.tax_rate << '\n';
    out << key_for("country", i, "military_spending") << '=' << c.military_spending << '\n';
    out << key_for("country", i, "army_strength") << '=' << c.army_strength << '\n';
    out << key_for("country", i, "readiness") << '=' << c.readiness << '\n';
    out << key_for("country", i, "macro_capital") << '=' << c.macro.capital << '\n';
    out << key_for("country", i, "macro_tfp") << '=' << c.macro.tfp << '\n';
    out << key_for("country", i, "macro_natural_unemployment") << '='
        << c.macro.natural_unemployment << '\n';
    out << key_for("country", i, "macro_expected_inflation") << '='
        << c.macro.expected_inflation << '\n';
    out << key_for("country", i, "macro_policy_rate") << '=' << c.macro.policy_rate << '\n';
    out << key_for("country", i, "macro_output_gap") << '=' << c.macro.output_gap << '\n';
    out << key_for("country", i, "macro_days_since_settle") << '='
        << c.macro.days_since_settle << '\n';
    out << key_for("country", i, "macro_potential_growth") << '='
        << c.macro.potential_growth << '\n';
    out << key_for("country", i, "macro_revenue_scale") << '=' << c.macro.revenue_scale << '\n';
    out << key_for("country", i, "macro_cost_scale") << '=' << c.macro.cost_scale << '\n';
    out << key_for("country", i, "macro_military_scale") << '=' << c.macro.military_scale
        << '\n';
    out << key_for("country", i, "macro_start_output_per_person") << '='
        << c.macro.start_output_per_person << '\n';
    out << key_for("country", i, "macro_start_debt_ratio") << '=' << c.macro.start_debt_ratio
        << '\n';
    out << key_for("country", i, "tax_revenue_share") << '=' << c.tax_revenue_share << '\n';
    // External sector (stage 5, v45).
    {
      const ExternalState& x = c.external;
      out << key_for("country", i, "ext_export_share0") << '=' << x.export_share0 << '\n';
      out << key_for("country", i, "ext_import_share0") << '=' << x.import_share0 << '\n';
      out << key_for("country", i, "ext_income_share0") << '=' << x.income_share0 << '\n';
      out << key_for("country", i, "ext_current_account0") << '=' << x.current_account0
          << '\n';
      out << key_for("country", i, "ext_reserves0") << '=' << x.reserves0 << '\n';
      out << key_for("country", i, "ext_reserves") << '=' << x.reserves << '\n';
      out << key_for("country", i, "ext_real_rate0") << '=' << x.real_rate0 << '\n';
      out << key_for("country", i, "ext_premium0") << '=' << x.premium0 << '\n';
      out << key_for("country", i, "ext_rates_set") << '=' << (x.rates_set ? 1 : 0) << '\n';
      out << key_for("country", i, "ext_real_fx") << '=' << x.real_fx << '\n';
      out << key_for("country", i, "ext_nominal_fx") << '=' << x.nominal_fx << '\n';
      out << key_for("country", i, "ext_trade_demand") << '=' << x.net_exports << '\n';
      out << key_for("country", i, "ext_world_weight") << '=' << x.world_weight << '\n';
    }
    // Sector accounts and supply chains (stage 6a, v46).
    {
      const IndustryState& ind = c.industry;
      for (std::size_t k = 0; k < k_sector_count; ++k) {
        out << key_for("country", i, ("ind_share" + std::to_string(k)).c_str()) << '='
            << ind.shares[k] << '\n';
      }
      out << key_for("country", i, "ind_import_penetration") << '='
          << ind.import_penetration << '\n';
      out << key_for("country", i, "ind_blocked0") << '=' << ind.blocked0 << '\n';
      out << key_for("country", i, "ind_blocked_set") << '=' << (ind.blocked_set ? 1 : 0)
          << '\n';
      out << key_for("country", i, "ind_adapted") << '=' << ind.adapted << '\n';
      out << key_for("country", i, "ind_supply_factor") << '=' << ind.supply_factor << '\n';
    }
    out << key_for("country", i, "infrastructure_investment") << '='
        << c.infrastructure_investment << '\n';
    out << key_for("country", i, "education_investment") << '='
        << c.education_investment << '\n';
    out << key_for("country", i, "healthcare_investment") << '='
        << c.healthcare_investment << '\n';
    out << key_for("country", i, "anti_corruption_spending") << '='
        << c.anti_corruption_spending << '\n';
    out << key_for("country", i, "policing_spending") << '=' << c.policing_spending
        << '\n';
    out << key_for("country", i, "welfare_spending") << '=' << c.welfare_spending
        << '\n';
    out << key_for("country", i, "research_spending") << '=' << c.research_spending
        << '\n';
    out << key_for("country", i, "research_level") << '=' << c.research_level << '\n';
    out << key_for("country", i, "stability_spending") << '=' << c.stability_spending
        << '\n';
    out << key_for("country", i, "agriculture_spending") << '='
        << c.agriculture_spending << '\n';
    out << key_for("country", i, "energy_spending") << '=' << c.energy_spending
        << '\n';
    out << key_for("country", i, "materials_spending") << '=' << c.materials_spending
        << '\n';
    out << key_for("country", i, "corruption") << '=' << c.corruption << '\n';
    out << key_for("country", i, "approval") << '=' << c.approval << '\n';
    out << key_for("country", i, "inflation") << '=' << c.inflation << '\n';
    out << key_for("country", i, "interest_rate") << '=' << c.interest_rate << '\n';
    out << key_for("country", i, "seceded_from") << '=' << c.seceded_from << '\n';
    // Optional inside v48 (absent in older saves; see the fallback on load).
    out << key_for("country", i, "usd_per_unit") << '=' << c.usd_per_unit << '\n';
    // D-073, optional: only the player's country has one.
    if (c.fiscal.active) {
      const auto& m = c.fiscal;
      out << key_for("country", i, "fiscal_memory") << '=' << m.tax << ',' << m.collected << ','
          << m.cost_base << ',' << m.development;
      for (const double v : m.used_to) out << ',' << v;
      for (const double v : m.running) out << ',' << v;
      out << '\n';
    }
  }

  // Bilateral relations (unordered pairs) and directed stances. Deterministic
  // order follows country vector indices (i < j for pairs; from/toward for stances).
  const std::size_t n = world.countries().size();
  out << "relation_pair_count=" << world.relations().size() << '\n';
  {
    std::size_t pair = 0;
    for (std::size_t i = 0; i < n; ++i) {
      for (std::size_t j = i + 1; j < n; ++j) {
        out << key_for("relation", pair, "a") << '=' << world.countries()[i].id << '\n';
        out << key_for("relation", pair, "b") << '=' << world.countries()[j].id << '\n';
        out << key_for("relation", pair, "score") << '=' << world.relations()[pair]
            << '\n';
        ++pair;
      }
    }
  }
  out << "stance_count=" << (n < 2 ? 0 : n * (n - 1)) << '\n';
  {
    std::size_t stance_i = 0;
    for (std::size_t from = 0; from < n; ++from) {
      for (std::size_t toward = 0; toward < n; ++toward) {
        if (from == toward) {
          continue;
        }
        out << key_for("stance", stance_i, "from") << '=' << world.countries()[from].id
            << '\n';
        out << key_for("stance", stance_i, "toward") << '='
            << world.countries()[toward].id << '\n';
        out << key_for("stance", stance_i, "value") << '='
            << world.stances()[from * n + toward] << '\n';
        ++stance_i;
      }
    }
  }
  // Active alliances only (unordered; deterministic country-index order i < j).
  {
    std::size_t alliance_i = 0;
    std::ostringstream alliance_block;
    for (std::size_t i = 0; i < n; ++i) {
      for (std::size_t j = i + 1; j < n; ++j) {
        if (!world.allied(world.countries()[i].id, world.countries()[j].id)) {
          continue;
        }
        alliance_block << key_for("alliance", alliance_i, "a") << '='
                       << world.countries()[i].id << '\n';
        alliance_block << key_for("alliance", alliance_i, "b") << '='
                       << world.countries()[j].id << '\n';
        ++alliance_i;
      }
    }
    out << "alliance_count=" << alliance_i << '\n' << alliance_block.str();
  }
  // Active directed sanctions only (deterministic from/toward country-index order).
  {
    std::size_t sanction_i = 0;
    std::ostringstream sanction_block;
    for (std::size_t from = 0; from < n; ++from) {
      for (std::size_t toward = 0; toward < n; ++toward) {
        if (from == toward) {
          continue;
        }
        if (!world.sanctioning(world.countries()[from].id,
                               world.countries()[toward].id)) {
          continue;
        }
        sanction_block << key_for("sanction", sanction_i, "from") << '='
                       << world.countries()[from].id << '\n';
        sanction_block << key_for("sanction", sanction_i, "toward") << '='
                       << world.countries()[toward].id << '\n';
        ++sanction_i;
      }
    }
    out << "sanction_count=" << sanction_i << '\n' << sanction_block.str();
  }
  // Active wars only (unordered; deterministic country-index order i < j).
  {
    std::size_t war_i = 0;
    std::ostringstream war_block;
    for (std::size_t i = 0; i < n; ++i) {
      for (std::size_t j = i + 1; j < n; ++j) {
        if (!world.at_war(world.countries()[i].id, world.countries()[j].id)) {
          continue;
        }
        war_block << key_for("war", war_i, "a") << '=' << world.countries()[i].id
                  << '\n';
        war_block << key_for("war", war_i, "b") << '=' << world.countries()[j].id
                  << '\n';
        ++war_i;
      }
    }
    out << "war_count=" << war_i << '\n' << war_block.str();
  }
  // Active trade agreements (unordered; i < j). Optional keys inside v48:
  // older readers ignore them and older saves simply have none.
  {
    std::size_t pact_i = 0;
    std::ostringstream pact_block;
    for (std::size_t i = 0; i < n; ++i) {
      for (std::size_t j = i + 1; j < n; ++j) {
        if (!world.trade_pact(world.countries()[i].id, world.countries()[j].id)) {
          continue;
        }
        pact_block << key_for("trade_pact", pact_i, "a") << '='
                   << world.countries()[i].id << '\n';
        pact_block << key_for("trade_pact", pact_i, "b") << '='
                   << world.countries()[j].id << '\n';
        ++pact_i;
      }
    }
    out << "trade_pact_count=" << pact_i << '\n' << pact_block.str();
  }

  out << "region_count=" << world.region_count() << '\n';
  for (std::size_t i = 0; i < world.regions().size(); ++i) {
    const auto& r = world.regions()[i];
    out << key_for("region", i, "id") << '=' << r.id << '\n';
    out << key_for("region", i, "country") << '=' << r.country << '\n';
    out << key_for("region", i, "name") << '=' << r.name << '\n';
    out << key_for("region", i, "unrest") << '=' << r.unrest << '\n';
    out << key_for("region", i, "baseline_unrest") << '=' << r.baseline_unrest << '\n';
    out << key_for("region", i, "production") << '=' << r.production << '\n';
    out << key_for("region", i, "high_unrest_days") << '=' << r.high_unrest_days << '\n';
    out << key_for("region", i, "rebelling") << '=' << (r.rebelling ? 1 : 0) << '\n';
    out << key_for("region", i, "rebelling_days") << '=' << r.rebelling_days << '\n';
    out << key_for("region", i, "rebel_strength") << '=' << r.rebel_strength << '\n';
    out << key_for("region", i, "population") << '=' << r.population << '\n';
    out << key_for("region", i, "infrastructure") << '=' << r.infrastructure << '\n';
    out << key_for("region", i, "unemployment") << '=' << r.unemployment << '\n';
    out << key_for("region", i, "food") << '=' << r.food << '\n';
    out << key_for("region", i, "energy") << '=' << r.energy << '\n';
    out << key_for("region", i, "materials") << '=' << r.materials << '\n';
    out << key_for("region", i, "education") << '=' << r.education << '\n';
    out << key_for("region", i, "healthcare") << '=' << r.healthcare << '\n';
    out << key_for("region", i, "crime") << '=' << r.crime << '\n';
    out << key_for("region", i, "gdp") << '=' << r.gdp << '\n';
    out << key_for("region", i, "structure_set") << '=' << (r.structure_set ? 1 : 0) << '\n';
    out << key_for("region", i, "structure_terms") << '=' << r.structure.infrastructure << ','
        << r.structure.education << ',' << r.structure.healthcare << ','
        << r.structure.corruption << ',' << r.structure.crime << ',' << r.structure.unrest
        << ',' << r.structure.inflation << ',' << r.structure.tax << ','
        << r.structure.employment << '\n';
    out << key_for("region", i, "unemployment_offset_set") << '='
        << (r.unemployment_offset_set ? 1 : 0) << '\n';
    out << key_for("region", i, "unemployment_offset") << '=' << r.unemployment_offset << '\n';
    out << key_for("region", i, "chronic_unrest") << '=' << r.chronic_unrest << '\n';
    out << key_for("region", i, "war_damage") << '=' << r.war_damage << '\n';
    // Why it may revolt (D-056), only for regions with something on the books.
    if (r.grievances != UnrestCauses{}) {
      out << key_for("region", i, "grievances") << '=';
      for (std::size_t k = 0; k < r.grievances.size(); ++k) {
        out << (k ? "," : "") << r.grievances[k];
      }
      out << '\n';
    }
    // D-059: optional, absent in worlds that were never seeded.
    if (r.goods_yield_set) {
      out << key_for("region", i, "goods_yield") << '=' << r.goods_yield[0] << ','
          << r.goods_yield[1] << ',' << r.goods_yield[2] << '\n';
    }
  }
  write_inertia(out, world);
  write_forces(out, world.forces());
  write_offers(out, world.offers());
  write_market(out, world.market());
  write_espionage(out, world.espionage(), world.reputation());
  write_nuclear(out, world.nuclear());
  write_bodies(out, world.bodies());
  return out.str();
}

void deserialize_simulation(Simulation& sim, std::string_view text) {
  if (text.size() < k_magic.size() || text.substr(0, k_magic.size()) != k_magic) {
    throw SaveError("bad save magic");
  }
  if (text.size() > k_magic.size()) {
    const char after = text[k_magic.size()];
    if (after != '\n' && after != '\r') {
      throw SaveError("bad save magic");
    }
  }

  const auto map = parse_kv(text);
  const int version = static_cast<int>(parse_i64(require_key(map, "version"), "version"));
  if (version < k_min_supported_version || version > k_format_version) {
    throw SaveError("unsupported save version");
  }

  CalendarDate start{};
  start.year = static_cast<std::int32_t>(parse_i64(require_key(map, "start_year"), "start_year"));
  start.month = static_cast<std::uint8_t>(parse_u64(require_key(map, "start_month"), "start_month"));
  start.day = static_cast<std::uint8_t>(parse_u64(require_key(map, "start_day"), "start_day"));
  if (!start.is_valid()) {
    throw SaveError("invalid start date in save");
  }

  CalendarDate current{};
  current.year = static_cast<std::int32_t>(parse_i64(require_key(map, "current_year"), "current_year"));
  current.month =
      static_cast<std::uint8_t>(parse_u64(require_key(map, "current_month"), "current_month"));
  current.day = static_cast<std::uint8_t>(parse_u64(require_key(map, "current_day"), "current_day"));
  if (!current.is_valid()) {
    throw SaveError("invalid current date in save");
  }

  const auto day_index = parse_u64(require_key(map, "day_index"), "day_index");
  const bool paused = parse_u64(require_key(map, "paused"), "paused") != 0;
  const auto speed = static_cast<std::uint32_t>(parse_u64(require_key(map, "speed"), "speed"));
  const auto rng_state = parse_u64(require_key(map, "rng_state"), "rng_state");

  const auto country_count = parse_u64(require_key(map, "country_count"), "country_count");
  std::vector<CountryState> countries;
  countries.reserve(static_cast<std::size_t>(country_count));
  for (std::uint64_t i = 0; i < country_count; ++i) {
    const auto idx = static_cast<std::size_t>(i);
    CountryState c;
    c.id = require_key(map, key_for("country", idx, "id"));
    c.name = require_key(map, key_for("country", idx, "name"));
    c.iso2 = require_key(map, key_for("country", idx, "iso2"));
    c.capital_region = require_key(map, key_for("country", idx, "capital_region"));
    if (version >= 3) {
      const auto treasury_key = key_for("country", idx, "treasury");
      c.treasury = parse_f64(require_key(map, treasury_key), treasury_key.c_str());
    } else {
      // v2: fill PLACEHOLDER defaults (not present in older saves).
      c.treasury = EconomyParams::k_placeholder_initial_treasury;
    }
    if (version >= 5) {
      const auto spend_key = key_for("country", idx, "spending_level");
      c.spending_level = parse_f64(require_key(map, spend_key), spend_key.c_str());
      if (c.spending_level < 0.0 || c.spending_level > 1.0) {
        throw SaveError("country spending_level out of range");
      }
    } else {
      c.spending_level = EconomyParams::k_default_spending_level;
    }
    if (version >= 6) {
      const auto tax_key = key_for("country", idx, "tax_rate");
      c.tax_rate = parse_f64(require_key(map, tax_key), tax_key.c_str());
      if (c.tax_rate < 0.0 || c.tax_rate > 1.0) {
        throw SaveError("country tax_rate out of range");
      }
    } else {
      c.tax_rate = EconomyParams::k_default_tax_rate;
    }
    if (version >= 8) {
      const auto mil_key = key_for("country", idx, "military_spending");
      c.military_spending = parse_f64(require_key(map, mil_key), mil_key.c_str());
      if (c.military_spending < 0.0 || c.military_spending > 1.0) {
        throw SaveError("country military_spending out of range");
      }
      const auto army_key = key_for("country", idx, "army_strength");
      c.army_strength = parse_f64(require_key(map, army_key), army_key.c_str());
      if (c.army_strength < 0.0) {
        throw SaveError("country army_strength out of range");
      }
    } else {
      c.military_spending = EconomyParams::k_default_military_spending;
      c.army_strength = EconomyParams::k_placeholder_initial_army_strength;
    }
    if (version >= 41) {
      const auto ready_key = key_for("country", idx, "readiness");
      c.readiness = parse_f64(require_key(map, ready_key), ready_key.c_str());
      if (c.readiness < 0.0 || c.readiness > 1.0) {
        throw SaveError("country readiness out of range");
      }
    } else {
      c.readiness = EconomyParams::k_default_readiness;
    }
    if (version >= 42) {
      // Macro core (economy stage 1). Older saves recalibrate on the next day.
      const auto f64 = [&](const char* name) {
        const auto key = key_for("country", idx, name);
        return parse_f64(require_key(map, key), key.c_str());
      };
      c.macro.capital = f64("macro_capital");
      c.macro.tfp = f64("macro_tfp");
      c.macro.natural_unemployment = f64("macro_natural_unemployment");
      c.macro.expected_inflation = f64("macro_expected_inflation");
      c.macro.policy_rate = f64("macro_policy_rate");
      c.macro.output_gap = f64("macro_output_gap");
      const auto days_key = key_for("country", idx, "macro_days_since_settle");
      c.macro.days_since_settle = static_cast<std::uint32_t>(
          parse_u64(require_key(map, days_key), days_key.c_str()));
      if (version >= 43) {
        c.macro.potential_growth = f64("macro_potential_growth");
      }
      if (version >= 44) {
        c.macro.revenue_scale = f64("macro_revenue_scale");
        c.macro.cost_scale = f64("macro_cost_scale");
        c.macro.military_scale = f64("macro_military_scale");
        c.macro.start_output_per_person = f64("macro_start_output_per_person");
        c.macro.start_debt_ratio = f64("macro_start_debt_ratio");
        c.tax_revenue_share = f64("tax_revenue_share");
        if (c.macro.revenue_scale < 0.0 || c.macro.cost_scale < 0.0 ||
            c.tax_revenue_share < 0.0 || c.tax_revenue_share > 1.0) {
          throw SaveError("country fiscal scale out of range");
        }
      }
      if (version >= 45) {
        // External sector (stage 5). Older saves load with it off.
        ExternalState& x = c.external;
        x.export_share0 = f64("ext_export_share0");
        x.import_share0 = f64("ext_import_share0");
        x.income_share0 = f64("ext_income_share0");
        x.current_account0 = f64("ext_current_account0");
        x.reserves0 = f64("ext_reserves0");
        x.reserves = f64("ext_reserves");
        x.real_rate0 = f64("ext_real_rate0");
        x.premium0 = f64("ext_premium0");
        {
          const auto key = key_for("country", idx, "ext_rates_set");
          x.rates_set = parse_u64(require_key(map, key), key.c_str()) != 0;
        }
        x.real_fx = f64("ext_real_fx");
        x.nominal_fx = f64("ext_nominal_fx");
        x.net_exports = f64("ext_trade_demand");
        x.world_weight = f64("ext_world_weight");
        if (x.export_share0 < 0.0 || x.import_share0 < 0.0 || x.real_fx <= 0.0 ||
            x.nominal_fx < 0.0 || x.world_weight < 0.0) {
          throw SaveError("country external state out of range");
        }
      }
      if (version >= 46) {
        // Sector accounts and supply chains (stage 6a). Older saves load off.
        IndustryState& ind = c.industry;
        for (std::size_t k = 0; k < k_sector_count; ++k) {
          ind.shares[k] = f64(("ind_share" + std::to_string(k)).c_str());
          if (ind.shares[k] < 0.0 || ind.shares[k] > 1.0) {
            throw SaveError("country sector share out of range");
          }
        }
        ind.import_penetration = f64("ind_import_penetration");
        ind.blocked0 = f64("ind_blocked0");
        {
          const auto key = key_for("country", idx, "ind_blocked_set");
          ind.blocked_set = parse_u64(require_key(map, key), key.c_str()) != 0;
        }
        ind.adapted = f64("ind_adapted");
        ind.supply_factor = f64("ind_supply_factor");
        if (ind.supply_factor < 0.0 || ind.supply_factor > 1.0 || ind.import_penetration > 1.0) {
          throw SaveError("country supply chain state out of range");
        }
      }
      if (c.macro.capital < 0.0 || c.macro.tfp < 0.0 ||
          c.macro.natural_unemployment < 0.0 || c.macro.natural_unemployment > 1.0) {
        throw SaveError("country macro state out of range");
      }
    }
    if (version >= 11) {
      const auto invest_key = key_for("country", idx, "infrastructure_investment");
      c.infrastructure_investment =
          parse_f64(require_key(map, invest_key), invest_key.c_str());
      if (c.infrastructure_investment < 0.0 || c.infrastructure_investment > 1.0) {
        throw SaveError("country infrastructure_investment out of range");
      }
    } else {
      c.infrastructure_investment = EconomyParams::k_default_infrastructure_investment;
    }
    if (version >= 24) {
      const auto edu_invest_key = key_for("country", idx, "education_investment");
      c.education_investment =
          parse_f64(require_key(map, edu_invest_key), edu_invest_key.c_str());
      if (c.education_investment < 0.0 || c.education_investment > 1.0) {
        throw SaveError("country education_investment out of range");
      }
    } else {
      c.education_investment = EconomyParams::k_default_education_investment;
    }
    if (version >= 25) {
      const auto health_invest_key = key_for("country", idx, "healthcare_investment");
      c.healthcare_investment =
          parse_f64(require_key(map, health_invest_key), health_invest_key.c_str());
      if (c.healthcare_investment < 0.0 || c.healthcare_investment > 1.0) {
        throw SaveError("country healthcare_investment out of range");
      }
    } else {
      c.healthcare_investment = EconomyParams::k_default_healthcare_investment;
    }
    if (version >= 26) {
      const auto anti_key = key_for("country", idx, "anti_corruption_spending");
      c.anti_corruption_spending =
          parse_f64(require_key(map, anti_key), anti_key.c_str());
      if (c.anti_corruption_spending < 0.0 || c.anti_corruption_spending > 1.0) {
        throw SaveError("country anti_corruption_spending out of range");
      }
    } else {
      c.anti_corruption_spending = EconomyParams::k_default_anti_corruption_spending;
    }
    if (version >= 27) {
      const auto police_key = key_for("country", idx, "policing_spending");
      c.policing_spending = parse_f64(require_key(map, police_key), police_key.c_str());
      if (c.policing_spending < 0.0 || c.policing_spending > 1.0) {
        throw SaveError("country policing_spending out of range");
      }
    } else {
      c.policing_spending = EconomyParams::k_default_policing_spending;
    }
    if (version >= 28) {
      const auto welfare_key = key_for("country", idx, "welfare_spending");
      c.welfare_spending =
          parse_f64(require_key(map, welfare_key), welfare_key.c_str());
      if (c.welfare_spending < 0.0 || c.welfare_spending > 1.0) {
        throw SaveError("country welfare_spending out of range");
      }
    } else {
      c.welfare_spending = EconomyParams::k_default_welfare_spending;
    }
    if (version >= 29) {
      const auto research_key = key_for("country", idx, "research_spending");
      c.research_spending =
          parse_f64(require_key(map, research_key), research_key.c_str());
      if (c.research_spending < 0.0 || c.research_spending > 1.0) {
        throw SaveError("country research_spending out of range");
      }
    } else {
      c.research_spending = EconomyParams::k_default_research_spending;
    }
    if (version >= 30) {
      const auto stability_key = key_for("country", idx, "stability_spending");
      c.stability_spending =
          parse_f64(require_key(map, stability_key), stability_key.c_str());
      if (c.stability_spending < 0.0 || c.stability_spending > 1.0) {
        throw SaveError("country stability_spending out of range");
      }
    } else {
      c.stability_spending = EconomyParams::k_default_stability_spending;
    }
    if (version >= 31) {
      const auto agri_key = key_for("country", idx, "agriculture_spending");
      c.agriculture_spending = parse_f64(require_key(map, agri_key), agri_key.c_str());
      if (c.agriculture_spending < 0.0 || c.agriculture_spending > 1.0) {
        throw SaveError("country agriculture_spending out of range");
      }
    } else {
      c.agriculture_spending = EconomyParams::k_default_agriculture_spending;
    }
    if (version >= 32) {
      const auto energy_key = key_for("country", idx, "energy_spending");
      c.energy_spending = parse_f64(require_key(map, energy_key), energy_key.c_str());
      if (c.energy_spending < 0.0 || c.energy_spending > 1.0) {
        throw SaveError("country energy_spending out of range");
      }
    } else {
      c.energy_spending = EconomyParams::k_default_energy_spending;
    }
    if (version >= 33) {
      const auto materials_key = key_for("country", idx, "materials_spending");
      c.materials_spending =
          parse_f64(require_key(map, materials_key), materials_key.c_str());
      if (c.materials_spending < 0.0 || c.materials_spending > 1.0) {
        throw SaveError("country materials_spending out of range");
      }
    } else {
      c.materials_spending = EconomyParams::k_default_materials_spending;
    }
    if (version >= 34) {
      const auto research_level_key = key_for("country", idx, "research_level");
      c.research_level =
          parse_f64(require_key(map, research_level_key), research_level_key.c_str());
      if (c.research_level < 0.0) {
        throw SaveError("country research_level out of range");
      }
    } else {
      c.research_level = EconomyParams::k_default_research_level;
    }
    if (version >= 13) {
      const auto debt_key = key_for("country", idx, "debt");
      c.debt = parse_f64(require_key(map, debt_key), debt_key.c_str());
      if (c.debt < 0.0) {
        throw SaveError("country debt out of range");
      }
    } else {
      c.debt = EconomyParams::k_default_debt;
    }
    if (version >= 14) {
      const auto repay_key = key_for("country", idx, "debt_repayment");
      c.debt_repayment = parse_f64(require_key(map, repay_key), repay_key.c_str());
      if (c.debt_repayment < 0.0 || c.debt_repayment > 1.0) {
        throw SaveError("country debt_repayment out of range");
      }
    } else {
      c.debt_repayment = EconomyParams::k_default_debt_repayment;
    }
    if (version >= 18) {
      const auto corr_key = key_for("country", idx, "corruption");
      c.corruption = parse_f64(require_key(map, corr_key), corr_key.c_str());
      if (c.corruption < 0.0 || c.corruption > 1.0) {
        throw SaveError("country corruption out of range");
      }
    } else {
      c.corruption = EconomyParams::k_default_corruption;
    }
    if (version >= 19) {
      const auto approval_key = key_for("country", idx, "approval");
      c.approval = parse_f64(require_key(map, approval_key), approval_key.c_str());
      if (c.approval < 0.0 || c.approval > 1.0) {
        throw SaveError("country approval out of range");
      }
    } else {
      c.approval = EconomyParams::k_default_approval;
    }
    if (version >= 20) {
      const auto inflation_key = key_for("country", idx, "inflation");
      c.inflation = parse_f64(require_key(map, inflation_key), inflation_key.c_str());
      if (c.inflation < EconomyParams::k_inflation_min ||
          c.inflation > EconomyParams::k_inflation_max) {
        throw SaveError("country inflation out of range");
      }
    } else {
      c.inflation = EconomyParams::k_default_inflation;
    }
    if (version >= 21) {
      const auto ir_key = key_for("country", idx, "interest_rate");
      c.interest_rate = parse_f64(require_key(map, ir_key), ir_key.c_str());
      if (c.interest_rate < 0.0 || c.interest_rate > 1.0) {
        throw SaveError("country interest_rate out of range");
      }
    } else {
      c.interest_rate = EconomyParams::k_default_interest_rate;
    }
    if (version >= 36) {
      c.seceded_from = require_key(map, key_for("country", idx, "seceded_from"));
    } else {
      c.seceded_from.clear();
    }
    if (const auto it = map.find(key_for("country", idx, "usd_per_unit")); it != map.end()) {
      c.usd_per_unit = parse_f64(it->second, "usd_per_unit");
      if (!(c.usd_per_unit >= 0.0)) {
        throw SaveError("country usd_per_unit out of range");
      }
    }
    if (const auto it = map.find(key_for("country", idx, "fiscal_memory")); it != map.end()) {
      const auto parts = split_list(it->second, ',');
      if (parts.size() != 4 + 2 * k_service_count) {
        throw SaveError("country fiscal_memory has the wrong number of values");
      }
      std::vector<double> v;
      for (const auto& part : parts) {
        v.push_back(parse_f64(part, "fiscal_memory"));
        const bool scale = v.size() == 3 || v.size() == 4;
        if (!(v.back() >= 0.0) || (!scale && v.back() > 1.0)) {
          throw SaveError("country fiscal_memory out of range");
        }
      }
      auto& m = c.fiscal;
      m.active = true;
      m.tax = v[0];
      m.collected = v[1];
      m.cost_base = v[2];
      m.development = v[3];
      for (std::size_t k = 0; k < k_service_count; ++k) {
        m.used_to[k] = v[4 + k];
        m.running[k] = v[4 + k_service_count + k];
      }
    }
    countries.push_back(std::move(c));
  }

  const auto region_count = parse_u64(require_key(map, "region_count"), "region_count");
  std::vector<RegionState> regions;
  regions.reserve(static_cast<std::size_t>(region_count));
  for (std::uint64_t i = 0; i < region_count; ++i) {
    const auto idx = static_cast<std::size_t>(i);
    RegionState r;
    r.id = require_key(map, key_for("region", idx, "id"));
    r.country = require_key(map, key_for("region", idx, "country"));
    r.name = require_key(map, key_for("region", idx, "name"));
    const auto unrest_key = key_for("region", idx, "unrest");
    r.unrest = parse_f64(require_key(map, unrest_key), unrest_key.c_str());
    if (r.unrest < 0.0 || r.unrest > 1.0) {
      throw SaveError("region unrest out of range");
    }
    if (version >= 4) {
      const auto baseline_key = key_for("region", idx, "baseline_unrest");
      r.baseline_unrest = parse_f64(require_key(map, baseline_key), baseline_key.c_str());
      if (r.baseline_unrest < 0.0 || r.baseline_unrest > 1.0) {
        throw SaveError("region baseline_unrest out of range");
      }
    } else {
      // v2/v3: recovery target defaults to the saved live unrest.
      r.baseline_unrest = r.unrest;
    }
    if (version >= 3) {
      const auto production_key = key_for("region", idx, "production");
      r.production = parse_f64(require_key(map, production_key), production_key.c_str());
    } else {
      r.production = EconomyParams::k_placeholder_region_production;
    }
    if (version >= 7) {
      const auto days_key = key_for("region", idx, "high_unrest_days");
      r.high_unrest_days =
          static_cast<std::uint32_t>(parse_u64(require_key(map, days_key), days_key.c_str()));
      const auto rebel_key = key_for("region", idx, "rebelling");
      r.rebelling = parse_u64(require_key(map, rebel_key), rebel_key.c_str()) != 0;
    } else {
      r.high_unrest_days = 0;
      r.rebelling = false;
    }
    if (version >= 36) {
      const auto rd_key = key_for("region", idx, "rebelling_days");
      r.rebelling_days =
          static_cast<std::uint32_t>(parse_u64(require_key(map, rd_key), rd_key.c_str()));
    } else {
      r.rebelling_days = 0;
    }
    if (version >= 48) {
      const auto rs_key = key_for("region", idx, "rebel_strength");
      r.rebel_strength = parse_f64(require_key(map, rs_key), rs_key.c_str());
      if (!(r.rebel_strength >= 0.0)) {
        throw SaveError("region rebel_strength out of range");
      }
    } else {
      // Older saves: a rebellion already under way has no force to fight.
      r.rebel_strength = 0.0;
    }
    if (version >= 9) {
      const auto pop_key = key_for("region", idx, "population");
      r.population = parse_f64(require_key(map, pop_key), pop_key.c_str());
      if (r.population < 0.0) {
        throw SaveError("region population out of range");
      }
    } else {
      r.population = EconomyParams::k_default_region_population;
    }
    if (version >= 10) {
      const auto infra_key = key_for("region", idx, "infrastructure");
      r.infrastructure = parse_f64(require_key(map, infra_key), infra_key.c_str());
      if (r.infrastructure < 0.0 || r.infrastructure > 1.0) {
        throw SaveError("region infrastructure out of range");
      }
    } else {
      r.infrastructure = EconomyParams::k_default_infrastructure;
    }
    if (version >= 12) {
      const auto unemp_key = key_for("region", idx, "unemployment");
      r.unemployment = parse_f64(require_key(map, unemp_key), unemp_key.c_str());
      if (r.unemployment < 0.0 || r.unemployment > 1.0) {
        throw SaveError("region unemployment out of range");
      }
    } else {
      r.unemployment = EconomyParams::k_default_unemployment;
    }
    if (version >= 15) {
      const auto food_key = key_for("region", idx, "food");
      r.food = parse_f64(require_key(map, food_key), food_key.c_str());
      if (r.food < 0.0) {
        throw SaveError("region food out of range");
      }
      const auto energy_key = key_for("region", idx, "energy");
      r.energy = parse_f64(require_key(map, energy_key), energy_key.c_str());
      if (r.energy < 0.0) {
        throw SaveError("region energy out of range");
      }
      const auto materials_key = key_for("region", idx, "materials");
      r.materials = parse_f64(require_key(map, materials_key), materials_key.c_str());
      if (r.materials < 0.0) {
        throw SaveError("region materials out of range");
      }
    } else {
      r.food = EconomyParams::k_default_resource_stock;
      r.energy = EconomyParams::k_default_resource_stock;
      r.materials = EconomyParams::k_default_resource_stock;
    }
    if (version >= 16) {
      const auto edu_key = key_for("region", idx, "education");
      r.education = parse_f64(require_key(map, edu_key), edu_key.c_str());
      if (r.education < 0.0 || r.education > 1.0) {
        throw SaveError("region education out of range");
      }
    } else {
      r.education = EconomyParams::k_default_education;
    }
    if (version >= 17) {
      const auto health_key = key_for("region", idx, "healthcare");
      r.healthcare = parse_f64(require_key(map, health_key), health_key.c_str());
      if (r.healthcare < 0.0 || r.healthcare > 1.0) {
        throw SaveError("region healthcare out of range");
      }
    } else {
      r.healthcare = EconomyParams::k_default_healthcare;
    }
    if (version >= 22) {
      const auto crime_key = key_for("region", idx, "crime");
      r.crime = parse_f64(require_key(map, crime_key), crime_key.c_str());
      if (r.crime < 0.0 || r.crime > 1.0) {
        throw SaveError("region crime out of range");
      }
    } else {
      r.crime = EconomyParams::k_default_crime;
    }
    if (version >= 23) {
      const auto gdp_key = key_for("region", idx, "gdp");
      r.gdp = parse_f64(require_key(map, gdp_key), gdp_key.c_str());
      if (r.gdp < 0.0) {
        throw SaveError("region gdp out of range");
      }
    } else {
      r.gdp = EconomyParams::k_default_region_gdp;
    }
    if (version >= 43) {
      // Stage 2 supply-side state. Older saves set it again on the next day.
      const auto set_key = key_for("region", idx, "structure_set");
      r.structure_set = parse_u64(require_key(map, set_key), set_key.c_str()) != 0;
      const auto terms_key = key_for("region", idx, "structure_terms");
      const std::string terms = require_key(map, terms_key);
      double values[9]{};
      std::size_t start_pos = 0;
      for (int t = 0; t < 9; ++t) {
        const std::size_t comma = terms.find(',', start_pos);
        if ((t < 8) != (comma != std::string::npos)) {
          throw SaveError("region structure_terms malformed");
        }
        values[t] = parse_f64(terms.substr(start_pos, comma - start_pos), terms_key.c_str());
        start_pos = comma + 1;
      }
      r.structure = StructureTerms{values[0], values[1], values[2], values[3], values[4],
                                   values[5], values[6], values[7], values[8]};
      const auto off_set_key = key_for("region", idx, "unemployment_offset_set");
      r.unemployment_offset_set =
          parse_u64(require_key(map, off_set_key), off_set_key.c_str()) != 0;
      const auto off_key = key_for("region", idx, "unemployment_offset");
      r.unemployment_offset = parse_f64(require_key(map, off_key), off_key.c_str());
      const auto chronic_key = key_for("region", idx, "chronic_unrest");
      r.chronic_unrest = parse_f64(require_key(map, chronic_key), chronic_key.c_str());
    }
    regions.push_back(std::move(r));
  }

  GameClock clock{start};
  clock.set_state(current, day_index, paused, speed);
  DeterministicRng rng{1};
  rng.set_state(rng_state);
  WorldState world;
  world.set_countries(std::move(countries));
  world.set_regions(std::move(regions));
  // Saves from before usd_per_unit: rebuild it from the sourced dollar GDP
  // and today's GDP (the best figure left).
  // Same rule as seed_external_sector: sourced countries first, then the
  // world average for the rest (only when some country has a rate).
  {
    double usd_sum = 0.0;
    double gdp_sum = 0.0;
    bool missing = false;
    for (auto& c : world.countries()) {
      const double gdp = world.national_gdp(c.id);
      if (!(c.usd_per_unit > 0.0) && c.external.world_weight > 0.0 && gdp > 0.0) {
        c.usd_per_unit = c.external.world_weight / gdp;
      }
      if (c.external.world_weight > 0.0 && gdp > 0.0) {
        usd_sum += c.external.world_weight;
        gdp_sum += gdp;
      }
      missing = missing || !(c.usd_per_unit > 0.0);
    }
    if (missing && gdp_sum > 0.0) {
      for (auto& c : world.countries()) {
        if (!(c.usd_per_unit > 0.0)) {
          c.usd_per_unit = usd_sum / gdp_sum;
        }
      }
    }
  }

  if (version >= 35) {
    const auto pair_count =
        static_cast<std::size_t>(parse_u64(require_key(map, "relation_pair_count"),
                                           "relation_pair_count"));
    const std::size_t n = world.countries().size();
    const std::size_t expected_pairs = n < 2 ? 0 : (n * (n - 1)) / 2;
    if (pair_count != expected_pairs || world.relations().size() != expected_pairs) {
      throw SaveError("relation_pair_count mismatch");
    }
    for (std::size_t pair = 0; pair < pair_count; ++pair) {
      const auto a = require_key(map, key_for("relation", pair, "a"));
      const auto b = require_key(map, key_for("relation", pair, "b"));
      const auto score_key = key_for("relation", pair, "score");
      const double score = parse_f64(require_key(map, score_key), score_key.c_str());
      if (score < -1.0 || score > 1.0) {
        throw SaveError("relation score out of range");
      }
      if (!world.set_relation(a, b, score)) {
        throw SaveError("invalid relation country ids");
      }
    }
    const auto stance_count = static_cast<std::size_t>(
        parse_u64(require_key(map, "stance_count"), "stance_count"));
    const std::size_t expected_stances = n < 2 ? 0 : n * (n - 1);
    if (stance_count != expected_stances) {
      throw SaveError("stance_count mismatch");
    }
    for (std::size_t i = 0; i < stance_count; ++i) {
      const auto from = require_key(map, key_for("stance", i, "from"));
      const auto toward = require_key(map, key_for("stance", i, "toward"));
      const auto value_key = key_for("stance", i, "value");
      const double value = parse_f64(require_key(map, value_key), value_key.c_str());
      if (value < -1.0 || value > 1.0) {
        throw SaveError("stance value out of range");
      }
      if (!world.set_stance(from, toward, value)) {
        throw SaveError("invalid stance country ids");
      }
    }
  }
  // else: v2–v34 leave rebuild_relations defaults (neutral 0)

  if (version >= 37) {
    const auto alliance_count = static_cast<std::size_t>(
        parse_u64(require_key(map, "alliance_count"), "alliance_count"));
    for (std::size_t i = 0; i < alliance_count; ++i) {
      const auto a = require_key(map, key_for("alliance", i, "a"));
      const auto b = require_key(map, key_for("alliance", i, "b"));
      if (!world.set_alliance(a, b, true)) {
        throw SaveError("invalid alliance country ids");
      }
    }
  }
  // else: v2–v36 leave no alliances

  if (version >= 38) {
    const auto sanction_count = static_cast<std::size_t>(
        parse_u64(require_key(map, "sanction_count"), "sanction_count"));
    for (std::size_t i = 0; i < sanction_count; ++i) {
      const auto from = require_key(map, key_for("sanction", i, "from"));
      const auto toward = require_key(map, key_for("sanction", i, "toward"));
      if (!world.set_sanction(from, toward, true)) {
        throw SaveError("invalid sanction country ids");
      }
    }
  }
  // else: v2–v37 leave no sanctions

  if (version >= 39) {
    const auto war_count = static_cast<std::size_t>(
        parse_u64(require_key(map, "war_count"), "war_count"));
    for (std::size_t i = 0; i < war_count; ++i) {
      const auto a = require_key(map, key_for("war", i, "a"));
      const auto b = require_key(map, key_for("war", i, "b"));
      if (!world.set_war(a, b, true)) {
        throw SaveError("invalid war country ids");
      }
    }
  }
  // else: v2–v38 leave at peace

  // Trade agreements: optional keys (absent in saves made before they existed).
  // Read after relations, sanctions and wars, which decide whether a pact can hold.
  if (const auto it = map.find("trade_pact_count"); it != map.end()) {
    const auto pact_count =
        static_cast<std::size_t>(parse_u64(it->second, "trade_pact_count"));
    for (std::size_t i = 0; i < pact_count; ++i) {
      const auto a = require_key(map, key_for("trade_pact", i, "a"));
      const auto b = require_key(map, key_for("trade_pact", i, "b"));
      if (!world.set_trade_pact(a, b, true)) {
        throw SaveError("invalid trade agreement");
      }
    }
  }

  if (version >= 40) {
    const auto player = require_key(map, "player_country");
    if (!player.empty()) {
      if (!world.set_player_country(player)) {
        // Unknown id in a v40+ save: treat as no player country.
        world.set_player_country("");
      }
    }
  }
  // else: v2–v39 leave no player country

  if (version >= 51) {
    read_inertia(map, world);
  }
  // else: v2–v50 load with no inertia state, laws or war damage

  if (version >= 47) {
    read_forces(map, world.forces());
  }
  // else: v2–v46 have no companies, engagements or resource sites
  read_offers(map, world.offers());
  read_market(map, world.market());
  read_espionage(map, world.espionage(), world.reputation());
  read_nuclear(map, world);
  read_bodies(map, world);
  // Runtime parts (region map, resolver) stay with the live game.
  world.forces().adopt_runtime(sim.world().forces());

  sim.replace_state(std::move(clock), std::move(rng), std::move(world));
}

void save_simulation(const Simulation& sim, const std::filesystem::path& path) {
  std::ofstream out(path, std::ios::binary);
  if (!out) {
    throw SaveError("failed to open save file for writing");
  }
  out << serialize_simulation(sim);
  if (!out) {
    throw SaveError("failed while writing save file");
  }
}

void load_simulation(Simulation& sim, const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    throw SaveError("failed to open save file for reading");
  }
  std::ostringstream buffer;
  buffer << in.rdbuf();
  if (!in && !in.eof()) {
    throw SaveError("failed while reading save file");
  }
  deserialize_simulation(sim, buffer.str());
}

} // namespace gsg
