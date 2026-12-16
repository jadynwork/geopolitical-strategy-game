#include "gsg/borders/region_segments.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg::borders {
namespace {

constexpr char kMagic[4] = {'G', 'S', 'B', 'R'};  // region segment index
constexpr std::uint16_t kVersion = 1;

[[noreturn]] void fail(const std::string& detail) {
  throw std::runtime_error("borders: " + detail);
}

void append_u16(std::vector<std::uint8_t>& out, std::uint16_t v) {
  out.push_back(static_cast<std::uint8_t>(v & 0xff));
  out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xff));
}
void append_u32(std::vector<std::uint8_t>& out, std::uint32_t v) {
  out.push_back(static_cast<std::uint8_t>(v & 0xff));
  out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xff));
  out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xff));
  out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xff));
}
void append_bytes(std::vector<std::uint8_t>& out, const void* p, std::size_t n) {
  const auto* b = static_cast<const std::uint8_t*>(p);
  out.insert(out.end(), b, b + n);
}

class ByteReader {
 public:
  ByteReader(const std::uint8_t* data, std::size_t size, std::string ctx)
      : data_(data), size_(size), ctx_(std::move(ctx)) {}
  std::size_t tell() const { return pos_; }
  std::size_t size() const { return size_; }
  void read_exact(void* out, std::size_t n) {
    if (pos_ + n > size_) {
      fail(ctx_ + ": unexpected EOF");
    }
    std::memcpy(out, data_ + pos_, n);
    pos_ += n;
  }
  template <typename T>
  T read_le() {
    alignas(T) std::uint8_t buf[sizeof(T)];
    read_exact(buf, sizeof(T));
    T v{};
    std::memcpy(&v, buf, sizeof(T));
    return v;
  }
  std::string read_string_u16() {
    const auto n = read_le<std::uint16_t>();
    std::string s(n, '\0');
    if (n) {
      read_exact(s.data(), n);
    }
    return s;
  }

 private:
  const std::uint8_t* data_;
  std::size_t size_;
  std::size_t pos_ = 0;
  std::string ctx_;
};

std::vector<std::uint8_t> read_file(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    fail(path + ": could not open for reading");
  }
  in.seekg(0, std::ios::end);
  const auto n = static_cast<std::size_t>(in.tellg());
  in.seekg(0, std::ios::beg);
  std::vector<std::uint8_t> bytes(n);
  if (n) {
    in.read(reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(n));
    if (!in) {
      fail(path + ": short read");
    }
  }
  return bytes;
}

void write_file(const std::string& path, const std::vector<std::uint8_t>& bytes) {
  std::ofstream out(path, std::ios::binary);
  if (!out) {
    fail(path + ": could not open for writing");
  }
  out.write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
  if (!out) {
    fail(path + ": short write");
  }
}

std::string index_path_for_lod(const std::string& data_dir, int level) {
  std::string base = data_dir;
  if (!base.empty() && base.back() != '/' && base.back() != '\\') {
    base.push_back('/');
  }
  if (level == 0) {
    return base + "region_segments.gsbri";
  }
  if (level == 1 || level == 2) {
    return base + "lod" + std::to_string(level) + "/region_segments.gsbri";
  }
  fail("region segment index LOD level must be 0, 1, or 2");
}

using KeyPair = std::pair<std::string, std::string>;  // iso, region_id

struct KeyPairHash {
  std::size_t operator()(const KeyPair& k) const {
    return std::hash<std::string>{}(k.first) ^
           (std::hash<std::string>{}(k.second) << 1);
  }
};

}  // namespace

const std::vector<std::uint32_t>& RegionSegmentIndex::segments_for(
    const std::string& iso, const std::string& region_id) const {
  auto it = std::lower_bound(
      keys_.begin(), keys_.end(), Key{iso, region_id},
      [](const Key& a, const Key& b) {
        if (a.iso != b.iso) {
          return a.iso < b.iso;
        }
        return a.region_id < b.region_id;
      });
  if (it == keys_.end() || it->iso != iso || it->region_id != region_id) {
    return empty_;
  }
  return lists_[static_cast<std::size_t>(it - keys_.begin())];
}

void write_region_segments(const BorderSegmentIndex& segments,
                           const Dataset& dataset, int level,
                           const std::string& out_path) {
  if (level < 0 || level > 2) {
    fail("write_region_segments level must be 0, 1, or 2");
  }
  if (segments.level() != level) {
    fail("write_region_segments level mismatch with segments");
  }

  std::unordered_map<std::string, std::string> region_to_iso;
  region_to_iso.reserve(4096);
  for (const Country& c : dataset.countries) {
    for (const Region& r : c.regions) {
      region_to_iso.emplace(r.id, c.iso);
    }
  }

  std::unordered_map<KeyPair, std::vector<std::uint32_t>, KeyPairHash> map;
  map.reserve(4096);

  auto add = [&](const std::string& region_id, std::uint32_t seg_i) {
    if (region_id.empty()) {
      fail("RegionInternal missing region id");
    }
    const auto it = region_to_iso.find(region_id);
    if (it == region_to_iso.end()) {
      fail("unknown region id " + region_id);
    }
    map[KeyPair{it->second, region_id}].push_back(seg_i);
  };

  for (std::size_t i = 0; i < segments.size(); ++i) {
    const BorderSegment& seg = segments.at(i);
    if (seg.kind != SegmentKind::RegionInternal) {
      continue;
    }
    const auto idx = static_cast<std::uint32_t>(i);
    add(seg.a_region_id, idx);
    if (!seg.b_region_id.empty() && seg.b_region_id != seg.a_region_id) {
      add(seg.b_region_id, idx);
    }
  }

  std::vector<KeyPair> keys;
  keys.reserve(map.size());
  for (const auto& kv : map) {
    keys.push_back(kv.first);
  }
  std::sort(keys.begin(), keys.end(), [](const KeyPair& a, const KeyPair& b) {
    if (a.first != b.first) {
      return a.first < b.first;
    }
    return a.second < b.second;
  });

  // Region id string table.
  std::vector<std::string> region_ids_unique;
  std::unordered_map<std::string, std::uint32_t> region_index;
  auto region_of = [&](const std::string& id) -> std::uint32_t {
    auto it = region_index.find(id);
    if (it != region_index.end()) {
      return it->second;
    }
    auto idx = static_cast<std::uint32_t>(region_ids_unique.size());
    region_index.emplace(id, idx);
    region_ids_unique.push_back(id);
    return idx;
  };
  for (const auto& k : keys) {
    (void)region_of(k.second);
  }

  std::vector<std::uint8_t> strings;
  std::vector<std::uint32_t> region_offs(region_ids_unique.size());
  for (std::size_t i = 0; i < region_ids_unique.size(); ++i) {
    region_offs[i] = static_cast<std::uint32_t>(strings.size());
    if (region_ids_unique[i].size() > 65535) {
      fail("region id too long");
    }
    append_u16(strings, static_cast<std::uint16_t>(region_ids_unique[i].size()));
    strings.insert(strings.end(), region_ids_unique[i].begin(),
                   region_ids_unique[i].end());
  }

  // ISO table (sorted unique from keys).
  std::vector<std::string> isos;
  for (const auto& k : keys) {
    if (isos.empty() || isos.back() != k.first) {
      isos.push_back(k.first);
    }
  }
  std::unordered_map<std::string, std::uint32_t> iso_index;
  for (std::size_t i = 0; i < isos.size(); ++i) {
    iso_index.emplace(isos[i], static_cast<std::uint32_t>(i));
  }

  std::vector<std::uint8_t> out;
  out.reserve(64 + keys.size() * 16 + strings.size());
  append_bytes(out, kMagic, 4);
  append_u16(out, kVersion);
  append_u16(out, 0);
  append_u32(out, static_cast<std::uint32_t>(level));
  {
    if (segments.snapshot().size() > 65535) {
      fail("snapshot too long");
    }
    append_u16(out, static_cast<std::uint16_t>(segments.snapshot().size()));
    out.insert(out.end(), segments.snapshot().begin(), segments.snapshot().end());
  }

  append_u32(out, static_cast<std::uint32_t>(isos.size()));
  for (const std::string& iso : isos) {
    if (iso.size() != 3) {
      fail("bad iso");
    }
    append_bytes(out, iso.data(), 3);
    out.push_back(0);
  }

  append_u32(out, static_cast<std::uint32_t>(region_ids_unique.size()));
  append_u32(out, static_cast<std::uint32_t>(strings.size()));
  out.insert(out.end(), strings.begin(), strings.end());
  for (std::uint32_t off : region_offs) {
    append_u32(out, off);
  }

  append_u32(out, static_cast<std::uint32_t>(keys.size()));
  for (const auto& k : keys) {
    append_u32(out, iso_index.at(k.first));
    append_u32(out, region_index.at(k.second));
    auto& list = map.at(k);
    std::sort(list.begin(), list.end());
    list.erase(std::unique(list.begin(), list.end()), list.end());
    append_u32(out, static_cast<std::uint32_t>(list.size()));
    for (std::uint32_t idx : list) {
      append_u32(out, idx);
    }
  }
  write_file(out_path, out);
}

RegionSegmentIndex RegionSegmentIndex::load(const std::string& path) {
  const auto bytes = read_file(path);
  ByteReader r(bytes.data(), bytes.size(), path);

  char magic[4];
  r.read_exact(magic, 4);
  if (std::memcmp(magic, kMagic, 4) != 0) {
    fail(path + ": bad magic (expected GSBR)");
  }
  const auto version = r.read_le<std::uint16_t>();
  (void)r.read_le<std::uint16_t>();
  if (version != kVersion) {
    fail(path + ": unsupported region segment index version");
  }

  RegionSegmentIndex idx;
  idx.level_ = static_cast<int>(r.read_le<std::uint32_t>());
  idx.snapshot_ = r.read_string_u16();

  const auto iso_count = r.read_le<std::uint32_t>();
  std::vector<std::string> isos;
  isos.reserve(iso_count);
  for (std::uint32_t i = 0; i < iso_count; ++i) {
    char iso[3];
    r.read_exact(iso, 3);
    std::uint8_t pad = 0;
    r.read_exact(&pad, 1);
    isos.emplace_back(iso, 3);
  }

  const auto region_count = r.read_le<std::uint32_t>();
  const auto string_bytes = r.read_le<std::uint32_t>();
  std::vector<std::uint8_t> strings(string_bytes);
  if (string_bytes) {
    r.read_exact(strings.data(), string_bytes);
  }
  std::vector<std::string> region_ids;
  region_ids.reserve(region_count);
  for (std::uint32_t i = 0; i < region_count; ++i) {
    const auto off = r.read_le<std::uint32_t>();
    if (static_cast<std::size_t>(off) + 2 > strings.size()) {
      fail(path + ": bad region string offset");
    }
    std::uint16_t n = 0;
    std::memcpy(&n, strings.data() + off, 2);
    if (static_cast<std::size_t>(off) + 2 + n > strings.size()) {
      fail(path + ": region string past table");
    }
    region_ids.emplace_back(
        reinterpret_cast<const char*>(strings.data() + off + 2), n);
  }

  const auto n = r.read_le<std::uint32_t>();
  idx.keys_.resize(n);
  idx.lists_.resize(n);
  for (std::uint32_t i = 0; i < n; ++i) {
    const auto iso_i = r.read_le<std::uint32_t>();
    const auto reg_i = r.read_le<std::uint32_t>();
    if (iso_i >= isos.size() || reg_i >= region_ids.size()) {
      fail(path + ": bad key index");
    }
    idx.keys_[i].iso = isos[iso_i];
    idx.keys_[i].region_id = region_ids[reg_i];
    const auto count = r.read_le<std::uint32_t>();
    idx.lists_[i].resize(count);
    for (std::uint32_t j = 0; j < count; ++j) {
      idx.lists_[i][j] = r.read_le<std::uint32_t>();
    }
  }
  if (r.tell() != r.size()) {
    fail(path + ": trailing bytes");
  }
  for (std::size_t i = 1; i < idx.keys_.size(); ++i) {
    const auto& a = idx.keys_[i - 1];
    const auto& b = idx.keys_[i];
    if (b.iso < a.iso || (b.iso == a.iso && b.region_id <= a.region_id)) {
      fail(path + ": region keys not strictly sorted");
    }
  }
  return idx;
}

RegionSegmentIndex RegionSegmentIndex::load_lod(const std::string& data_dir,
                                                int level) {
  return load(index_path_for_lod(data_dir, level));
}

}  // namespace gsg::borders
