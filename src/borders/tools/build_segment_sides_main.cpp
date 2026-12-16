#include "gsg/borders/lod.hpp"
#include "gsg/borders/segment_sides.hpp"
#include "gsg/borders/segments.hpp"

#include <chrono>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
  if (argc < 2) {
    std::cerr << "usage: " << argv[0] << " <data/borders>\n"
              << "  Writes segment_sides.gsbd for LOD 0, lod1/, lod2/.\n"
              << "  Does not modify segment geometry packs.\n";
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
        out += "segment_sides.gsbd";
      } else {
        out += "lod" + std::to_string(level) + "/segment_sides.gsbd";
      }
      std::cout << "info: loading LOD" << level << " segments + packs"
                << std::endl;
      const auto t0 = std::chrono::steady_clock::now();
      const auto segs = gsg::borders::BorderSegmentIndex::load_lod(data_dir, level);
      const auto ds = gsg::borders::load_lod(data_dir, level);
      const auto t1 = std::chrono::steady_clock::now();
      gsg::borders::write_segment_sides(segs, ds, level, out);
      const auto t2 = std::chrono::steady_clock::now();
      std::cout << "info: LOD" << level << " sides=" << segs.size()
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
