#include "gsg/borders/borders.hpp"

#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace gsg::borders {
namespace {

constexpr char kMagic[4] = {'G', 'S', 'G', 'B'};
constexpr std::uint16_t kVersion = 1;
constexpr std::uint16_t kFlagDeltaE7 = 1;

[[noreturn]] void fail(const std::string& context, const std::string& detail) {
  throw std::runtime_error("borders: " + context + ": " + detail);
}

class ByteReader {
 public:
  ByteReader(const std::uint8_t* data, std::size_t size, std::string context)
      : data_(data), size_(size), ctx_(std::move(context)) {}

  std::size_t tell() const { return pos_; }
  std::size_t size() const { return size_; }

  void read_exact(void* out, std::size_t n) {
    if (pos_ + n > size_) {
      fail(ctx_, "unexpected end of file at offset " + std::to_string(pos_) +
                     " (need " + std::to_string(n) + " bytes)");
    }
    std::memcpy(out, data_ + pos_, n);
    pos_ += n;
  }

  template <typename T>
  T read_le() {
    static_assert(sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4 ||
                  sizeof(T) == 8);
    alignas(T) std::uint8_t buf[sizeof(T)];
    read_exact(buf, sizeof(T));
    T value{};
    std::memcpy(&value, buf, sizeof(T));
    return value;
  }

  std::string read_iso3() {
    char iso[3];
    read_exact(iso, 3);
    return std::string(iso, 3);
  }

  std::uint32_t read_uvarint() {
    std::uint32_t result = 0;
    int shift = 0;
    for (int i = 0; i < 5; ++i) {
      std::uint8_t byte = 0;
      read_exact(&byte, 1);
      result |= static_cast<std::uint32_t>(byte & 0x7Fu) << shift;
      if ((byte & 0x80u) == 0) {
        return result;
      }
      shift += 7;
    }
    fail(ctx_, "uvarint overflow at offset " + std::to_string(pos_));
  }

  std::int32_t read_zigzag_varint() {
    const std::uint32_t n = read_uvarint();
    return static_cast<std::int32_t>((n >> 1) ^ (~(n & 1u) + 1u));
  }

  std::vector<std::uint8_t> read_bytes(std::size_t n) {
    if (pos_ + n > size_) {
      fail(ctx_, "unexpected end of file reading " + std::to_string(n) +
                     " byte blob at offset " + std::to_string(pos_));
    }
    std::vector<std::uint8_t> out(n);
    std::memcpy(out.data(), data_ + pos_, n);
    pos_ += n;
    return out;
  }

 private:
  const std::uint8_t* data_;
  std::size_t size_;
  std::size_t pos_ = 0;
  std::string ctx_;
};

std::vector<std::uint8_t> read_file_bytes(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    fail(path, "could not open file for reading");
  }
  in.seekg(0, std::ios::end);
  const auto end = in.tellg();
  if (end < 0) {
    fail(path, "could not determine file size");
  }
  const auto size = static_cast<std::size_t>(end);
  in.seekg(0, std::ios::beg);
  std::vector<std::uint8_t> bytes(size);
  if (size > 0) {
    in.read(reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(size));
    if (!in) {
      fail(path, "short read while loading file");
    }
  }
  return bytes;
}

std::string dirname_of(const std::string& path) {
  const auto pos = path.find_last_of("/\\");
  if (pos == std::string::npos) {
    return ".";
  }
  if (pos == 0) {
    return path.substr(0, 1);
  }
  return path.substr(0, pos);
}

std::string join_path(const std::string& dir, const std::string& rel) {
  if (rel.empty()) {
    return dir;
  }
  if (rel[0] == '/' || (rel.size() > 1 && rel[1] == ':')) {
    return rel;
  }
  if (dir.empty() || dir == ".") {
    return rel;
  }
  if (dir.back() == '/' || dir.back() == '\\') {
    return dir + rel;
  }
  return dir + "/" + rel;
}

std::string read_string_at(const std::vector<std::uint8_t>& table,
                           std::uint32_t offset, const std::string& ctx) {
  if (static_cast<std::size_t>(offset) + 2 > table.size()) {
    fail(ctx, "string offset " + std::to_string(offset) +
                  " out of range for string table");
  }
  std::uint16_t len = 0;
  std::memcpy(&len, table.data() + offset, sizeof(len));
  if (static_cast<std::size_t>(offset) + 2 + len > table.size()) {
    fail(ctx, "string at offset " + std::to_string(offset) +
                  " extends past string table");
  }
  return std::string(reinterpret_cast<const char*>(table.data() + offset + 2),
                     len);
}

Ring read_ring(ByteReader& r, double inv_scale, const std::string& ctx) {
  const auto count = r.read_le<std::uint32_t>();
  if (count < 2) {
    fail(ctx, "ring with fewer than 2 points");
  }
  Ring ring;
  ring.points.reserve(count);
  auto lon = r.read_le<std::int32_t>();
  auto lat = r.read_le<std::int32_t>();
  ring.points.push_back(Point{lon * inv_scale, lat * inv_scale});
  for (std::uint32_t i = 1; i < count; ++i) {
    lon += r.read_zigzag_varint();
    lat += r.read_zigzag_varint();
    ring.points.push_back(Point{lon * inv_scale, lat * inv_scale});
  }
  return ring;
}

Country* find_or_add_country(Dataset& dataset, const std::string& iso,
                             const std::string& name) {
  for (auto& c : dataset.countries) {
    if (c.iso == iso) {
      if (c.name.empty() && !name.empty()) {
        c.name = name;
      }
      return &c;
    }
  }
  dataset.countries.push_back(Country{});
  auto& c = dataset.countries.back();
  c.iso = iso;
  c.name = name;
  return &c;
}

void append_pack(Dataset& dataset, const std::string& pack_path) {
  const auto bytes = read_file_bytes(pack_path);
  ByteReader r(bytes.data(), bytes.size(), pack_path);

  char magic[4];
  r.read_exact(magic, 4);
  if (std::memcmp(magic, kMagic, 4) != 0) {
    fail(pack_path, "bad magic (expected GSGB)");
  }
  const auto version = r.read_le<std::uint16_t>();
  const auto flags = r.read_le<std::uint16_t>();
  if (version != kVersion) {
    fail(pack_path, "unsupported version " + std::to_string(version));
  }
  if ((flags & kFlagDeltaE7) == 0) {
    fail(pack_path, "missing DELTA_E7 flag");
  }

  const auto country_count = r.read_le<std::uint32_t>();
  const auto region_count = r.read_le<std::uint32_t>();
  (void)region_count;
  const auto string_bytes = r.read_le<std::uint32_t>();
  const auto string_table = r.read_bytes(string_bytes);
  const double inv_scale = 1.0 / static_cast<double>(dataset.coord_scale);

  for (std::uint32_t ci = 0; ci < country_count; ++ci) {
    const std::string iso = r.read_iso3();
    const auto name_off = r.read_le<std::uint32_t>();
    const std::string name = read_string_at(string_table, name_off, pack_path);
    Country* country = find_or_add_country(dataset, iso, name);

    const auto ring_count = r.read_le<std::uint32_t>();
    const auto adm1_count = r.read_le<std::uint32_t>();
    country->rings.reserve(country->rings.size() + ring_count);
    for (std::uint32_t ri = 0; ri < ring_count; ++ri) {
      country->rings.push_back(read_ring(r, inv_scale, pack_path));
    }
    country->regions.reserve(country->regions.size() + adm1_count);
    for (std::uint32_t ai = 0; ai < adm1_count; ++ai) {
      Region region;
      const auto id_off = r.read_le<std::uint32_t>();
      const auto name_off_r = r.read_le<std::uint32_t>();
      region.id = read_string_at(string_table, id_off, pack_path);
      region.name = read_string_at(string_table, name_off_r, pack_path);
      const auto region_rings = r.read_le<std::uint32_t>();
      region.rings.reserve(region_rings);
      for (std::uint32_t ri = 0; ri < region_rings; ++ri) {
        region.rings.push_back(read_ring(r, inv_scale, pack_path));
      }
      country->regions.push_back(std::move(region));
    }
  }

  if (r.tell() != r.size()) {
    fail(pack_path, "trailing bytes after pack payload at offset " +
                        std::to_string(r.tell()));
  }
}

}  // namespace

Dataset load_pack(const std::string& pack_path) {
  Dataset dataset;
  dataset.coord_scale = 10'000'000;
  append_pack(dataset, pack_path);
  return dataset;
}

Dataset load_manifest(const std::string& manifest_path) {
  std::ifstream in(manifest_path);
  if (!in) {
    fail(manifest_path, "could not open manifest for reading");
  }

  Dataset dataset;
  std::string line;
  if (!std::getline(in, line)) {
    fail(manifest_path, "empty manifest");
  }
  if (line != "GSGBMANIFEST 1") {
    fail(manifest_path, "unsupported manifest header: " + line);
  }

  const std::string base = dirname_of(manifest_path);
  std::vector<std::string> packs;
  std::vector<std::string> overrides;
  std::uint32_t expected_countries = 0;
  std::uint32_t expected_regions = 0;
  bool saw_countries = false;
  bool saw_regions = false;

  while (std::getline(in, line)) {
    if (line.empty()) {
      continue;
    }
    std::istringstream iss(line);
    std::string key;
    iss >> key;
    if (key == "snapshot") {
      iss >> dataset.snapshot;
    } else if (key == "coord_scale") {
      iss >> dataset.coord_scale;
      if (dataset.coord_scale <= 0) {
        fail(manifest_path, "invalid coord_scale");
      }
    } else if (key == "countries") {
      iss >> expected_countries;
      saw_countries = true;
    } else if (key == "regions") {
      iss >> expected_regions;
      saw_regions = true;
    } else if (key == "packs") {
      std::uint32_t n = 0;
      iss >> n;
      packs.reserve(n);
    } else if (key == "pack") {
      std::string rel;
      iss >> rel;
      if (rel.empty()) {
        fail(manifest_path, "pack entry missing path");
      }
      packs.push_back(join_path(base, rel));
    } else if (key == "override") {
      // An override pack replaces the ADM1 regions of every ISO it lists.
      // ADM0 rings are kept from the regular packs.
      std::string rel;
      iss >> rel;
      if (rel.empty()) {
        fail(manifest_path, "override entry missing path");
      }
      overrides.push_back(join_path(base, rel));
    } else {
      fail(manifest_path, "unknown manifest key: " + key);
    }
  }

  if (packs.empty()) {
    fail(manifest_path, "manifest lists no pack files");
  }

  for (const auto& pack : packs) {
    append_pack(dataset, pack);
  }
  for (const auto& path : overrides) {
    Dataset patch;
    patch.coord_scale = dataset.coord_scale;
    append_pack(patch, path);
    for (auto& pc : patch.countries) {
      Country* target = nullptr;
      for (auto& c : dataset.countries) {
        if (c.iso == pc.iso) {
          target = &c;
          break;
        }
      }
      if (target == nullptr) {
        fail(path, "override for " + pc.iso + ", which no pack defines");
      }
      if (!pc.rings.empty()) {
        fail(path, "override for " + pc.iso + " must not carry ADM0 rings");
      }
      target->regions = std::move(pc.regions);
    }
  }

  std::uint32_t region_total = 0;
  for (const auto& c : dataset.countries) {
    region_total += static_cast<std::uint32_t>(c.regions.size());
  }

  if (saw_countries && dataset.countries.size() != expected_countries) {
    fail(manifest_path, "country count mismatch: manifest says " +
                            std::to_string(expected_countries) + ", loaded " +
                            std::to_string(dataset.countries.size()));
  }
  if (saw_regions && region_total != expected_regions) {
    fail(manifest_path, "region count mismatch: manifest says " +
                            std::to_string(expected_regions) + ", loaded " +
                            std::to_string(region_total));
  }

  return dataset;
}

const Country* find_country(const Dataset& dataset, const std::string& iso) {
  for (const auto& c : dataset.countries) {
    if (c.iso == iso) {
      return &c;
    }
  }
  return nullptr;
}

}  // namespace gsg::borders
