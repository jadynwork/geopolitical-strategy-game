#include "gsg/sim/save.hpp"

#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>

namespace gsg {
namespace {

constexpr std::string_view k_magic = "GSGSAVE";
constexpr int k_format_version = 1;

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
                                             const char* key) {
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

} // namespace

std::string serialize_simulation(const Simulation& sim) {
  const auto& clock = sim.clock();
  const auto& start = clock.start_date();
  const auto& current = clock.current_date();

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
  if (version != k_format_version) {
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

  GameClock clock{start};
  clock.set_state(current, day_index, paused, speed);
  DeterministicRng rng{1};
  rng.set_state(rng_state);
  sim.replace_state(std::move(clock), std::move(rng));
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
