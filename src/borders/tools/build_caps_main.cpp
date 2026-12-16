#include "gsg/borders/caps.hpp"
#include "gsg/borders/lod.hpp"

#include <chrono>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
  if (argc < 2) {
    std::cerr << "usage: " << argv[0] << " <data/borders>\n"
              << "  Writes ring_caps.gsbc for LOD 0, lod1/, and lod2/.\n";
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
        out += "ring_caps.gsbc";
      } else {
        out += "lod" + std::to_string(level) + "/ring_caps.gsbc";
      }

      std::cout << "info: loading LOD" << level << '\n';
      const auto t0 = std::chrono::steady_clock::now();
      const auto ds = gsg::borders::load_lod(data_dir, level);
      const auto t1 = std::chrono::steady_clock::now();
      gsg::borders::write_ring_caps(ds, level, out);
      const auto t2 = std::chrono::steady_clock::now();
      const auto caps = gsg::borders::RingCapIndex::load(out);
      std::cout << "info: LOD" << level << " rings=" << caps.size()
                << " load_s="
                << std::chrono::duration<double>(t1 - t0).count()
                << " write_s="
                << std::chrono::duration<double>(t2 - t1).count()
                << " -> " << out << '\n';
    }
    return 0;
  } catch (const std::exception& ex) {
    std::cerr << "error: " << ex.what() << '\n';
    return 1;
  }
}
