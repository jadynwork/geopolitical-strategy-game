#include "gsg/borders/neighbors.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace gsg::borders {
namespace {

[[noreturn]] void fail(const std::string& path, const std::string& detail) {
  throw std::runtime_error("borders neighbors: " + path + ": " + detail);
}

}  // namespace

std::size_t NeighborGraph::find_country(const std::vector<std::string>& isos,
                                        const std::string& iso) {
  const auto it = std::lower_bound(isos.begin(), isos.end(), iso);
  if (it == isos.end() || *it != iso) {
    return static_cast<std::size_t>(-1);
  }
  return static_cast<std::size_t>(it - isos.begin());
}

std::size_t NeighborGraph::find_region(const std::vector<RegionRef>& keys,
                                       const std::string& iso,
                                       const std::string& region_id) {
  RegionRef key{iso, region_id};
  const auto it = std::lower_bound(
      keys.begin(), keys.end(), key,
      [](const RegionRef& a, const RegionRef& b) {
        if (a.iso != b.iso) {
          return a.iso < b.iso;
        }
        return a.region_id < b.region_id;
      });
  if (it == keys.end() || it->iso != iso || it->region_id != region_id) {
    return static_cast<std::size_t>(-1);
  }
  return static_cast<std::size_t>(it - keys.begin());
}

NeighborGraph NeighborGraph::load(const std::string& path) {
  std::ifstream in(path);
  if (!in) {
    fail(path, "could not open file for reading");
  }

  NeighborGraph g;
  std::string line;
  if (!std::getline(in, line)) {
    fail(path, "empty file");
  }
  if (!line.empty() && line.back() == '\r') {
    line.pop_back();
  }
  if (line != "GSGBNEIGHBORS 1") {
    fail(path, "unsupported header: " + line);
  }

  enum class Mode { Header, Country, Region };
  Mode mode = Mode::Header;
  std::string country_iso;
  std::string region_iso;
  std::string region_id;
  std::vector<std::string> cur_country_n;
  std::vector<RegionRef> cur_region_n;

  auto flush_country = [&]() {
    if (country_iso.empty()) {
      return;
    }
    g.country_isos_.push_back(country_iso);
    std::sort(cur_country_n.begin(), cur_country_n.end());
    cur_country_n.erase(std::unique(cur_country_n.begin(), cur_country_n.end()),
                        cur_country_n.end());
    g.country_neighbors_.push_back(std::move(cur_country_n));
    cur_country_n.clear();
    country_iso.clear();
  };

  auto flush_region = [&]() {
    if (region_iso.empty() || region_id.empty()) {
      return;
    }
    g.region_keys_.push_back(RegionRef{region_iso, region_id});
    std::sort(cur_region_n.begin(), cur_region_n.end(),
              [](const RegionRef& a, const RegionRef& b) {
                if (a.iso != b.iso) {
                  return a.iso < b.iso;
                }
                return a.region_id < b.region_id;
              });
    cur_region_n.erase(std::unique(cur_region_n.begin(), cur_region_n.end(),
                                   [](const RegionRef& a, const RegionRef& b) {
                                     return a.iso == b.iso &&
                                            a.region_id == b.region_id;
                                   }),
                       cur_region_n.end());
    g.region_neighbors_.push_back(std::move(cur_region_n));
    cur_region_n.clear();
    region_iso.clear();
    region_id.clear();
  };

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
    if (tag == "cell_degrees") {
      iss >> g.cell_degrees_;
    } else if (tag == "min_shared_cells") {
      iss >> g.min_shared_cells_;
    } else if (tag == "touch_rule") {
      // Rest of line is documentation; ignore.
    } else if (tag == "adm0_count") {
      iss >> g.country_count_;
    } else if (tag == "adm0_undirected_edges") {
      iss >> g.country_edges_;
    } else if (tag == "adm1_count") {
      iss >> g.region_count_;
    } else if (tag == "adm1_undirected_edges") {
      iss >> g.region_edges_;
    } else if (tag == "C") {
      flush_country();
      flush_region();
      mode = Mode::Country;
      iss >> country_iso;
      if (country_iso.size() != 3) {
        fail(path, "bad country ISO: " + country_iso);
      }
    } else if (tag == "R") {
      flush_country();
      flush_region();
      mode = Mode::Region;
      iss >> region_iso >> region_id;
      if (region_iso.size() != 3 || region_id.empty()) {
        fail(path, "bad region key on line: " + line);
      }
    } else if (tag == "N") {
      if (mode == Mode::Country) {
        std::string niso;
        iss >> niso;
        if (niso.size() != 3) {
          fail(path, "bad neighbor ISO: " + niso);
        }
        cur_country_n.push_back(niso);
      } else if (mode == Mode::Region) {
        std::string niso;
        std::string nrid;
        iss >> niso >> nrid;
        if (niso.size() != 3 || nrid.empty()) {
          fail(path, "bad region neighbor on line: " + line);
        }
        cur_region_n.push_back(RegionRef{niso, nrid});
      } else {
        fail(path, "neighbor line outside of C/R block");
      }
    } else {
      fail(path, "unknown key: " + tag);
    }
  }
  flush_country();
  flush_region();

  if (g.country_isos_.size() != g.country_count_) {
    fail(path, "adm0_count mismatch");
  }
  if (g.region_keys_.size() != g.region_count_) {
    fail(path, "adm1_count mismatch");
  }

  // Ensure country list is sorted (builder writes sorted; verify).
  if (!std::is_sorted(g.country_isos_.begin(), g.country_isos_.end())) {
    fail(path, "country blocks are not sorted by ISO");
  }

  return g;
}

std::vector<std::string> NeighborGraph::country_neighbors(
    const std::string& iso) const {
  const auto idx = find_country(country_isos_, iso);
  if (idx == static_cast<std::size_t>(-1)) {
    return {};
  }
  return country_neighbors_[idx];
}

std::vector<RegionRef> NeighborGraph::region_neighbors(
    const std::string& iso, const std::string& region_id) const {
  const auto idx = find_region(region_keys_, iso, region_id);
  if (idx == static_cast<std::size_t>(-1)) {
    return {};
  }
  return region_neighbors_[idx];
}

}  // namespace gsg::borders
