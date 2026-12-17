#include "gsg/ui/stat_label.hpp"

#include <cmath>
#include <optional>

#include <iostream>
#include <string>

namespace {

int g_failed = 0;

void expect(bool cond, const std::string& label) {
  if (!cond) {
    std::cerr << "FAIL: " << label << '\n';
    ++g_failed;
  } else {
    std::cout << "ok: " << label << '\n';
  }
}

}  // namespace

int main() {
  using gsg::ui::format_stat_line;
  using gsg::ui::StatDisplay;

  expect(format_stat_line({"Gross debt", 62.14, "percent of GDP", 2024, "sourced"}, 1) ==
             "Gross debt: 62.1 percent of GDP (2024, sourced)",
         "sourced value shows number, unit, year and status");

  expect(format_stat_line({"Inflation", 3.0, "", 2025, "estimated"}, 1) ==
             "Inflation: 3.0 (2025, estimated)",
         "estimated value is marked estimated and has no unit");

  expect(format_stat_line({"Gross debt", std::nullopt, "percent of GDP", std::nullopt, "missing"}, 1) ==
             "Gross debt: missing",
         "missing value shows no number");

  expect(format_stat_line({"Gross debt", 12.0, "percent of GDP", 2020, "missing"}, 1) ==
             "Gross debt: missing",
         "a missing status hides a number even if one is passed in");

  expect(format_stat_line({"Population", 16500000.0, "", 2024, "sourced"}, 0) ==
             "Population: 16500000 (2024, sourced)",
         "zero decimals for large counts");

  expect(format_stat_line({"Tax take", 10.0, "", std::nullopt, "sourced"}, 1) ==
             "Tax take: 10.0 (sourced)",
         "no year still shows status");

  expect(format_stat_line({"Odd", 1.0, "", std::nullopt, ""}, 1) ==
             "Odd: 1.0 (unknown)",
         "empty status reads unknown");

  expect(format_stat_line({"Bad", std::nan(""), "", 2024, "sourced"}, 1) ==
             "Bad: missing",
         "non-finite value is treated as missing");

  expect(gsg::ui::format_stat_tag({"Debt", 62.14, "", 2024, "sourced"}, 1) ==
             "ref 62.1 (2024, sourced)",
         "tag shows the reference value, year and status");
  expect(gsg::ui::format_stat_tag({"Debt", std::nullopt, "", std::nullopt, "missing"}, 1) ==
             "ref missing",
         "tag for a missing value");

  if (g_failed != 0) {
    std::cerr << g_failed << " check(s) failed\n";
    return 1;
  }
  std::cout << "all stat label checks passed\n";
  return 0;
}
