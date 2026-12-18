#include "gsg/ui/stat_label.hpp"

#include <cmath>
#include <cstdio>

namespace gsg::ui {

std::string format_stat_line(const StatDisplay& stat, int decimals) {
  std::string out = stat.label;
  out += ": ";
  const bool missing = stat.status == "missing";
  if (missing || !stat.value || !std::isfinite(*stat.value)) {
    out += "missing";
    return out;
  }
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.*f", decimals, *stat.value);
  out += buf;
  if (!stat.unit.empty()) {
    out += ' ';
    out += stat.unit;
  }
  out += " (";
  if (stat.year) {
    out += std::to_string(*stat.year);
    out += ", ";
  }
  out += stat.status.empty() ? std::string{"unknown"} : std::string{stat.status};
  out += ')';
  return out;
}

std::string format_stat_tag(const StatDisplay& stat, int decimals) {
  const bool missing = stat.status == "missing";
  if (missing || !stat.value || !std::isfinite(*stat.value)) {
    return "ref missing";
  }
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.*f", decimals, *stat.value);
  std::string out = "ref ";
  out += buf;
  out += " (";
  if (stat.year) {
    out += std::to_string(*stat.year);
    out += ", ";
  }
  out += stat.status.empty() ? std::string{"unknown"} : std::string{stat.status};
  out += ')';
  return out;
}

}  // namespace gsg::ui
