#include "gsg/borders/country_segments.hpp"
#include "gsg/borders/segments.hpp"

#include <chrono>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
  if (argc < 2) {
    std::cerr << "usage: " << argv[0] << " <data/borders>\n"
              << "  Writes country_segments.gsbci for LOD 0, lod1/, lod2/.\n"
              << "  Does not modify segment geometry or segment-sides files.\n";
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
        out += "country_segments.gsbci";
      } else {
        out += "lod" + std::to_string(level) + "/country_segments.gsbci";
      }
      std::cout << "info: loading LOD" << level << " segments" << std::endl;
      const auto t0 = std::chrono::steady_clock::now();
      const auto segs =
          gsg::borders::BorderSegmentIndex::load_lod(data_dir, level);
      const auto t1 = std::chrono::steady_clock::now();
      gsg::borders::write_country_segments(segs, level, out);
      const auto t2 = std::chrono::steady_clock::now();
      const auto idx =
          gsg::borders::CountrySegmentIndex::load(out);
      std::cout << "info: LOD" << level << " countries=" << idx.country_count()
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
