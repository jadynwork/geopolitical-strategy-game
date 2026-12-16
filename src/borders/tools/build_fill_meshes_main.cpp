#include "gsg/borders/fill_mesh.hpp"
#include "gsg/borders/lod.hpp"

#include <chrono>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
  if (argc < 2) {
    std::cerr << "usage: " << argv[0] << " <data/borders>\n"
              << "  Writes fill_meshes.gsbfm (+ fill_packs/) for LOD 0, lod1/, lod2/.\n"
              << "  Does not modify packs, segments, sides, or indexes.\n";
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
        out += "fill_meshes.gsbfm";
      } else {
        out += "lod" + std::to_string(level) + "/fill_meshes.gsbfm";
      }
      std::cout << "info: loading LOD" << level << std::endl;
      const auto t0 = std::chrono::steady_clock::now();
      const auto ds = gsg::borders::load_lod(data_dir, level);
      const auto t1 = std::chrono::steady_clock::now();
      gsg::borders::write_fill_meshes(ds, level, out);
      const auto t2 = std::chrono::steady_clock::now();
      const auto idx = gsg::borders::FillMeshIndex::load(out);
      std::cout << "info: LOD" << level
                << " adm0_meshes=" << idx.country_mesh_count()
                << " adm1_meshes=" << idx.region_mesh_count()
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
