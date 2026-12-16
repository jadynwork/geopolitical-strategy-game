#include "gsg/sim/report.hpp"

#include <cctype>
#include <sstream>

namespace gsg {
namespace {

[[nodiscard]] char ascii_lower(char c) noexcept {
  const auto uc = static_cast<unsigned char>(c);
  return static_cast<char>(std::tolower(uc));
}

[[nodiscard]] bool iequals(std::string_view a, std::string_view b) noexcept {
  if (a.size() != b.size()) {
    return false;
  }
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (ascii_lower(a[i]) != ascii_lower(b[i])) {
      return false;
    }
  }
  return true;
}

} // namespace

const CountryState* find_country_iso(const WorldState& world,
                                     std::string_view iso) noexcept {
  if (iso.empty()) {
    return nullptr;
  }
  for (const auto& c : world.countries()) {
    if (iequals(c.id, iso) || iequals(c.iso2, iso)) {
      return &c;
    }
  }
  return nullptr;
}

std::optional<CountryReport> make_country_report(const WorldState& world,
                                                 CalendarDate date,
                                                 std::string_view iso) {
  const auto* country = find_country_iso(world, iso);
  if (country == nullptr) {
    return std::nullopt;
  }

  CountryReport report;
  report.id = country->id;
  report.iso2 = country->iso2;
  report.name = country->name;
  report.date = date;
  report.treasury = country->treasury;
  report.approval = country->approval;

  std::size_t owned = 0;
  double unrest_sum = 0.0;
  for (const auto& region : world.regions()) {
    if (region.country != country->id) {
      continue;
    }
    ++owned;
    report.gdp += region.gdp;
    report.population += region.population;
    report.food += region.food;
    report.energy += region.energy;
    report.materials += region.materials;
    unrest_sum += region.unrest;
  }
  if (owned > 0) {
    report.unrest = unrest_sum / static_cast<double>(owned);
  }
  return report;
}

std::string format_country_report(const CountryReport& report) {
  std::ostringstream out;
  out << "Report " << report.iso2 << " (" << report.id << ") " << report.name << '\n'
      << "  date=" << report.date.to_string() << '\n'
      << "  treasury=" << report.treasury << '\n'
      << "  gdp=" << report.gdp << '\n'
      << "  population=" << report.population << '\n'
      << "  food=" << report.food << '\n'
      << "  energy=" << report.energy << '\n'
      << "  materials=" << report.materials << '\n'
      << "  unrest=" << report.unrest << '\n'
      << "  approval=" << report.approval << '\n';
  return out.str();
}

} // namespace gsg
