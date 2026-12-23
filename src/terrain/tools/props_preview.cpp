// Scatter map props (buildings, trees) for one place and write the imagery
// with each prop's footprint painted on it, for review:
//   gsg_terrain_props_preview <data/terrain> <lat> <lon> <out.ppm>
#include "gsg/terrain/dds.hpp"
#include "gsg/terrain/features.hpp"
#include "gsg/terrain/props.hpp"
#include "gsg/terrain/synth.hpp"

#include <chrono>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

int main(int argc, char** argv) {
  if (argc < 5) {
    std::fprintf(stderr, "usage: %s <data/terrain> <lat> <lon> <out.ppm>\n", argv[0]);
    return 2;
  }
  const std::string root = argv[1];
  const double lat = std::stod(argv[2]);
  const double lon = std::stod(argv[3]);
  gsg::terrain::TerrainSet terrain;
  std::string err;
  if (!terrain.load(root, err)) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 1;
  }
  gsg::terrain::Theater th;
  bool found = false;
  for (const auto& t : terrain.theaters()) {
    if (t.contains(lat, lon)) {
      th = t;
      found = true;
    }
  }
  gsg::terrain::FeatureSet features;
  (void)features.load(root + "/world/features.bin", err);
  if (!found) {
    th = gsg::terrain::synthesize_theater(terrain, &features, gsg::terrain::theater_cell(lat, lon));
  }
  const int w = th.color.width;
  const int h = th.color.height;
  std::vector<std::uint8_t> rgb(static_cast<std::size_t>(w) * h * 3);
  if (th.color.format == gsg::terrain::TexFormat::Bc1) {
    (void)gsg::terrain::decode_bc1_region(th.color, 0, 0, 0, w, h, rgb);
  } else {
    const auto* d = th.color.level_data(0);
    for (std::size_t i = 0; i < static_cast<std::size_t>(w) * h; ++i) {
      for (int k = 0; k < 3; ++k) rgb[i * 3 + k] = d[i * 4 + k];
    }
  }
  const auto t0 = std::chrono::steady_clock::now();
  const auto props = gsg::terrain::scatter_props(th, &features, 1u);
  const double ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  std::size_t nb = 0;
  for (const auto& p : props) nb += p.kind == gsg::terrain::PropKind::Building ? 1 : 0;
  std::printf("%s: %zu buildings, %zu trees in %.0f ms (%dx%d)\n", th.id.c_str(), nb,
              props.size() - nb, ms, w, h);
  // Where the trees are, 8 x 8 over the plate (north up).
  int grid[8][8] = {};
  for (const auto& p : props) {
    if (p.kind != gsg::terrain::PropKind::Tree) continue;
    const int gx = std::clamp(static_cast<int>((p.lon - th.west) / (th.east - th.west) * 8), 0, 7);
    const int gy = std::clamp(static_cast<int>((th.north - p.lat) / (th.north - th.south) * 8), 0, 7);
    ++grid[gy][gx];
  }
  for (auto& row : grid) {
    for (int v : row) std::printf("%6d", v);
    std::printf("\n");
  }
  const double mpp_x = (th.east - th.west) * 111320.0 * std::cos(lat * 3.14159265 / 180.0) / w;
  const double mpp_y = (th.north - th.south) * 111320.0 / h;
  for (const auto& p : props) {
    const double cx = (p.lon - th.west) / (th.east - th.west) * w;
    const double cy = (th.north - p.lat) / (th.north - th.south) * h;
    const double c = std::cos(p.yaw), s = std::sin(p.yaw);
    const int r = static_cast<int>(std::max(p.width_m, p.depth_m) / mpp_y) + 1;
    for (int y = static_cast<int>(cy) - r; y <= static_cast<int>(cy) + r; ++y) {
      for (int x = static_cast<int>(cx) - r; x <= static_cast<int>(cx) + r; ++x) {
        if (x < 0 || y < 0 || x >= w || y >= h) continue;
        const double ex = (x + 0.5 - cx) * mpp_x;
        const double ny = -(y + 0.5 - cy) * mpp_y;
        const double a = c * ex + s * ny;
        const double b = -s * ex + c * ny;
        bool in;
        if (p.kind == gsg::terrain::PropKind::Building) {
          in = std::abs(a) <= p.width_m * 0.5 && std::abs(b) <= p.depth_m * 0.5;
        } else {
          in = a * a + b * b <= p.width_m * p.width_m * 0.25;
        }
        if (!in) continue;
        auto* d = &rgb[(static_cast<std::size_t>(y) * w + x) * 3];
        if (p.kind == gsg::terrain::PropKind::Building) {
          d[0] = 255; d[1] = 40; d[2] = 200;
        } else {
          d[0] = 30; d[1] = 255; d[2] = 60;
        }
      }
    }
  }
  std::ofstream o(argv[4], std::ios::binary);
  o << "P6\n" << w << " " << h << "\n255\n";
  o.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
  return 0;
}
