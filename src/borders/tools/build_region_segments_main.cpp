#include "gsg/borders/lod.hpp"
#include "gsg/borders/region_segments.hpp"
#include "gsg/borders/segments.hpp"

#include <chrono>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
  if (argc < 2) {
    std::cerr << "usage: " << argv[0] << " <data/borders>\n"
              << "  Writes region_segments.gsbri for LOD 0, lod1/, lod2/.\n"
              << "  Does not modify packs, geometry, sides, or country index.\n";
    return 2;
  }
  const std::string data_dir = argv[1];
  try {
    for (int level = 0; level <= 2; ++level) {
      std::string out = data_dir;
      if (!out.empty() && out.back() != '/') {
        out.push_back('/');
      }
      if (level == 0) {
        out += "region_segments.gsbri";
      } else {
        out += "lod" + std::to_string(level) + "/region_segments.gsbri";
      }
      std::cout << "info: loading LOD" << level << " segments + packs"
                << std::endl;
      const auto t0 = std::chrono::steady_clock::now();
      const auto segs =
          gsg::borders::BorderSegmentIndex::load_lod(data_dir, level);
      const auto ds = gsg::borders::load_lod(data_dir, level);
      const auto t1 = std::chrono::steady_clock::now();
      gsg::borders::write_region_segments(segs, ds, level, out);
      const auto t2 = std::chrono::steady_clock::now();
      const auto idx = gsg::borders::RegionSegmentIndex::load(out);
      std::cout << "info: LOD" << level
                << " regions=" << idx.region_count()
                << " load_s=" << std::chrono::duration<double>(t1 - t0).count()
                << " build_s=" << std::chrono::duration<double>(t2 - t1).count()
                << " -> " << out << std::endl;
    }
    return 0;
  } catch (const std::exception& ex) {
    std::cerr << "error: " << ex.what() << '\n';
    return 1;
  }
}
