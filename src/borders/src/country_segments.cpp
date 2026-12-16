#include "gsg/borders/country_segments.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace gsg::borders {
namespace {

constexpr char kMagic[4] = {'G', 'S', 'B', 'I'};  // country border Index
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
    return base + "country_segments.gsbci";
  }
  if (level == 1 || level == 2) {
    return base + "lod" + std::to_string(level) + "/country_segments.gsbci";
  }
  fail("country segment index LOD level must be 0, 1, or 2");
}

}  // namespace

const std::vector<std::uint32_t>& CountrySegmentIndex::segments_for(
    const std::string& iso) const {
  const auto it = std::lower_bound(isos_.begin(), isos_.end(), iso);
  if (it == isos_.end() || *it != iso) {
    return empty_;
  }
  return lists_[static_cast<std::size_t>(it - isos_.begin())];
}

void write_country_segments(const BorderSegmentIndex& segments, int level,
                            const std::string& out_path) {
  if (level < 0 || level > 2) {
    fail("write_country_segments level must be 0, 1, or 2");
  }
  if (segments.level() != level) {
    fail("write_country_segments level mismatch with segments");
  }

  std::unordered_map<std::string, std::vector<std::uint32_t>> map;
  map.reserve(256);
  for (std::size_t i = 0; i < segments.size(); ++i) {
    const BorderSegment& seg = segments.at(i);
    if (seg.kind != SegmentKind::CountryLand &&
        seg.kind != SegmentKind::CountryCoast) {
      continue;  // ADM0 index only
    }
    if (seg.a_iso.empty()) {
      fail("ADM0 segment missing a_iso");
    }
    map[seg.a_iso].push_back(static_cast<std::uint32_t>(i));
    if (seg.kind == SegmentKind::CountryLand) {
      if (seg.b_iso.empty()) {
        fail("CountryLand missing b_iso");
      }
      if (seg.b_iso != seg.a_iso) {
        map[seg.b_iso].push_back(static_cast<std::uint32_t>(i));
      }
    }
  }

  std::vector<std::string> isos;
  isos.reserve(map.size());
  for (const auto& kv : map) {
    isos.push_back(kv.first);
  }
  std::sort(isos.begin(), isos.end());

  std::vector<std::uint8_t> out;
  out.reserve(64 + isos.size() * 16);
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
    auto& list = map.at(iso);
    std::sort(list.begin(), list.end());
    list.erase(std::unique(list.begin(), list.end()), list.end());
    append_u32(out, static_cast<std::uint32_t>(list.size()));
    for (std::uint32_t idx : list) {
      append_u32(out, idx);
    }
  }
  write_file(out_path, out);
}

CountrySegmentIndex CountrySegmentIndex::load(const std::string& path) {
  const auto bytes = read_file(path);
  ByteReader r(bytes.data(), bytes.size(), path);

  char magic[4];
  r.read_exact(magic, 4);
  if (std::memcmp(magic, kMagic, 4) != 0) {
    fail(path + ": bad magic (expected GSBI)");
  }
  const auto version = r.read_le<std::uint16_t>();
  (void)r.read_le<std::uint16_t>();
  if (version != kVersion) {
    fail(path + ": unsupported country segment index version");
  }

  CountrySegmentIndex idx;
  idx.level_ = static_cast<int>(r.read_le<std::uint32_t>());
  idx.snapshot_ = r.read_string_u16();

  const auto n = r.read_le<std::uint32_t>();
  idx.isos_.reserve(n);
  idx.lists_.resize(n);
  for (std::uint32_t i = 0; i < n; ++i) {
    char iso[3];
    r.read_exact(iso, 3);
    std::uint8_t pad = 0;
    r.read_exact(&pad, 1);
    idx.isos_.emplace_back(iso, 3);
    const auto count = r.read_le<std::uint32_t>();
    idx.lists_[i].resize(count);
    for (std::uint32_t j = 0; j < count; ++j) {
      idx.lists_[i][j] = r.read_le<std::uint32_t>();
    }
  }
  if (r.tell() != r.size()) {
    fail(path + ": trailing bytes");
  }
  // isos must be sorted for lower_bound
  for (std::size_t i = 1; i < idx.isos_.size(); ++i) {
    if (idx.isos_[i] <= idx.isos_[i - 1]) {
      fail(path + ": ISO table not strictly sorted");
    }
  }
  return idx;
}

CountrySegmentIndex CountrySegmentIndex::load_lod(const std::string& data_dir,
                                                  int level) {
  return load(index_path_for_lod(data_dir, level));
}

}  // namespace gsg::borders
