#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gsg::data {

/// How a published national indicator is known (see data/world/statistics/README.md).
enum class StatStatus {
  Sourced,    ///< The provider's newest observation in the window.
  Estimated,  ///< The provider's estimate or projection.
  Missing,    ///< No usable observation. The value is absent, never filled.
  Unknown,    ///< A status string this build does not recognise.
};

/// One row of data/world/statistics/indicators.csv.
struct StatRow {
  std::string iso3;
  std::string indicator;
  /// Empty when the row is missing.
  std::optional<double> value;
  std::string unit;
  /// Year of the observation. Empty when the row is missing.
  std::optional<int> year;
  StatStatus status{StatStatus::Unknown};
  std::string provider;
  std::string source_code;
  std::string license;
  std::string retrieved;
  std::string note;
};

/// Maps the CSV status word ("sourced", "estimated", "missing") to the enum.
[[nodiscard]] StatStatus parse_stat_status(std::string_view word) noexcept;

/// Lower-case status word, as written in the CSV. "unknown" for Unknown.
[[nodiscard]] std::string_view stat_status_word(StatStatus status) noexcept;

/// Parses indicators.csv text. Handles quoted fields (with "" escapes and
/// commas or line breaks inside quotes). Returns an error message in `error`
/// and an empty result when the header is wrong or a row is malformed.
[[nodiscard]] std::vector<StatRow> parse_statistics_csv(std::string_view text,
                                                        std::string& error);

/// Reads and parses an indicators.csv file. Returns an empty result and sets
/// `error` when the file cannot be read or does not parse.
[[nodiscard]] std::vector<StatRow> load_statistics_file(const std::string& path,
                                                        std::string& error);

}  // namespace gsg::data
