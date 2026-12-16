#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace gsg::borders {

struct Point {
  // WGS84 degrees (converted from stored int32 * 1e-7).
  double lon = 0.0;
  double lat = 0.0;
};

struct Ring {
  std::vector<Point> points;
};

struct Region {
  std::string id;
  std::string name;
  std::vector<Ring> rings;
};

struct Country {
  std::string iso;  // ISO-3166-1 alpha-3
  std::string name;
  std::vector<Ring> rings;      // ADM0 outer/inner rings
  std::vector<Region> regions;  // ADM1 where available
};

struct Dataset {
  std::string snapshot;
  std::int32_t coord_scale = 10'000'000;
  std::vector<Country> countries;
};

// Load all packs listed in a .gsgbm manifest.
// `manifest_path` may be absolute or relative; pack paths inside the manifest
// are resolved relative to the manifest file's directory.
// On failure throws std::runtime_error with a clear file/context message.
Dataset load_manifest(const std::string& manifest_path);

// Load a single .gsgb pack file.
Dataset load_pack(const std::string& pack_path);

const Country* find_country(const Dataset& dataset, const std::string& iso);

}  // namespace gsg::borders
