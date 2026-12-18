#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace gsg::ui {

/// One statistic to show, with where its number came from.
struct StatDisplay {
  std::string label;
  std::optional<double> value;
  std::string unit;
  std::optional<int> year;
  /// "sourced", "estimated", "missing", or anything else (shown as given).
  std::string_view status;
};

/// "Gross debt: 62.1 percent of GDP, 2024, sourced". Estimated values are
/// marked "estimated". A missing value reads "Gross debt: missing" and never
/// shows a number, even if one is passed in.
[[nodiscard]] std::string format_stat_line(const StatDisplay& stat, int decimals);

/// Short tag for a row value, e.g. "ref 62.1 (2024, sourced)" or "ref missing".
[[nodiscard]] std::string format_stat_tag(const StatDisplay& stat, int decimals);

}  // namespace gsg::ui
