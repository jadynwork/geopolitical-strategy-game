#include "gsg/data/loader.hpp"

#include <cctype>
#include <charconv>
#include <cmath>
#include <fstream>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace gsg::data {
namespace {

enum class BlockKind { None, Country, Region };

struct RawCountry {
  int start_line = 0;
  std::optional<std::string> id;
  std::optional<std::string> name;
  std::optional<std::string> iso2;
  std::optional<std::string> capital_region;
  std::optional<double> debt;
  std::optional<double> corruption;
  std::optional<double> approval;
  std::optional<double> inflation;
  std::optional<double> interest_rate;
  std::optional<double> tax_revenue_share;
  std::optional<GovernmentType> government;
  std::optional<RegimeType> regime;
  std::optional<std::string> leader;
  std::optional<double> active_personnel;
  std::optional<double> military_gdp_share;
  std::unordered_map<std::string, int> field_lines;
};

[[nodiscard]] std::optional<GovernmentType> parse_government(std::string_view value) {
  if (value == "presidential_republic") {
    return GovernmentType::presidential_republic;
  }
  if (value == "parliamentary_republic") {
    return GovernmentType::parliamentary_republic;
  }
  if (value == "constitutional_monarchy") {
    return GovernmentType::constitutional_monarchy;
  }
  if (value == "absolute_monarchy") {
    return GovernmentType::absolute_monarchy;
  }
  if (value == "one_party_state") {
    return GovernmentType::one_party_state;
  }
  return std::nullopt;
}

[[nodiscard]] std::optional<RegimeType> parse_regime(std::string_view value) {
  if (value == "democracy") {
    return RegimeType::democracy;
  }
  if (value == "hybrid") {
    return RegimeType::hybrid;
  }
  if (value == "autocracy") {
    return RegimeType::autocracy;
  }
  return std::nullopt;
}

struct RawRegion {
  int start_line = 0;
  std::optional<std::string> id;
  std::optional<std::string> country;
  std::optional<std::string> name;
  std::optional<double> unrest;
  std::optional<double> population;
  std::optional<double> infrastructure;
  std::optional<double> unemployment;
  std::optional<double> food;
  std::optional<double> energy;
  std::optional<double> materials;
  std::optional<double> education;
  std::optional<double> healthcare;
  std::optional<double> crime;
  std::optional<double> gdp;
  std::unordered_map<std::string, int> field_lines;
};

std::string trim(std::string_view s) {
  while (!s.empty() &&
         std::isspace(static_cast<unsigned char>(s.front()))) {
    s.remove_prefix(1);
  }
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
    s.remove_suffix(1);
  }
  return std::string(s);
}

bool is_valid_id(std::string_view id) {
  if (id.empty()) {
    return false;
  }
  for (char c : id) {
    const unsigned char uc = static_cast<unsigned char>(c);
    if (!(std::isalnum(uc) || c == '_' || c == '-')) {
      return false;
    }
  }
  return true;
}

bool parse_double(std::string_view text, double& out) {
  const auto* begin = text.data();
  const auto* end = begin + text.size();
  double value = 0.0;
  auto [ptr, ec] = std::from_chars(begin, end, value);
  // from_chars accepts "nan", "inf" and "infinity". Reject them here, the
  // same way the save loader does, so no field can carry a non-finite value
  // into world state.
  if (ec != std::errc{} || ptr != end || !std::isfinite(value)) {
    return false;
  }
  out = value;
  return true;
}

void push_error(std::vector<LoadError>& errors, std::string file, int line,
                std::string message) {
  errors.push_back(LoadError{std::move(file), line, std::move(message)});
}

void require_field(std::vector<LoadError>& errors, const std::string& file,
                   int block_line, const std::optional<std::string>& value,
                   std::string_view field_name) {
  if (!value.has_value()) {
    push_error(errors, file, block_line,
               "missing required field '" + std::string(field_name) + "'");
  }
}

bool parse_file_into_raw(const std::string& path,
                         std::vector<RawCountry>& countries,
                         std::vector<RawRegion>& regions,
                         std::vector<LoadError>& errors) {
  std::ifstream in(path);
  if (!in) {
    push_error(errors, path, 0, "could not open file");
    return false;
  }

  BlockKind kind = BlockKind::None;
  RawCountry* country = nullptr;
  RawRegion* region = nullptr;

  std::string line;
  int line_no = 0;
  while (std::getline(in, line)) {
    ++line_no;
    // Strip UTF-8 BOM on first line if present.
    if (line_no == 1 && line.size() >= 3 &&
        static_cast<unsigned char>(line[0]) == 0xEF &&
        static_cast<unsigned char>(line[1]) == 0xBB &&
        static_cast<unsigned char>(line[2]) == 0xBF) {
      line.erase(0, 3);
    }

    const auto hash = line.find('#');
    if (hash != std::string::npos) {
      line.erase(hash);
    }
    const std::string text = trim(line);
    if (text.empty()) {
      continue;
    }

    if (text.front() == '[' && text.back() == ']') {
      const std::string tag = trim(std::string_view(text).substr(1, text.size() - 2));
      country = nullptr;
      region = nullptr;
      if (tag == "country") {
        kind = BlockKind::Country;
        countries.push_back(RawCountry{});
        country = &countries.back();
        country->start_line = line_no;
      } else if (tag == "region") {
        kind = BlockKind::Region;
        regions.push_back(RawRegion{});
        region = &regions.back();
        region->start_line = line_no;
      } else {
        kind = BlockKind::None;
        push_error(errors, path, line_no, "unknown block '" + tag + "'");
      }
      continue;
    }

    const auto eq = text.find('=');
    if (eq == std::string::npos) {
      push_error(errors, path, line_no,
                 "expected key = value (missing '=')");
      continue;
    }

    const std::string key = trim(std::string_view(text).substr(0, eq));
    const std::string value = trim(std::string_view(text).substr(eq + 1));
    if (key.empty()) {
      push_error(errors, path, line_no, "empty field name");
      continue;
    }
    if (kind == BlockKind::None || (country == nullptr && region == nullptr)) {
      push_error(errors, path, line_no,
                 "field '" + key + "' appears outside a [country] or [region] block");
      continue;
    }

    if (country != nullptr) {
      if (country->field_lines.count(key)) {
        push_error(errors, path, line_no,
                   "duplicate field '" + key + "' in country block");
        continue;
      }
      country->field_lines[key] = line_no;
      if (key == "id") {
        country->id = value;
      } else if (key == "name") {
        country->name = value;
      } else if (key == "iso2") {
        country->iso2 = value;
      } else if (key == "capital_region") {
        country->capital_region = value;
      } else if (key == "debt") {
        double parsed = 0.0;
        if (!parse_double(value, parsed)) {
          push_error(errors, path, line_no,
                     "debt must be a number, got '" + value + "'");
        } else if (parsed < 0.0) {
          push_error(errors, path, line_no,
                     "debt must be >= 0, got '" + value + "'");
        } else {
          country->debt = parsed;
        }
      } else if (key == "corruption") {
        double parsed = 0.0;
        if (!parse_double(value, parsed)) {
          push_error(errors, path, line_no,
                     "corruption must be a number, got '" + value + "'");
        } else if (parsed < 0.0 || parsed > 1.0) {
          push_error(errors, path, line_no,
                     "corruption must be in [0, 1], got '" + value + "'");
        } else {
          country->corruption = parsed;
        }
      } else if (key == "approval") {
        double parsed = 0.0;
        if (!parse_double(value, parsed)) {
          push_error(errors, path, line_no,
                     "approval must be a number, got '" + value + "'");
        } else if (parsed < 0.0 || parsed > 1.0) {
          push_error(errors, path, line_no,
                     "approval must be in [0, 1], got '" + value + "'");
        } else {
          country->approval = parsed;
        }
      } else if (key == "inflation") {
        double parsed = 0.0;
        if (!parse_double(value, parsed)) {
          push_error(errors, path, line_no,
                     "inflation must be a number, got '" + value + "'");
        } else if (parsed < -0.05 || parsed > 1.0) {
          push_error(errors, path, line_no,
                     "inflation must be in [-0.05, 1], got '" + value + "'");
        } else {
          country->inflation = parsed;
        }
      } else if (key == "interest_rate") {
        double parsed = 0.0;
        if (!parse_double(value, parsed)) {
          push_error(errors, path, line_no,
                     "interest_rate must be a number, got '" + value + "'");
        } else if (parsed < 0.0 || parsed > 1.0) {
          push_error(errors, path, line_no,
                     "interest_rate must be in [0, 1], got '" + value + "'");
        } else {
          country->interest_rate = parsed;
        }
      } else if (key == "tax_revenue_share") {
        double parsed = 0.0;
        if (!parse_double(value, parsed)) {
          push_error(errors, path, line_no,
                     "tax_revenue_share must be a number, got '" + value + "'");
        } else if (parsed < 0.0 || parsed > 1.0) {
          push_error(errors, path, line_no,
                     "tax_revenue_share must be in [0, 1], got '" + value + "'");
        } else {
          country->tax_revenue_share = parsed;
        }
      } else if (key == "government") {
        const auto parsed = parse_government(value);
        if (!parsed) {
          push_error(errors, path, line_no,
                     "government must be presidential_republic, "
                     "parliamentary_republic, constitutional_monarchy, "
                     "absolute_monarchy, or one_party_state, got '" +
                         value + "'");
        } else {
          country->government = parsed;
        }
      } else if (key == "regime") {
        const auto parsed = parse_regime(value);
        if (!parsed) {
          push_error(errors, path, line_no,
                     "regime must be democracy, hybrid, or autocracy, got '" + value + "'");
        } else {
          country->regime = parsed;
        }
      } else if (key == "leader") {
        if (value.empty()) {
          push_error(errors, path, line_no, "leader must be non-empty");
        } else {
          country->leader = value;
        }
      } else if (key == "active_personnel") {
        double parsed = 0.0;
        if (!parse_double(value, parsed)) {
          push_error(errors, path, line_no,
                     "active_personnel must be a number, got '" + value + "'");
        } else if (parsed < 0.0) {
          push_error(errors, path, line_no,
                     "active_personnel must be >= 0, got '" + value + "'");
        } else {
          country->active_personnel = parsed;
        }
      } else if (key == "military_gdp_share") {
        double parsed = 0.0;
        if (!parse_double(value, parsed)) {
          push_error(errors, path, line_no,
                     "military_gdp_share must be a number, got '" + value + "'");
        } else if (parsed < 0.0 || parsed > 1.0) {
          push_error(errors, path, line_no,
                     "military_gdp_share must be in [0, 1], got '" + value + "'");
        } else {
          country->military_gdp_share = parsed;
        }
      } else {
        push_error(errors, path, line_no,
                   "unknown country field '" + key + "'");
      }
      continue;
    }

    if (region != nullptr) {
      if (region->field_lines.count(key)) {
        push_error(errors, path, line_no,
                   "duplicate field '" + key + "' in region block");
        continue;
      }
      region->field_lines[key] = line_no;
      if (key == "id") {
        region->id = value;
      } else if (key == "country") {
        region->country = value;
      } else if (key == "name") {
        region->name = value;
      } else if (key == "unrest") {
        double parsed = 0.0;
        if (!parse_double(value, parsed)) {
          push_error(errors, path, line_no,
                     "unrest must be a number, got '" + value + "'");
        } else if (parsed < 0.0 || parsed > 1.0) {
          push_error(errors, path, line_no,
                     "unrest must be in [0, 1], got '" + value + "'");
        } else {
          region->unrest = parsed;
        }
      } else if (key == "population") {
        double parsed = 0.0;
        if (!parse_double(value, parsed)) {
          push_error(errors, path, line_no,
                     "population must be a number, got '" + value + "'");
        } else if (parsed < 0.0) {
          push_error(errors, path, line_no,
                     "population must be >= 0, got '" + value + "'");
        } else {
          region->population = parsed;
        }
      } else if (key == "infrastructure") {
        double parsed = 0.0;
        if (!parse_double(value, parsed)) {
          push_error(errors, path, line_no,
                     "infrastructure must be a number, got '" + value + "'");
        } else if (parsed < 0.0 || parsed > 1.0) {
          push_error(errors, path, line_no,
                     "infrastructure must be in [0, 1], got '" + value + "'");
        } else {
          region->infrastructure = parsed;
        }
      } else if (key == "unemployment") {
        double parsed = 0.0;
        if (!parse_double(value, parsed)) {
          push_error(errors, path, line_no,
                     "unemployment must be a number, got '" + value + "'");
        } else if (parsed < 0.0 || parsed > 1.0) {
          push_error(errors, path, line_no,
                     "unemployment must be in [0, 1], got '" + value + "'");
        } else {
          region->unemployment = parsed;
        }
      } else if (key == "food" || key == "energy" || key == "materials" || key == "gdp") {
        double parsed = 0.0;
        if (!parse_double(value, parsed)) {
          push_error(errors, path, line_no,
                     key + " must be a number, got '" + value + "'");
        } else if (parsed < 0.0) {
          push_error(errors, path, line_no,
                     key + " must be >= 0, got '" + value + "'");
        } else if (key == "food") {
          region->food = parsed;
        } else if (key == "energy") {
          region->energy = parsed;
        } else if (key == "materials") {
          region->materials = parsed;
        } else {
          region->gdp = parsed;
        }
      } else if (key == "education" || key == "healthcare" || key == "crime") {
        double parsed = 0.0;
        if (!parse_double(value, parsed)) {
          push_error(errors, path, line_no,
                     key + " must be a number, got '" + value + "'");
        } else if (parsed < 0.0 || parsed > 1.0) {
          push_error(errors, path, line_no,
                     key + " must be in [0, 1], got '" + value + "'");
        } else if (key == "education") {
          region->education = parsed;
        } else if (key == "healthcare") {
          region->healthcare = parsed;
        } else {
          region->crime = parsed;
        }
      } else {
        push_error(errors, path, line_no,
                   "unknown region field '" + key + "'");
      }
    }
  }

  return true;
}

}  // namespace

LoadResult load_world(std::string_view countries_path,
                      std::string_view regions_path) {
  LoadResult result;
  const std::string countries_file(countries_path);
  const std::string regions_file(regions_path);

  std::vector<RawCountry> raw_countries;
  std::vector<RawRegion> raw_regions;

  // Parse countries file: only country blocks expected.
  {
    std::vector<RawCountry> c;
    std::vector<RawRegion> unexpected;
    if (!parse_file_into_raw(countries_file, c, unexpected, result.errors)) {
      return result;
    }
    for (const auto& r : unexpected) {
      push_error(result.errors, countries_file, r.start_line,
                 "[region] block is not allowed in the countries file");
    }
    raw_countries = std::move(c);
  }

  // Parse regions file: only region blocks expected.
  {
    std::vector<RawCountry> unexpected;
    std::vector<RawRegion> r;
    if (!parse_file_into_raw(regions_file, unexpected, r, result.errors)) {
      return result;
    }
    for (const auto& c : unexpected) {
      push_error(result.errors, regions_file, c.start_line,
                 "[country] block is not allowed in the regions file");
    }
    raw_regions = std::move(r);
  }

  if (raw_countries.empty() && result.errors.empty()) {
    push_error(result.errors, countries_file, 0, "no [country] blocks found");
  }
  if (raw_regions.empty() && result.errors.empty()) {
    push_error(result.errors, regions_file, 0, "no [region] blocks found");
  }

  WorldData world;
  std::unordered_set<std::string> country_ids;
  std::unordered_set<std::string> region_ids;
  std::unordered_map<std::string, int> country_id_line;
  std::unordered_map<std::string, int> region_id_line;

  for (const auto& raw : raw_countries) {
    require_field(result.errors, countries_file, raw.start_line, raw.id, "id");
    require_field(result.errors, countries_file, raw.start_line, raw.name,
                  "name");
    require_field(result.errors, countries_file, raw.start_line, raw.iso2,
                  "iso2");
    require_field(result.errors, countries_file, raw.start_line,
                  raw.capital_region, "capital_region");

    if (!raw.id) {
      continue;
    }
    if (!is_valid_id(*raw.id)) {
      push_error(result.errors, countries_file,
                 raw.field_lines.count("id") ? raw.field_lines.at("id")
                                             : raw.start_line,
                 "invalid country id '" + *raw.id +
                     "' (use letters, digits, '_', '-')");
      continue;
    }
    if (country_ids.count(*raw.id)) {
      push_error(result.errors, countries_file,
                 raw.field_lines.count("id") ? raw.field_lines.at("id")
                                             : raw.start_line,
                 "duplicate country id '" + *raw.id + "'");
      continue;
    }
    if (raw.iso2 && (raw.iso2->size() != 2 ||
                     !std::isalpha(static_cast<unsigned char>((*raw.iso2)[0])) ||
                     !std::isalpha(static_cast<unsigned char>((*raw.iso2)[1])))) {
      push_error(result.errors, countries_file,
                 raw.field_lines.count("iso2") ? raw.field_lines.at("iso2")
                                               : raw.start_line,
                 "iso2 must be two letters, got '" + *raw.iso2 + "'");
    }

    if (!raw.name || !raw.iso2 || !raw.capital_region) {
      continue;
    }

    country_ids.insert(*raw.id);
    country_id_line[*raw.id] = raw.start_line;
    Country country;
    country.id = *raw.id;
    country.name = *raw.name;
    country.iso2 = *raw.iso2;
    country.capital_region = *raw.capital_region;
    if (raw.debt.has_value()) {
      country.debt = *raw.debt;
    }
    if (raw.corruption.has_value()) {
      country.corruption = *raw.corruption;
    }
    if (raw.approval.has_value()) {
      country.approval = *raw.approval;
    }
    if (raw.inflation.has_value()) {
      country.inflation = *raw.inflation;
    }
    if (raw.interest_rate.has_value()) {
      country.interest_rate = *raw.interest_rate;
    }
    if (raw.tax_revenue_share.has_value()) {
      country.tax_revenue_share = *raw.tax_revenue_share;
    }
    if (raw.government.has_value()) {
      country.government = *raw.government;
    }
    if (raw.regime.has_value()) {
      country.regime = *raw.regime;
    }
    if (raw.leader.has_value()) {
      country.leader = *raw.leader;
    }
    if (raw.active_personnel.has_value()) {
      country.active_personnel = *raw.active_personnel;
    }
    if (raw.military_gdp_share.has_value()) {
      country.military_gdp_share = *raw.military_gdp_share;
    }
    world.countries.push_back(std::move(country));
  }

  for (const auto& raw : raw_regions) {
    require_field(result.errors, regions_file, raw.start_line, raw.id, "id");
    require_field(result.errors, regions_file, raw.start_line, raw.country,
                  "country");
    require_field(result.errors, regions_file, raw.start_line, raw.name,
                  "name");
    if (!raw.unrest.has_value()) {
      push_error(result.errors, regions_file, raw.start_line,
                 "missing required field 'unrest'");
    }

    if (!raw.id) {
      continue;
    }
    if (!is_valid_id(*raw.id)) {
      push_error(result.errors, regions_file,
                 raw.field_lines.count("id") ? raw.field_lines.at("id")
                                             : raw.start_line,
                 "invalid region id '" + *raw.id +
                     "' (use letters, digits, '_', '-')");
      continue;
    }
    if (region_ids.count(*raw.id)) {
      push_error(result.errors, regions_file,
                 raw.field_lines.count("id") ? raw.field_lines.at("id")
                                             : raw.start_line,
                 "duplicate region id '" + *raw.id + "'");
      continue;
    }
    if (!raw.country || !raw.name || !raw.unrest) {
      continue;
    }
    if (!country_ids.count(*raw.country)) {
      push_error(result.errors, regions_file,
                 raw.field_lines.count("country") ? raw.field_lines.at("country")
                                                  : raw.start_line,
                 "region references unknown country '" + *raw.country + "'");
      continue;
    }

    region_ids.insert(*raw.id);
    region_id_line[*raw.id] = raw.start_line;
    Region region;
    region.id = *raw.id;
    region.country = *raw.country;
    region.name = *raw.name;
    region.unrest = *raw.unrest;
    if (raw.population.has_value()) {
      region.population = *raw.population;
    }
    if (raw.infrastructure.has_value()) {
      region.infrastructure = *raw.infrastructure;
    }
    if (raw.unemployment.has_value()) {
      region.unemployment = *raw.unemployment;
    }
    if (raw.food.has_value()) {
      region.food = *raw.food;
    }
    if (raw.energy.has_value()) {
      region.energy = *raw.energy;
    }
    if (raw.materials.has_value()) {
      region.materials = *raw.materials;
    }
    if (raw.education.has_value()) {
      region.education = *raw.education;
    }
    if (raw.healthcare.has_value()) {
      region.healthcare = *raw.healthcare;
    }
    if (raw.crime.has_value()) {
      region.crime = *raw.crime;
    }
    if (raw.gdp.has_value()) {
      region.gdp = *raw.gdp;
    }
    world.regions.push_back(std::move(region));
  }

  // Cross-check capital regions after both lists are known.
  for (const auto& c : world.countries) {
    if (!region_ids.count(c.capital_region)) {
      // Find original line if possible.
      int line = country_id_line.count(c.id) ? country_id_line.at(c.id) : 0;
      for (const auto& raw : raw_countries) {
        if (raw.id && *raw.id == c.id && raw.field_lines.count("capital_region")) {
          line = raw.field_lines.at("capital_region");
          break;
        }
      }
      push_error(result.errors, countries_file, line,
                 "capital_region '" + c.capital_region +
                     "' does not match any region id");
    } else {
      // Capital must belong to this country.
      for (const auto& r : world.regions) {
        if (r.id == c.capital_region && r.country != c.id) {
          int line = 0;
          for (const auto& raw : raw_countries) {
            if (raw.id && *raw.id == c.id &&
                raw.field_lines.count("capital_region")) {
              line = raw.field_lines.at("capital_region");
              break;
            }
          }
          push_error(result.errors, countries_file, line,
                     "capital_region '" + c.capital_region +
                         "' belongs to country '" + r.country +
                         "', not '" + c.id + "'");
        }
      }
    }
  }

  if (result.errors.empty()) {
    result.world = std::move(world);
  }
  return result;
}

}  // namespace gsg::data
