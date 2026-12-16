// Build data/borders/neighbors.txt from GSGB packs.
//
// Touch rule: sample every ring edge into square lon/lat cells of CELL_DEG
// degrees (~111 m at the equator when CELL_DEG=0.001). Two entities are land
// neighbors if they co-occupy at least MIN_SHARED cells. That cell size is the
// tolerance when source vertices do not match exactly across single-country
// files. Water gaps wider than ~CELL_DEG do not match.

#include "gsg/borders/borders.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

constexpr double kCellDeg = 0.001;
constexpr int kMinShared = 2;

using Cell = std::uint64_t;

Cell pack_cell(int ix, int iy) {
  return (static_cast<Cell>(static_cast<std::uint32_t>(ix)) << 32) |
         static_cast<Cell>(static_cast<std::uint32_t>(iy));
}

void rasterize_ring(const gsg::borders::Ring& ring, double cell,
                    std::vector<Cell>& out) {
  if (ring.points.size() < 2) {
    return;
  }
  const double inv = 1.0 / cell;
  for (std::size_t i = 0; i + 1 < ring.points.size(); ++i) {
    const double x0 = ring.points[i].lon;
    const double y0 = ring.points[i].lat;
    const double x1 = ring.points[i + 1].lon;
    const double y1 = ring.points[i + 1].lat;
    const double dx = x1 - x0;
    const double dy = y1 - y0;
    const double dist = std::hypot(dx, dy);
    const int steps = std::max(1, static_cast<int>(std::ceil(dist * inv)));
    for (int s = 0; s <= steps; ++s) {
      const double t = static_cast<double>(s) / static_cast<double>(steps);
      const double x = x0 + t * dx;
      const double y = y0 + t * dy;
      const int ix = static_cast<int>(std::floor(x * inv));
      const int iy = static_cast<int>(std::floor(y * inv));
      out.push_back(pack_cell(ix, iy));
    }
  }
}

void rasterize_rings(const std::vector<gsg::borders::Ring>& rings, double cell,
                     std::vector<Cell>& out) {
  out.clear();
  for (const auto& ring : rings) {
    rasterize_ring(ring, cell, out);
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
}

struct Invert {
  // cell -> first owner (as owner+1). 0 means unused; if a second distinct
  // owner appears, move to multi and set first[cell]=0.
  std::unordered_map<Cell, std::uint32_t> first;
  std::unordered_map<Cell, std::vector<std::uint32_t>> multi;

  void add(Cell cell, std::uint32_t owner) {
    auto it = first.find(cell);
    if (it == first.end()) {
      first.emplace(cell, owner + 1);
      return;
    }
    if (it->second == 0) {
      auto& v = multi[cell];
      if (std::find(v.begin(), v.end(), owner) == v.end()) {
        v.push_back(owner);
      }
      return;
    }
    const std::uint32_t existing = it->second - 1;
    if (existing == owner) {
      return;
    }
    multi[cell] = {existing, owner};
    it->second = 0;
  }
};

void add_pair_counts(std::unordered_map<std::uint64_t, int>& counts,
                     const std::vector<std::uint32_t>& owners) {
  std::vector<std::uint32_t> u = owners;
  std::sort(u.begin(), u.end());
  u.erase(std::unique(u.begin(), u.end()), u.end());
  for (std::size_t i = 0; i < u.size(); ++i) {
    for (std::size_t j = i + 1; j < u.size(); ++j) {
      const std::uint64_t key =
          (static_cast<std::uint64_t>(u[i]) << 32) | u[j];
      counts[key] += 1;
    }
  }
}

}  // namespace

int main(int argc, char** argv) {
  std::string manifest = "data/borders/manifest.gsgbm";
  std::string out_path = "data/borders/neighbors.txt";
  if (argc >= 2) {
    manifest = argv[1];
  }
  if (argc >= 3) {
    out_path = argv[2];
  }

  std::cerr << "Loading " << manifest << "...\n";
  const auto dataset = gsg::borders::load_manifest(manifest);
  std::cerr << "countries=" << dataset.countries.size() << '\n';

  Invert adm0;
  Invert adm1;
  std::vector<Cell> tmp;
  std::vector<std::string> region_keys;  // "ISO\tID"
  region_keys.reserve(4000);

  for (std::uint32_t ci = 0; ci < dataset.countries.size(); ++ci) {
    const auto& c = dataset.countries[ci];
    rasterize_rings(c.rings, kCellDeg, tmp);
    for (Cell cell : tmp) {
      adm0.add(cell, ci);
    }
    for (std::uint32_t ri = 0; ri < c.regions.size(); ++ri) {
      const auto ridx = static_cast<std::uint32_t>(region_keys.size());
      region_keys.push_back(c.iso + "\t" + c.regions[ri].id);
      rasterize_rings(c.regions[ri].rings, kCellDeg, tmp);
      for (Cell cell : tmp) {
        adm1.add(cell, ridx);
      }
    }
    if ((ci + 1) % 25 == 0 || ci + 1 == dataset.countries.size()) {
      std::cerr << "  indexed " << (ci + 1) << "/" << dataset.countries.size()
                << " " << c.iso << " adm0_first=" << adm0.first.size()
                << " adm0_multi=" << adm0.multi.size()
                << " adm1_multi=" << adm1.multi.size() << '\n';
    }
  }

  std::unordered_map<std::uint64_t, int> adm0_counts;
  for (const auto& [cell, owners] : adm0.multi) {
    (void)cell;
    add_pair_counts(adm0_counts, owners);
  }
  std::unordered_map<std::uint64_t, int> adm1_counts;
  for (const auto& [cell, owners] : adm1.multi) {
    (void)cell;
    add_pair_counts(adm1_counts, owners);
  }

  std::vector<std::vector<std::string>> adm0_adj(dataset.countries.size());
  int adm0_edges = 0;
  for (const auto& [key, count] : adm0_counts) {
    if (count < kMinShared) {
      continue;
    }
    const auto a = static_cast<std::uint32_t>(key >> 32);
    const auto b = static_cast<std::uint32_t>(key & 0xffffffffu);
    adm0_adj[a].push_back(dataset.countries[b].iso);
    adm0_adj[b].push_back(dataset.countries[a].iso);
    ++adm0_edges;
  }
  for (auto& v : adm0_adj) {
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
  }

  std::vector<std::vector<std::pair<std::string, std::string>>> adm1_adj(
      region_keys.size());
  int adm1_edges = 0;
  for (const auto& [key, count] : adm1_counts) {
    if (count < kMinShared) {
      continue;
    }
    const auto a = static_cast<std::uint32_t>(key >> 32);
    const auto b = static_cast<std::uint32_t>(key & 0xffffffffu);
    const auto& ka = region_keys[a];
    const auto& kb = region_keys[b];
    const auto spa = ka.find('\t');
    const auto spb = kb.find('\t');
    adm1_adj[a].push_back({kb.substr(0, spb), kb.substr(spb + 1)});
    adm1_adj[b].push_back({ka.substr(0, spa), ka.substr(spa + 1)});
    ++adm1_edges;
  }
  for (auto& v : adm1_adj) {
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
  }

  // Deterministic country order by ISO.
  std::vector<std::uint32_t> order(dataset.countries.size());
  for (std::uint32_t i = 0; i < order.size(); ++i) {
    order[i] = i;
  }
  std::sort(order.begin(), order.end(), [&](std::uint32_t a, std::uint32_t b) {
    return dataset.countries[a].iso < dataset.countries[b].iso;
  });

  std::ofstream out(out_path);
  if (!out) {
    std::cerr << "could not write " << out_path << '\n';
    return 1;
  }
  out << "GSGBNEIGHBORS 1\n";
  out << "cell_degrees " << kCellDeg << '\n';
  out << "min_shared_cells " << kMinShared << '\n';
  out << "touch_rule sample every ring edge into square lon/lat cells of "
      << kCellDeg << " degrees (~" << static_cast<int>(kCellDeg * 111000)
      << " m at equator); two entities are land neighbors if they co-occupy >= "
      << kMinShared
      << " cells. Provides tolerance when source vertices do not match exactly. "
         "Not a geodesic buffer; water gaps wider than ~cell size do not match.\n";
  out << "adm0_count " << dataset.countries.size() << '\n';
  out << "adm0_undirected_edges " << adm0_edges << '\n';
  out << "adm1_count " << region_keys.size() << '\n';
  out << "adm1_undirected_edges " << adm1_edges << '\n';

  for (std::uint32_t ci : order) {
    out << "C " << dataset.countries[ci].iso << '\n';
    for (const auto& n : adm0_adj[ci]) {
      out << "N " << n << '\n';
    }
  }

  std::vector<std::uint32_t> rorder(region_keys.size());
  for (std::uint32_t i = 0; i < rorder.size(); ++i) {
    rorder[i] = i;
  }
  std::sort(rorder.begin(), rorder.end(), [&](std::uint32_t a, std::uint32_t b) {
    return region_keys[a] < region_keys[b];
  });
  for (std::uint32_t ri : rorder) {
    const auto sp = region_keys[ri].find('\t');
    out << "R " << region_keys[ri].substr(0, sp) << ' '
        << region_keys[ri].substr(sp + 1) << '\n';
    for (const auto& n : adm1_adj[ri]) {
      out << "N " << n.first << ' ' << n.second << '\n';
    }
  }

  std::cerr << "Wrote " << out_path << " adm0_edges=" << adm0_edges
            << " adm1_edges=" << adm1_edges << '\n';

  // Quick sanity on stdout.
  auto dump = [&](const std::string& iso) {
    for (std::uint32_t ci : order) {
      if (dataset.countries[ci].iso == iso) {
        std::cerr << iso << " ->";
        for (const auto& n : adm0_adj[ci]) {
          std::cerr << ' ' << n;
        }
        std::cerr << '\n';
        return;
      }
    }
  };
  dump("USA");
  dump("ISL");
  dump("MCO");

  return 0;
}
