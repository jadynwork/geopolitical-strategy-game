// Synthesize the theater pack for one place and write it as PPM images.
#include "gsg/terrain/synth.hpp"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <string>

int main(int argc, char** argv) {
  if (argc < 5) {
    std::fprintf(stderr, "usage: %s <data/terrain> <lat> <lon> <out-prefix>\n", argv[0]);
    return 2;
  }
  const std::string root = argv[1];
  gsg::terrain::TerrainSet terrain;
  std::string err;
  if (!terrain.load(root, err)) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 1;
  }
  gsg::terrain::FeatureSet features;
  if (!features.load(root + "/world/features.bin", err)) {
    std::fprintf(stderr, "features: %s\n", err.c_str());
  }
  const auto cell = gsg::terrain::theater_cell(std::stod(argv[2]), std::stod(argv[3]));
  const auto t0 = std::chrono::steady_clock::now();
  const auto th = gsg::terrain::synthesize_theater(terrain, &features, cell);
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  std::printf("%s (%s) in %.0f ms, land %.2f\n", th.id.c_str(), th.name.c_str(), ms,
              gsg::terrain::cell_land_fraction(terrain, cell));
  for (const auto& s : th.sectors) {
    std::printf("  %s %s\n", s.name.c_str(), s.subtitle.c_str());
  }
  const std::string prefix = argv[4];
  {
    std::ofstream o(prefix + "_color.ppm", std::ios::binary);
    o << "P6\n" << th.color.width << " " << th.color.height << "\n255\n";
    const auto* d = th.color.level_data(0);
    for (int i = 0; i < th.color.width * th.color.height; ++i) {
      o.write(reinterpret_cast<const char*>(d + i * 4), 3);
    }
  }
  {
    std::ofstream o(prefix + "_height.pgm", std::ios::binary);
    o << "P5\n" << th.height.width << " " << th.height.height << "\n65535\n";
    const auto* d = th.height.level_data(0);
    for (int i = 0; i < th.height.width * th.height.height; ++i) {
      const char be[2] = {static_cast<char>(d[i * 2 + 1]), static_cast<char>(d[i * 2])};
      o.write(be, 2);
    }
  }
  return 0;
}
