#include "gsg/terrain/features.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>

namespace gsg::terrain {
namespace {

struct Reader {
  const std::uint8_t* p;
  const std::uint8_t* end;
  bool ok = true;

  template <typename T>
  T get() {
    T v{};
    if (end - p < static_cast<std::ptrdiff_t>(sizeof(T))) {
      ok = false;
      return v;
    }
    std::memcpy(&v, p, sizeof(T));
    p += sizeof(T);
    return v;
  }
  std::uint64_t varint() {
    std::uint64_t v = 0;
    int shift = 0;
    while (p < end && shift < 64) {
      const std::uint8_t b = *p++;
      v |= static_cast<std::uint64_t>(b & 0x7F) << shift;
      if ((b & 0x80) == 0) {
        return v;
      }
      shift += 7;
    }
    ok = false;
    return 0;
  }
  std::int64_t zigzag() {
    const std::uint64_t v = varint();
    return static_cast<std::int64_t>(v >> 1) ^ -static_cast<std::int64_t>(v & 1);
  }
};

void bounds(Feature& f) {
  f.west = *std::min_element(f.lon.begin(), f.lon.end());
  f.east = *std::max_element(f.lon.begin(), f.lon.end());
  f.south = *std::min_element(f.lat.begin(), f.lat.end());
  f.north = *std::max_element(f.lat.begin(), f.lat.end());
}

int bucket_x(double lon) {
  return std::clamp(static_cast<int>(std::floor(lon + 180.0)), 0, 359);
}
int bucket_y(double lat) {
  return std::clamp(static_cast<int>(std::floor(lat + 90.0)), 0, 179);
}

}  // namespace

bool FeatureSet::load(const std::string& path, std::string& error) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    error = "cannot open " + path;
    return false;
  }
  const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)),
                                        std::istreambuf_iterator<char>());
  Reader r{bytes.data(), bytes.data() + bytes.size()};
  if (bytes.size() < 12 || std::memcmp(bytes.data(), "GSGF", 4) != 0) {
    error = path + ": not a features file";
    return false;
  }
  r.p += 4;
  const auto version = r.get<std::uint32_t>();
  const auto count = r.get<std::uint32_t>();
  if (version != 1) {
    error = path + ": unsupported version";
    return false;
  }
  features_.clear();
  for (std::uint32_t i = 0; i < count && r.ok; ++i) {
    Feature f;
    f.kind = static_cast<FeatureKind>(r.get<std::uint8_t>());
    f.klass = r.get<std::uint8_t>();
    const auto name_len = r.get<std::uint16_t>();
    if (r.end - r.p < name_len) {
      r.ok = false;
      break;
    }
    f.name.assign(reinterpret_cast<const char*>(r.p), name_len);
    r.p += name_len;
    const auto n = r.get<std::uint32_t>();
    std::int64_t x = r.get<std::int32_t>();
    std::int64_t y = r.get<std::int32_t>();
    f.lon.reserve(n);
    f.lat.reserve(n);
    f.lon.push_back(x * 1e-5);
    f.lat.push_back(y * 1e-5);
    for (std::uint32_t k = 1; k < n && r.ok; ++k) {
      x += r.zigzag();
      y += r.zigzag();
      f.lon.push_back(x * 1e-5);
      f.lat.push_back(y * 1e-5);
    }
    // Split long lines into short runs so each bounding box stays tight.
    const bool line = f.kind == FeatureKind::River || f.kind == FeatureKind::Road ||
                      f.kind == FeatureKind::Railway;
    if (line && f.lon.size() > 48) {
      for (std::size_t s = 0; s + 1 < f.lon.size(); s += 47) {
        Feature part;
        part.kind = f.kind;
        part.klass = f.klass;
        part.name = f.name;
        const std::size_t e = std::min(f.lon.size(), s + 48);
        part.lon.assign(f.lon.begin() + static_cast<std::ptrdiff_t>(s),
                        f.lon.begin() + static_cast<std::ptrdiff_t>(e));
        part.lat.assign(f.lat.begin() + static_cast<std::ptrdiff_t>(s),
                        f.lat.begin() + static_cast<std::ptrdiff_t>(e));
        add(std::move(part));
      }
    } else {
      add(std::move(f));
    }
  }
  if (!r.ok) {
    error = path + ": truncated";
    features_.clear();
    return false;
  }
  index();
  return true;
}

void FeatureSet::add(Feature f) {
  if (f.lon.empty() || f.lon.size() != f.lat.size()) {
    return;
  }
  bounds(f);
  features_.push_back(std::move(f));
}

void FeatureSet::index() {
  buckets_.assign(360 * 180, {});
  for (std::uint32_t i = 0; i < features_.size(); ++i) {
    const Feature& f = features_[i];
    for (int y = bucket_y(f.south); y <= bucket_y(f.north); ++y) {
      for (int x = bucket_x(f.west); x <= bucket_x(f.east); ++x) {
        buckets_[static_cast<std::size_t>(y) * 360 + x].push_back(i);
      }
    }
  }
}

void FeatureSet::query(double west, double south, double east, double north,
                       std::vector<std::uint32_t>& out) const {
  out.clear();
  if (buckets_.empty()) {
    return;
  }
  for (int y = bucket_y(south); y <= bucket_y(north); ++y) {
    for (int x = bucket_x(west); x <= bucket_x(east); ++x) {
      for (std::uint32_t i : buckets_[static_cast<std::size_t>(y) * 360 + x]) {
        const Feature& f = features_[i];
        if (f.east >= west && f.west <= east && f.north >= south && f.south <= north) {
          out.push_back(i);
        }
      }
    }
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
}

}  // namespace gsg::terrain
