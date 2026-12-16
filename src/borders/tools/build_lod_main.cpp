#include "gsg/borders/borders.hpp"
#include "gsg/borders/lod.hpp"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {

std::size_t count_points(const gsg::borders::Dataset& ds) {
  std::size_t n = 0;
  for (const auto& c : ds.countries) {
    for (const auto& ring : c.rings) {
      n += ring.points.size();
    }
    for (const auto& region : c.regions) {
      for (const auto& ring : region.rings) {
        n += ring.points.size();
      }
    }
  }
  return n;
}

std::size_t count_rings(const gsg::borders::Dataset& ds) {
  std::size_t n = 0;
  for (const auto& c : ds.countries) {
    n += c.rings.size();
    for (const auto& region : c.regions) {
      n += region.rings.size();
    }
  }
  return n;
}

void build_level(const gsg::borders::Dataset& full, int level, int divisor,
                 const std::string& out_dir) {
  std::cout << "info: building LOD" << level << " keep_divisor=" << divisor
            << " -> " << out_dir << '\n';
  auto t0 = std::chrono::steady_clock::now();
  gsg::borders::Dataset lod = full;
  gsg::borders::simplify_dataset(lod, divisor);
  const auto packs =
      gsg::borders::write_dataset_packs(lod, out_dir);
  auto t1 = std::chrono::steady_clock::now();
  const double sec = std::chrono::duration<double>(t1 - t0).count();
  std::cout << "info: LOD" << level << " rings=" << count_rings(lod)
            << " points=" << count_points(lod) << " packs=" << packs
            << " seconds=" << sec << '\n';
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    std::cerr << "usage: " << argv[0]
              << " <data/borders> <out_data/borders>\n"
              << "  Reads full-resolution packs from <data/borders>, writes\n"
              << "  lod1/ and lod2/ under <out_data/borders> (often the same).\n";
    return 2;
  }
  const std::string data_dir = argv[1];
  const std::string out_root = argv[2];

  try {
    const std::string manifest = data_dir + "/manifest.gsgbm";
    std::cout << "info: loading " << manifest << '\n';
    auto t0 = std::chrono::steady_clock::now();
    const auto full = gsg::borders::load_manifest(manifest);
    auto t1 = std::chrono::steady_clock::now();
    std::cout << "info: full rings=" << count_rings(full)
              << " points=" << count_points(full) << " load_seconds="
              << std::chrono::duration<double>(t1 - t0).count() << '\n';

    build_level(full, 1, /*divisor=*/4, out_root + "/lod1");
    build_level(full, 2, /*divisor=*/16, out_root + "/lod2");
    return 0;
  } catch (const std::exception& ex) {
    std::cerr << "error: " << ex.what() << '\n';
    return 1;
  }
}
