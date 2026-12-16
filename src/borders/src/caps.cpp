#include "gsg/borders/caps.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace gsg::borders {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDegToRad = kPi / 180.0;
constexpr char kMagic[4] = {'G', 'S', 'B', 'C'};
constexpr std::uint16_t kVersion = 1;

[[noreturn]] void fail(const std::string& detail) {
  throw std::runtime_error("borders: " + detail);
}

double length3(const Vec3& v) {
  return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

Vec3 normalize3(const Vec3& v) {
  const double len = length3(v);
  if (!(len > 0.0)) {
    return Vec3{1.0, 0.0, 0.0};
  }
  return Vec3{v.x / len, v.y / len, v.z / len};
}

double dot3(const Vec3& a, const Vec3& b) {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

double clamp1(double x) { return std::max(-1.0, std::min(1.0, x)); }

double angle_between(const Vec3& a, const Vec3& b) {
  return std::acos(clamp1(dot3(normalize3(a), normalize3(b))));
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

void append_f32(std::vector<std::uint8_t>& out, float v) {
  std::uint8_t buf[4];
  std::memcpy(buf, &v, 4);
  out.insert(out.end(), buf, buf + 4);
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
      fail(ctx_ + ": unexpected EOF at " + std::to_string(pos_));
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

  float read_f32() { return read_le<float>(); }

  std::string read_string_u16() {
    const auto n = read_le<std::uint16_t>();
    std::string s(n, '\0');
    if (n > 0) {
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
    fail(path + ": could not open file for reading");
  }
  in.seekg(0, std::ios::end);
  const auto end = in.tellg();
  if (end < 0) {
    fail(path + ": could not determine file size");
  }
  const auto n = static_cast<std::size_t>(end);
  in.seekg(0, std::ios::beg);
  std::vector<std::uint8_t> bytes(n);
  if (n > 0) {
    in.read(reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(n));
    if (!in) {
      fail(path + ": short read");
    }
  }
  return bytes;
}

void write_file(const std::string& path,
                const std::vector<std::uint8_t>& bytes) {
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

std::string caps_path_for_lod(const std::string& data_dir, int level) {
  std::string base = data_dir;
  if (!base.empty() && base.back() != '/' && base.back() != '\\') {
    base.push_back('/');
  }
  if (level == 0) {
    return base + "ring_caps.gsbc";
  }
  if (level == 1 || level == 2) {
    return base + "lod" + std::to_string(level) + "/ring_caps.gsbc";
  }
  fail("caps LOD level must be 0, 1, or 2");
}

std::string read_str_at(const std::vector<std::uint8_t>& strings,
                        std::uint32_t off, const std::string& path) {
  if (static_cast<std::size_t>(off) + 2 > strings.size()) {
    fail(path + ": bad string offset");
  }
  std::uint16_t n = 0;
  std::memcpy(&n, strings.data() + off, 2);
  if (static_cast<std::size_t>(off) + 2 + n > strings.size()) {
    fail(path + ": string extends past table");
  }
  return std::string(reinterpret_cast<const char*>(strings.data() + off + 2), n);
}

}  // namespace

Vec3 lat_lon_to_unit(double lat_deg, double lon_deg) {
  const double lat = lat_deg * kDegToRad;
  const double lon = lon_deg * kDegToRad;
  const double cl = std::cos(lat);
  return normalize3(
      Vec3{cl * std::cos(lon), std::sin(lat), cl * std::sin(lon)});
}

BoundingCap compute_ring_cap(const Ring& ring) {
  if (ring.points.empty()) {
    return BoundingCap{Vec3{1.0, 0.0, 0.0}, 0.0};
  }

  std::vector<Vec3> pts;
  pts.reserve(ring.points.size());
  for (std::size_t i = 0; i < ring.points.size(); ++i) {
    if (i + 1 == ring.points.size() && ring.points.size() >= 2) {
      const auto& a = ring.points.front();
      const auto& b = ring.points.back();
      if (std::fabs(a.lat - b.lat) <= 1e-12 &&
          std::fabs(a.lon - b.lon) <= 1e-12) {
        break;
      }
    }
    pts.push_back(lat_lon_to_unit(ring.points[i].lat, ring.points[i].lon));
  }
  if (pts.empty()) {
    return BoundingCap{Vec3{1.0, 0.0, 0.0}, 0.0};
  }

  Vec3 sum{0, 0, 0};
  for (const Vec3& p : pts) {
    sum.x += p.x;
    sum.y += p.y;
    sum.z += p.z;
  }
  const double slen = length3(sum);
  Vec3 center;
  double angle = 0.0;
  if (slen < 1e-8) {
    center = pts.front();
    angle = kPi;
  } else {
    center = normalize3(sum);
    for (const Vec3& p : pts) {
      angle = std::max(angle, angle_between(center, p));
    }
  }
  angle = std::min(kPi, angle + 1e-5);
  return BoundingCap{center, angle};
}

bool RingCapIndex::direction_visible(Vec3 view_dir, double horizon_angle_rad,
                                     Vec3 point_dir) {
  if (!(horizon_angle_rad >= 0.0)) {
    return false;
  }
  return angle_between(view_dir, point_dir) <= horizon_angle_rad + 1e-12;
}

bool RingCapIndex::cap_may_be_visible(Vec3 view_dir, double horizon_angle_rad,
                                      const BoundingCap& cap) {
  if (!(horizon_angle_rad >= 0.0)) {
    return false;
  }
  return angle_between(view_dir, cap.center) <=
         horizon_angle_rad + cap.angle_rad + 1e-12;
}

std::vector<std::uint32_t> RingCapIndex::query_visible(
    Vec3 view_dir, double horizon_angle_rad) const {
  view_dir = normalize3(view_dir);
  std::vector<std::uint32_t> out;
  out.reserve(caps_.size() / 8 + 8);
  for (std::size_t i = 0; i < caps_.size(); ++i) {
    if (cap_may_be_visible(view_dir, horizon_angle_rad, caps_[i])) {
      out.push_back(static_cast<std::uint32_t>(i));
    }
  }
  return out;
}

RingId RingCapIndex::id_at(std::size_t i) const { return ids_.at(i); }

void write_ring_caps(const Dataset& dataset, int level,
                     const std::string& out_path) {
  if (level < 0 || level > 2) {
    fail("write_ring_caps level must be 0, 1, or 2");
  }

  std::vector<std::uint8_t> strings;
  auto add_string = [&](const std::string& s) -> std::uint32_t {
    const auto off = static_cast<std::uint32_t>(strings.size());
    if (s.size() > 65535) {
      fail("string too long in ring caps");
    }
    append_u16(strings, static_cast<std::uint16_t>(s.size()));
    strings.insert(strings.end(), s.begin(), s.end());
    return off;
  };

  struct RegionRec {
    std::uint32_t id_off = 0;
    std::uint32_t ring_count = 0;
  };
  struct CountryRec {
    char iso[3]{};
    std::uint32_t adm0_rings = 0;
    std::uint32_t region_count = 0;
  };

  std::vector<CountryRec> countries;
  std::vector<RegionRec> regions;
  std::vector<BoundingCap> caps;
  countries.reserve(dataset.countries.size());

  for (const Country& c : dataset.countries) {
    if (c.iso.size() != 3) {
      fail("bad ISO in caps writer");
    }
    CountryRec crec;
    crec.iso[0] = c.iso[0];
    crec.iso[1] = c.iso[1];
    crec.iso[2] = c.iso[2];
    crec.adm0_rings = static_cast<std::uint32_t>(c.rings.size());
    crec.region_count = static_cast<std::uint32_t>(c.regions.size());
    countries.push_back(crec);

    for (const Ring& ring : c.rings) {
      caps.push_back(compute_ring_cap(ring));
    }
    for (const Region& region : c.regions) {
      RegionRec rrec;
      rrec.id_off = add_string(region.id);
      rrec.ring_count = static_cast<std::uint32_t>(region.rings.size());
      regions.push_back(rrec);
      for (const Ring& ring : region.rings) {
        caps.push_back(compute_ring_cap(ring));
      }
    }
  }

  std::vector<std::uint8_t> out;
  out.reserve(64 + caps.size() * 16 + strings.size() + countries.size() * 12 +
              regions.size() * 8);
  append_bytes(out, kMagic, 4);
  append_u16(out, kVersion);
  append_u16(out, 0);
  append_u32(out, static_cast<std::uint32_t>(level));
  {
    if (dataset.snapshot.size() > 65535) {
      fail("snapshot string too long");
    }
    append_u16(out, static_cast<std::uint16_t>(dataset.snapshot.size()));
    out.insert(out.end(), dataset.snapshot.begin(), dataset.snapshot.end());
  }
  append_u32(out, static_cast<std::uint32_t>(countries.size()));
  append_u32(out, static_cast<std::uint32_t>(regions.size()));
  append_u32(out, static_cast<std::uint32_t>(caps.size()));
  append_u32(out, static_cast<std::uint32_t>(strings.size()));
  out.insert(out.end(), strings.begin(), strings.end());

  for (const CountryRec& c : countries) {
    append_bytes(out, c.iso, 3);
    out.push_back(0);
    append_u32(out, c.adm0_rings);
    append_u32(out, c.region_count);
  }
  for (const RegionRec& rg : regions) {
    append_u32(out, rg.id_off);
    append_u32(out, rg.ring_count);
  }
  for (const BoundingCap& cap : caps) {
    append_f32(out, static_cast<float>(cap.center.x));
    append_f32(out, static_cast<float>(cap.center.y));
    append_f32(out, static_cast<float>(cap.center.z));
    append_f32(out, static_cast<float>(cap.angle_rad));
  }

  write_file(out_path, out);
}

RingCapIndex RingCapIndex::load(const std::string& path) {
  const auto bytes = read_file(path);
  ByteReader r(bytes.data(), bytes.size(), path);

  char magic[4];
  r.read_exact(magic, 4);
  if (std::memcmp(magic, kMagic, 4) != 0) {
    fail(path + ": bad magic (expected GSBC)");
  }
  const auto version = r.read_le<std::uint16_t>();
  (void)r.read_le<std::uint16_t>();  // flags
  if (version != kVersion) {
    fail(path + ": unsupported caps version " + std::to_string(version));
  }

  RingCapIndex idx;
  idx.level_ = static_cast<int>(r.read_le<std::uint32_t>());
  idx.snapshot_ = r.read_string_u16();
  const auto country_count = r.read_le<std::uint32_t>();
  const auto region_count = r.read_le<std::uint32_t>();
  const auto ring_count = r.read_le<std::uint32_t>();
  const auto string_bytes = r.read_le<std::uint32_t>();
  std::vector<std::uint8_t> strings(string_bytes);
  if (string_bytes > 0) {
    r.read_exact(strings.data(), string_bytes);
  }

  struct CRec {
    std::string iso;
    std::uint32_t adm0_rings = 0;
    std::uint32_t region_count = 0;
  };
  struct RRec {
    std::string id;
    std::uint32_t ring_count = 0;
  };

  std::vector<CRec> countries;
  countries.reserve(country_count);
  for (std::uint32_t i = 0; i < country_count; ++i) {
    char iso[3];
    r.read_exact(iso, 3);
    std::uint8_t pad = 0;
    r.read_exact(&pad, 1);
    CRec c;
    c.iso.assign(iso, 3);
    c.adm0_rings = r.read_le<std::uint32_t>();
    c.region_count = r.read_le<std::uint32_t>();
    countries.push_back(std::move(c));
  }

  std::vector<RRec> regions;
  regions.reserve(region_count);
  for (std::uint32_t i = 0; i < region_count; ++i) {
    const auto off = r.read_le<std::uint32_t>();
    RRec rg;
    rg.id = read_str_at(strings, off, path);
    rg.ring_count = r.read_le<std::uint32_t>();
    regions.push_back(std::move(rg));
  }

  idx.caps_.resize(ring_count);
  for (std::uint32_t i = 0; i < ring_count; ++i) {
    BoundingCap& cap = idx.caps_[i];
    cap.center.x = r.read_f32();
    cap.center.y = r.read_f32();
    cap.center.z = r.read_f32();
    cap.angle_rad = r.read_f32();
    cap.center = normalize3(cap.center);
  }

  idx.ids_.clear();
  idx.ids_.reserve(ring_count);
  std::uint32_t region_cursor = 0;
  for (const CRec& c : countries) {
    for (std::uint32_t ri = 0; ri < c.adm0_rings; ++ri) {
      RingId id;
      id.iso = c.iso;
      id.is_adm1 = false;
      id.ring_index = ri;
      idx.ids_.push_back(std::move(id));
    }
    for (std::uint32_t rgi = 0; rgi < c.region_count; ++rgi) {
      if (region_cursor >= regions.size()) {
        fail(path + ": region table underrun");
      }
      const RRec& rg = regions[region_cursor++];
      for (std::uint32_t ri = 0; ri < rg.ring_count; ++ri) {
        RingId id;
        id.iso = c.iso;
        id.is_adm1 = true;
        id.region_id = rg.id;
        id.ring_index = ri;
        idx.ids_.push_back(std::move(id));
      }
    }
  }

  if (region_cursor != regions.size()) {
    fail(path + ": unused region records");
  }
  if (idx.ids_.size() != ring_count) {
    fail(path + ": ring id count mismatch");
  }
  if (r.tell() != r.size()) {
    fail(path + ": trailing bytes in ring caps file");
  }
  return idx;
}

RingCapIndex RingCapIndex::load_lod(const std::string& data_dir, int level) {
  return load(caps_path_for_lod(data_dir, level));
}

}  // namespace gsg::borders
