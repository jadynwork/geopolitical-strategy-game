#include "gsg/ui/cause_list.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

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
  using gsg::ui::CauseLine;
  using gsg::ui::format_cause;
  using gsg::ui::largest_causes;

  {
    const auto out = largest_causes({}, 6);
    expect(out.empty(), "empty input gives empty list");
  }

  {
    const auto out = largest_causes(
        {{"Small", 0.5}, {"Big out", -40.0}, {"Zero", 0.0}, {"Mid", 7.0}}, 6);
    expect(out.size() == 3, "zero lines are dropped");
    expect(out.size() == 3 && out[0].label == "Big out",
           "largest absolute amount comes first, even when negative");
    expect(out.size() == 3 && out[1].label == "Mid",
           "next largest follows");
  }

  {
    const auto out = largest_causes(
        {{"b", 5.0}, {"a", 5.0}, {"c", -5.0}}, 6);
    expect(out.size() == 3 && out[0].label == "a" && out[1].label == "b" &&
               out[2].label == "c",
           "ties on absolute amount sort by label");
  }

  {
    const auto out = largest_causes(
        {{"one", 1.0}, {"two", 2.0}, {"three", 3.0}, {"four", 4.0}}, 2);
    expect(out.size() == 2 && out[0].label == "four" && out[1].label == "three",
           "max_lines keeps only the largest");
  }

  {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const auto out = largest_causes(
        {{"nan", nan}, {"inf", inf}, {"ok", 2.0}}, 6);
    expect(out.size() == 1 && out[0].label == "ok",
           "non-finite amounts are dropped");
  }

  {
    const auto out = largest_causes({{"tiny", 1e-12}, {"real", 0.01}}, 6);
    expect(out.size() == 1 && out[0].label == "real",
           "amounts at or below min_abs are dropped");
  }

  expect(format_cause({"Income tax", 12.34}, 1) == "Income tax: +12.3",
         "positive line formats with plus sign");
  expect(format_cause({"Upkeep", -4.0}, 1) == "Upkeep: -4.0",
         "negative line formats with minus sign and no double sign");
  expect(format_cause({"Population", 16500000.0}, 0) == "Population: +16500000",
         "zero decimals formats whole numbers");

  if (g_failed != 0) {
    std::cerr << g_failed << " check(s) failed\n";
    return 1;
  }
  std::cout << "all cause list checks passed\n";
  return 0;
}
