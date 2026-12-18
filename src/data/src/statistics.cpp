#include "gsg/data/statistics.hpp"

#include <charconv>
#include <fstream>
#include <sstream>
#include <system_error>
#include <cmath>
#include <cstddef>

namespace gsg::data {

namespace {

constexpr std::string_view k_header =
    "iso3,indicator,value,unit,year,status,provider,source_code,license,retrieved,note";
constexpr std::size_t k_columns = 11;

// Splits one CSV record starting at `pos`. Advances `pos` past the record's
// line break. Returns false on an unterminated quote.
bool read_record(std::string_view text, std::size_t& pos,
                 std::vector<std::string>& fields) {
  fields.clear();
  std::string field;
  bool quoted = false;
  bool field_started = false;
  while (pos < text.size()) {
    const char c = text[pos];
    if (quoted) {
      if (c == '"') {
        if (pos + 1 < text.size() && text[pos + 1] == '"') {
          field.push_back('"');
          pos += 2;
          continue;
        }
        quoted = false;
        ++pos;
        continue;
      }
      field.push_back(c);
      ++pos;
      continue;
    }
    if (c == '"' && !field_started) {
      quoted = true;
      field_started = true;
      ++pos;
      continue;
    }
    if (c == ',') {
      fields.push_back(std::move(field));
      field.clear();
      field_started = false;
      ++pos;
      continue;
    }
    if (c == '\n' || c == '\r') {
      ++pos;
      if (c == '\r' && pos < text.size() && text[pos] == '\n') {
        ++pos;
      }
      fields.push_back(std::move(field));
      return true;
    }
    field.push_back(c);
    field_started = true;
    ++pos;
  }
  if (quoted) {
    return false;
  }
  fields.push_back(std::move(field));
  return true;
}

std::optional<double> parse_value(const std::string& s) {
  if (s.empty()) {
    return std::nullopt;
  }
  double v = 0.0;
  const char* first = s.data();
  const char* last = s.data() + s.size();
  const auto [ptr, ec] = std::from_chars(first, last, v);
  if (ec != std::errc{} || ptr != last || !std::isfinite(v)) {
    return std::nullopt;
  }
  return v;
}

std::optional<int> parse_year(const std::string& s) {
  if (s.empty()) {
    return std::nullopt;
  }
  int y = 0;
  const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), y);
  if (ec != std::errc{} || ptr != s.data() + s.size()) {
    return std::nullopt;
  }
  return y;
}

}  // namespace

StatStatus parse_stat_status(std::string_view word) noexcept {
  if (word == "sourced") {
    return StatStatus::Sourced;
  }
  if (word == "estimated") {
    return StatStatus::Estimated;
  }
  if (word == "missing") {
    return StatStatus::Missing;
  }
  return StatStatus::Unknown;
}

std::string_view stat_status_word(StatStatus status) noexcept {
  switch (status) {
    case StatStatus::Sourced:
      return "sourced";
    case StatStatus::Estimated:
      return "estimated";
    case StatStatus::Missing:
      return "missing";
    case StatStatus::Unknown:
      break;
  }
  return "unknown";
}

std::vector<StatRow> parse_statistics_csv(std::string_view text,
                                          std::string& error) {
  error.clear();
  std::vector<StatRow> rows;
  std::size_t pos = 0;
  std::vector<std::string> fields;

  if (!read_record(text, pos, fields)) {
    error = "unterminated quote in header";
    return {};
  }
  if (fields.size() != k_columns) {
    error = "header has " + std::to_string(fields.size()) + " columns, want " +
            std::to_string(k_columns);
    return {};
  }
  std::string joined;
  for (std::size_t i = 0; i < fields.size(); ++i) {
    if (i > 0) {
      joined.push_back(',');
    }
    joined += fields[i];
  }
  if (joined != k_header) {
    error = "unexpected header";
    return {};
  }

  std::size_t line = 1;
  while (pos < text.size()) {
    ++line;
    if (!read_record(text, pos, fields)) {
      error = "unterminated quote on line " + std::to_string(line);
      return {};
    }
    if (fields.size() == 1 && fields[0].empty()) {
      continue;  // blank line
    }
    if (fields.size() != k_columns) {
      error = "line " + std::to_string(line) + " has " +
              std::to_string(fields.size()) + " fields, want " +
              std::to_string(k_columns);
      return {};
    }
    StatRow row;
    row.iso3 = fields[0];
    row.indicator = fields[1];
    row.value = parse_value(fields[2]);
    row.unit = fields[3];
    row.year = parse_year(fields[4]);
    row.status = parse_stat_status(fields[5]);
    row.provider = fields[6];
    row.source_code = fields[7];
    row.license = fields[8];
    row.retrieved = fields[9];
    row.note = fields[10];
    rows.push_back(std::move(row));
  }
  return rows;
}

std::vector<StatRow> load_statistics_file(const std::string& path, std::string& error) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    error = "cannot open " + path;
    return {};
  }
  std::ostringstream buffer;
  buffer << in.rdbuf();
  return parse_statistics_csv(buffer.str(), error);
}

}  // namespace gsg::data
