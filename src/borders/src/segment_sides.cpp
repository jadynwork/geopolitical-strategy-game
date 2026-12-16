#include "gsg/borders/segment_sides.hpp"

#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace gsg::borders {
namespace {

constexpr char kMagic[4] = {'G', 'S', 'B', 'D'};  // border segment siDes
constexpr std::uint16_t kVersion = 1;
constexpr std::uint32_t kNone = 0xffffffffu;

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

std::string sides_path_for_lod(const std::string& data_dir, int level) {
  std::string base = data_dir;
  if (!base.empty() && base.back() != '/' && base.back() != '\\') {
    base.push_back('/');
  }
  if (level == 0) {
    return base + "segment_sides.gsbd";
  }
  if (level == 1 || level == 2) {
    return base + "lod" + std::to_string(level) + "/segment_sides.gsbd";
  }
  fail("segment sides LOD level must be 0, 1, or 2");
}

std::string read_str_at(const std::vector<std::uint8_t>& strings,
                        std::uint32_t off, const std::string& path) {
  if (static_cast<std::size_t>(off) + 2 > strings.size()) {
    fail(path + ": bad string offset");
  }
  std::uint16_t n = 0;
  std::memcpy(&n, strings.data() + off, 2);
  if (static_cast<std::size_t>(off) + 2 + n > strings.size()) {
    fail(path + ": string past table");
  }
  return std::string(reinterpret_cast<const char*>(strings.data() + off + 2),
                     n);
}

struct SideIds {
  bool left_ocean = false;
  bool right_ocean = false;
  std::uint32_t left_iso = kNone;
  std::uint32_t right_iso = kNone;
  std::uint32_t left_region = kNone;
  std::uint32_t right_region = kNone;
};

}  // namespace

void write_segment_sides(const BorderSegmentIndex& segments,
                         const Dataset& dataset, int level,
                         const std::string& out_path) {
  if (level < 0 || level > 2) {
    fail("write_segment_sides level must be 0, 1, or 2");
  }
  if (segments.level() != level) {
    fail("write_segment_sides level mismatch with segments");
  }

  std::unordered_map<std::string, std::string> region_to_iso;
  region_to_iso.reserve(4096);
  for (const Country& c : dataset.countries) {
    for (const Region& r : c.regions) {
      region_to_iso.emplace(r.id, c.iso);
    }
  }

  std::vector<std::string> isos;
  std::unordered_map<std::string, std::uint32_t> iso_index;
  auto iso_of = [&](const std::string& iso) -> std::uint32_t {
    if (iso.empty()) {
      return kNone;
    }
    auto it = iso_index.find(iso);
    if (it != iso_index.end()) {
      return it->second;
    }
    auto idx = static_cast<std::uint32_t>(isos.size());
    iso_index.emplace(iso, idx);
    isos.push_back(iso);
    return idx;
  };

  std::vector<std::string> region_ids;
  std::unordered_map<std::string, std::uint32_t> region_index;
  auto region_of = [&](const std::string& id) -> std::uint32_t {
    if (id.empty()) {
      return kNone;
    }
    auto it = region_index.find(id);
    if (it != region_index.end()) {
      return it->second;
    }
    auto idx = static_cast<std::uint32_t>(region_ids.size());
    region_index.emplace(id, idx);
    region_ids.push_back(id);
    return idx;
  };

  std::vector<SideIds> rows;
  rows.reserve(segments.size());
  for (const BorderSegment& seg : segments.segments()) {
    SideIds row;
    if (seg.kind == SegmentKind::CountryLand) {
      // Shared land border: two countries, regions unknown at this layer.
      row.left_iso = iso_of(seg.a_iso);
      row.right_iso = iso_of(seg.b_iso);
      if (row.left_iso == kNone || row.right_iso == kNone) {
        fail("CountryLand missing ISO sides");
      }
    } else if (seg.kind == SegmentKind::CountryCoast) {
      row.left_iso = iso_of(seg.a_iso);
      row.right_ocean = true;
      if (row.left_iso == kNone) {
        fail("CountryCoast missing land ISO");
      }
    } else if (seg.kind == SegmentKind::RegionInternal) {
      row.left_region = region_of(seg.a_region_id);
      if (row.left_region == kNone) {
        fail("RegionInternal missing left region");
      }
      const auto left_iso_it = region_to_iso.find(seg.a_region_id);
      if (left_iso_it == region_to_iso.end()) {
        fail("unknown region id " + seg.a_region_id);
      }
      row.left_iso = iso_of(left_iso_it->second);

      if (seg.b_region_id.empty()) {
        row.right_ocean = true;
      } else {
        row.right_region = region_of(seg.b_region_id);
        const auto right_iso_it = region_to_iso.find(seg.b_region_id);
        if (right_iso_it == region_to_iso.end()) {
          fail("unknown region id " + seg.b_region_id);
        }
        row.right_iso = iso_of(right_iso_it->second);
      }
    } else {
      fail("unknown segment kind");
    }
    rows.push_back(row);
  }

  // String table for region ids.
  std::vector<std::uint8_t> strings;
  std::vector<std::uint32_t> region_offs(region_ids.size());
  for (std::size_t i = 0; i < region_ids.size(); ++i) {
    region_offs[i] = static_cast<std::uint32_t>(strings.size());
    if (region_ids[i].size() > 65535) {
      fail("region id too long");
    }
    append_u16(strings, static_cast<std::uint16_t>(region_ids[i].size()));
    strings.insert(strings.end(), region_ids[i].begin(), region_ids[i].end());
  }

  std::vector<std::uint8_t> out;
  out.reserve(64 + isos.size() * 4 + strings.size() + rows.size() * 20);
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

  append_u32(out, static_cast<std::uint32_t>(region_ids.size()));
  append_u32(out, static_cast<std::uint32_t>(strings.size()));
  out.insert(out.end(), strings.begin(), strings.end());
  for (std::uint32_t off : region_offs) {
    append_u32(out, off);
  }

  append_u32(out, static_cast<std::uint32_t>(rows.size()));
  for (const SideIds& row : rows) {
    std::uint8_t flags = 0;
    if (row.left_ocean) {
      flags |= 0x01;
    }
    if (row.right_ocean) {
      flags |= 0x02;
    }
    out.push_back(flags);
    out.push_back(0);
    out.push_back(0);
    out.push_back(0);
    append_u32(out, row.left_iso);
    append_u32(out, row.right_iso);
    append_u32(out, row.left_region);
    append_u32(out, row.right_region);
  }

  write_file(out_path, out);
}

SegmentSideIndex SegmentSideIndex::load(const std::string& path) {
  const auto bytes = read_file(path);
  ByteReader r(bytes.data(), bytes.size(), path);

  char magic[4];
  r.read_exact(magic, 4);
  if (std::memcmp(magic, kMagic, 4) != 0) {
    fail(path + ": bad magic (expected GSBD)");
  }
  const auto version = r.read_le<std::uint16_t>();
  (void)r.read_le<std::uint16_t>();
  if (version != kVersion) {
    fail(path + ": unsupported segment sides version");
  }

  SegmentSideIndex idx;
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
    region_ids.push_back(read_str_at(strings, off, path));
  }

  const auto n = r.read_le<std::uint32_t>();
  idx.sides_.resize(n);
  for (std::uint32_t i = 0; i < n; ++i) {
    const auto flags = r.read_le<std::uint8_t>();
    std::uint8_t pad[3];
    r.read_exact(pad, 3);
    const auto left_iso = r.read_le<std::uint32_t>();
    const auto right_iso = r.read_le<std::uint32_t>();
    const auto left_region = r.read_le<std::uint32_t>();
    const auto right_region = r.read_le<std::uint32_t>();

    SegmentSidePair& pair = idx.sides_[i];
    pair.left.is_ocean = (flags & 0x01) != 0;
    pair.right.is_ocean = (flags & 0x02) != 0;
    if (!pair.left.is_ocean) {
      if (left_iso >= isos.size()) {
        fail(path + ": bad left iso");
      }
      pair.left.iso = isos[left_iso];
    }
    if (!pair.right.is_ocean) {
      if (right_iso == kNone) {
        // land without ISO is invalid unless we allow empty; treat as error
        fail(path + ": land right side missing iso");
      }
      if (right_iso >= isos.size()) {
        fail(path + ": bad right iso");
      }
      pair.right.iso = isos[right_iso];
    }
    if (left_region != kNone) {
      if (left_region >= region_ids.size()) {
        fail(path + ": bad left region");
      }
      pair.left.region_id = region_ids[left_region];
    }
    if (right_region != kNone) {
      if (right_region >= region_ids.size()) {
        fail(path + ": bad right region");
      }
      pair.right.region_id = region_ids[right_region];
    }
  }

  if (r.tell() != r.size()) {
    fail(path + ": trailing bytes");
  }
  return idx;
}

SegmentSideIndex SegmentSideIndex::load_lod(const std::string& data_dir,
                                            int level) {
  return load(sides_path_for_lod(data_dir, level));
}

}  // namespace gsg::borders
