#include "gsg/ui/cause_list.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace gsg::ui {

std::vector<CauseLine> largest_causes(std::vector<CauseLine> lines,
                                      std::size_t max_lines, double min_abs) {
  std::erase_if(lines, [min_abs](const CauseLine& line) {
    return !std::isfinite(line.amount) || std::fabs(line.amount) <= min_abs;
  });
  std::stable_sort(lines.begin(), lines.end(),
                   [](const CauseLine& a, const CauseLine& b) {
                     const double fa = std::fabs(a.amount);
                     const double fb = std::fabs(b.amount);
                     if (fa != fb) {
                       return fa > fb;
                     }
                     return a.label < b.label;
                   });
  if (lines.size() > max_lines) {
    lines.resize(max_lines);
  }
  return lines;
}

std::string format_cause(const CauseLine& line, int decimals) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.*f", decimals, std::fabs(line.amount));
  std::string out = line.label;
  out += line.amount < 0.0 ? ": -" : ": +";
  out += buf;
  return out;
}

}  // namespace gsg::ui
