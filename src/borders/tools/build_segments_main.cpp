#include "gsg/borders/lod.hpp"
#include "gsg/borders/segments.hpp"

#include <chrono>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
  if (argc < 2) {
    std::cerr << "usage: " << argv[0] << " <data/borders>\n"
              << "  Writes border_segments.gsbsm (+ segment_packs/) for "
                 "LOD 0, lod1/, lod2/.\n";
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
        out += "border_segments.gsbsm";
      } else {
        out += "lod" + std::to_string(level) + "/border_segments.gsbsm";
      }
      std::cout << "info: loading LOD" << level << std::endl;
      const auto t0 = std::chrono::steady_clock::now();
      const auto ds = gsg::borders::load_lod(data_dir, level);
      const auto t1 = std::chrono::steady_clock::now();
      const auto stats = gsg::borders::write_border_segments(ds, level, out);
      const auto t2 = std::chrono::steady_clock::now();
      std::cout << "info: LOD" << level
                << " adm0_raw=" << stats.adm0_raw_edges
                << " adm0_unique=" << stats.adm0_unique_edges
                << " adm1_raw=" << stats.adm1_raw_edges
                << " adm1_unique=" << stats.adm1_unique_edges
                << " country_segs=" << stats.country_segments
                << " region_segs=" << stats.region_segments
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
