#include "gsg/borders/labels.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace gsg::borders {
namespace {

[[noreturn]] void fail(const std::string& path, const std::string& detail) {
  throw std::runtime_error("borders labels: " + path + ": " + detail);
}

}  // namespace

LabelIndex LabelIndex::load(const std::string& path) {
  std::ifstream in(path);
  if (!in) {
    fail(path, "could not open file for reading");
  }

  LabelIndex g;
  std::string line;
  if (!std::getline(in, line)) {
    fail(path, "empty file");
  }
  if (!line.empty() && line.back() == '\r') {
    line.pop_back();
  }
  if (line != "GSGBLABELS 1") {
    fail(path, "unsupported header: " + line);
  }

  std::size_t expect_countries = 0;
  std::size_t expect_regions = 0;

  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty()) {
      continue;
    }
    std::istringstream iss(line);
    std::string tag;
    iss >> tag;
    if (tag == "method") {
      std::getline(iss >> std::ws, g.method_);
    } else if (tag == "adm0_count") {
      iss >> expect_countries;
    } else if (tag == "adm1_count") {
      iss >> expect_regions;
    } else if (tag == "note") {
      // documentation line
    } else if (tag == "C") {
      std::string iso;
      LabelPoint pt;
      iss >> iso >> pt.lat >> pt.lon;
      if (iso.size() != 3 || !iss) {
        fail(path, "bad country label line: " + line);
      }
      g.country_isos_.push_back(iso);
      g.country_points_.push_back(pt);
    } else if (tag == "R") {
      RegionLabel rl;
      iss >> rl.iso >> rl.region_id >> rl.point.lat >> rl.point.lon;
      if (rl.iso.size() != 3 || rl.region_id.empty() || !iss) {
        fail(path, "bad region label line: " + line);
      }
      g.region_labels_.push_back(std::move(rl));
    } else {
      fail(path, "unknown key: " + tag);
    }
  }

  if (g.country_isos_.size() != expect_countries) {
    fail(path, "adm0_count mismatch");
  }
  if (g.region_labels_.size() != expect_regions) {
    fail(path, "adm1_count mismatch");
  }
  if (!std::is_sorted(g.country_isos_.begin(), g.country_isos_.end())) {
    fail(path, "country labels are not sorted by ISO");
  }

  return g;
}

const LabelPoint* LabelIndex::country_label(const std::string& iso) const {
  const auto it =
      std::lower_bound(country_isos_.begin(), country_isos_.end(), iso);
  if (it == country_isos_.end() || *it != iso) {
    return nullptr;
  }
  return &country_points_[static_cast<std::size_t>(it - country_isos_.begin())];
}

const LabelPoint* LabelIndex::region_label(const std::string& iso,
                                           const std::string& region_id) const {
  RegionLabel key{iso, region_id, {}};
  const auto it = std::lower_bound(
      region_labels_.begin(), region_labels_.end(), key,
      [](const RegionLabel& a, const RegionLabel& b) {
        if (a.iso != b.iso) {
          return a.iso < b.iso;
        }
        return a.region_id < b.region_id;
      });
  if (it == region_labels_.end() || it->iso != iso ||
      it->region_id != region_id) {
    return nullptr;
  }
  return &it->point;
}

}  // namespace gsg::borders
