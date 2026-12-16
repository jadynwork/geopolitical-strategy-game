#include "gsg/borders/segments.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg::borders {
namespace {

constexpr char kMagic[4] = {'G', 'S', 'B', 'S'};
constexpr std::uint16_t kVersion = 2;  // delta-encoded polylines, multi-pack
constexpr std::int32_t kScale = 10'000'000;
constexpr std::uint32_t kNoOwner = 0xffffffffu;
constexpr std::size_t kMaxPackBytes = 40ull * 1024 * 1024;

[[noreturn]] void fail(const std::string& detail) {
  throw std::runtime_error("borders: " + detail);
}

using PointKey = std::uint64_t;

PointKey pack_point(std::int32_t lon_e7, std::int32_t lat_e7) {
  return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(lon_e7))
          << 32) |
         static_cast<std::uint64_t>(static_cast<std::uint32_t>(lat_e7));
}

void unpack_point(PointKey k, std::int32_t& lon_e7, std::int32_t& lat_e7) {
  lon_e7 = static_cast<std::int32_t>(static_cast<std::uint32_t>(k >> 32));
  lat_e7 = static_cast<std::int32_t>(static_cast<std::uint32_t>(k & 0xffffffffu));
}

std::int32_t to_e7(double deg) {
  return static_cast<std::int32_t>(std::llround(deg * static_cast<double>(kScale)));
}

PointKey point_key_from_lonlat(double lon, double lat) {
  return pack_point(to_e7(lon), to_e7(lat));
}

// 0.001° grid — same tolerance family as the neighbor graph — so land borders
// from separately authored country files still match (e.g. USA–Canada).
PointKey point_key_milli(double lon, double lat) {
  const auto lon_m =
      static_cast<std::int32_t>(std::llround(lon * 1000.0));
  const auto lat_m =
      static_cast<std::int32_t>(std::llround(lat * 1000.0));
  return pack_point(lon_m, lat_m);
}

struct EdgeKey {
  PointKey lo = 0;
  PointKey hi = 0;
  bool operator<(const EdgeKey& o) const {
    if (lo != o.lo) {
      return lo < o.lo;
    }
    return hi < o.hi;
  }
  bool operator==(const EdgeKey& o) const { return lo == o.lo && hi == o.hi; }
};

EdgeKey make_edge(PointKey a, PointKey b) {
  if (a < b) {
    return EdgeKey{a, b};
  }
  return EdgeKey{b, a};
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
void append_i32(std::vector<std::uint8_t>& out, std::int32_t v) {
  append_u32(out, static_cast<std::uint32_t>(v));
}
void append_bytes(std::vector<std::uint8_t>& out, const void* p, std::size_t n) {
  const auto* b = static_cast<const std::uint8_t*>(p);
  out.insert(out.end(), b, b + n);
}
void write_uvarint(std::vector<std::uint8_t>& out, std::uint32_t value) {
  while (value > 0x7Fu) {
    out.push_back(static_cast<std::uint8_t>((value & 0x7Fu) | 0x80u));
    value >>= 7;
  }
  out.push_back(static_cast<std::uint8_t>(value & 0x7Fu));
}
std::uint32_t zigzag_encode(std::int32_t n) {
  return (static_cast<std::uint32_t>(n) << 1) ^
         static_cast<std::uint32_t>(n >> 31);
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
    fail(ctx_ + ": uvarint overflow");
  }
  std::int32_t read_zigzag() {
    const std::uint32_t n = read_uvarint();
    return static_cast<std::int32_t>((n >> 1) ^ (~(n & 1u) + 1u));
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

void write_file(const std::filesystem::path& path,
                const std::vector<std::uint8_t>& bytes) {
  std::ofstream out(path, std::ios::binary);
  if (!out) {
    fail(path.string() + ": could not open for writing");
  }
  out.write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
  if (!out) {
    fail(path.string() + ": short write");
  }
}

std::string dirname_of(const std::string& path) {
  const auto pos = path.find_last_of("/\\");
  if (pos == std::string::npos) {
    return ".";
  }
  return path.substr(0, pos);
}

std::string join_path(const std::string& dir, const std::string& rel) {
  if (dir.empty() || dir == ".") {
    return rel;
  }
  if (dir.back() == '/' || dir.back() == '\\') {
    return dir + rel;
  }
  return dir + "/" + rel;
}

std::string segments_manifest_for_lod(const std::string& data_dir, int level) {
  std::string base = data_dir;
  if (!base.empty() && base.back() != '/' && base.back() != '\\') {
    base.push_back('/');
  }
  if (level == 0) {
    return base + "border_segments.gsbsm";
  }
  if (level == 1 || level == 2) {
    return base + "lod" + std::to_string(level) + "/border_segments.gsbsm";
  }
  fail("segments LOD level must be 0, 1, or 2");
}

struct EdgeRec {
  EdgeKey key{};             // match key (fuzzy or precise)
  EdgeKey geom{};            // precise e7 endpoints for drawing (lo/hi unordered)
  std::uint32_t id_a = kNoOwner;
  std::uint32_t id_b = kNoOwner;
  std::uint8_t n_owners = 0;
};

void add_owner(EdgeRec& rec, std::uint32_t id) {
  if (rec.n_owners == 0) {
    rec.id_a = id;
    rec.n_owners = 1;
    return;
  }
  if (rec.id_a == id) {
    return;
  }
  if (rec.n_owners == 1) {
    rec.id_b = id;
    rec.n_owners = 2;
  }
}

template <typename EmitEdge>
void foreach_ring_edge(const Ring& ring, bool fuzzy_milli, EmitEdge&& emit) {
  if (ring.points.size() < 2) {
    return;
  }
  std::size_t n = ring.points.size();
  if (n >= 2) {
    const auto& a = ring.points.front();
    const auto& b = ring.points.back();
    if (std::fabs(a.lon - b.lon) <= 1e-12 &&
        std::fabs(a.lat - b.lat) <= 1e-12) {
      --n;
    }
  }
  if (n < 2) {
    return;
  }
  for (std::size_t i = 0; i < n; ++i) {
    const auto& p0 = ring.points[i];
    const auto& p1 = ring.points[(i + 1) % n];
    const PointKey a =
        fuzzy_milli ? point_key_milli(p0.lon, p0.lat)
                    : point_key_from_lonlat(p0.lon, p0.lat);
    const PointKey b =
        fuzzy_milli ? point_key_milli(p1.lon, p1.lat)
                    : point_key_from_lonlat(p1.lon, p1.lat);
    if (a == b) {
      continue;
    }
    // Keep precise endpoints for geometry when using fuzzy match keys.
    emit(make_edge(a, b), point_key_from_lonlat(p0.lon, p0.lat),
         point_key_from_lonlat(p1.lon, p1.lat));
  }
}

struct LabeledEdge {
  EdgeKey key{};  // precise geometry endpoints used for chaining
  SegmentKind kind = SegmentKind::CountryCoast;
  std::uint32_t id_a = 0;
  std::uint32_t id_b = kNoOwner;
};

struct PolylineOut {
  SegmentKind kind = SegmentKind::CountryCoast;
  std::uint32_t id_a = 0;
  std::uint32_t id_b = kNoOwner;
  std::vector<PointKey> points;
};

std::vector<PolylineOut> chain_edges(std::vector<LabeledEdge> edges) {
  struct GroupKey {
    SegmentKind kind;
    std::uint32_t a;
    std::uint32_t b;
    bool operator==(const GroupKey& o) const {
      return kind == o.kind && a == o.a && b == o.b;
    }
  };
  struct GroupHash {
    std::size_t operator()(const GroupKey& k) const {
      return std::hash<std::uint64_t>{}(
          (static_cast<std::uint64_t>(static_cast<std::uint8_t>(k.kind))
           << 56) ^
          (static_cast<std::uint64_t>(k.a) << 28) ^ k.b);
    }
  };

  std::unordered_map<GroupKey, std::vector<EdgeKey>, GroupHash> groups;
  groups.reserve(edges.size() / 8 + 8);
  for (const LabeledEdge& e : edges) {
    GroupKey gk{e.kind, e.id_a, e.id_b};
    if (e.id_b != kNoOwner && e.id_a > e.id_b) {
      gk.a = e.id_b;
      gk.b = e.id_a;
    }
    groups[gk].push_back(e.key);
  }

  std::vector<PolylineOut> out;
  for (auto& [gk, edge_list] : groups) {
    std::unordered_map<PointKey, std::vector<PointKey>> adj;
    adj.reserve(edge_list.size() * 2);
    std::unordered_map<PointKey, std::unordered_map<PointKey, bool>> used;
    for (const EdgeKey& ek : edge_list) {
      adj[ek.lo].push_back(ek.hi);
      adj[ek.hi].push_back(ek.lo);
      used[ek.lo][ek.hi] = false;
      used[ek.hi][ek.lo] = false;
    }
    auto mark_used = [&](PointKey a, PointKey b) {
      used[a][b] = true;
      used[b][a] = true;
    };
    auto is_used = [&](PointKey a, PointKey b) {
      auto it = used.find(a);
      if (it == used.end()) {
        return true;
      }
      auto jt = it->second.find(b);
      return jt == it->second.end() ? true : jt->second;
    };
    auto degree = [&](PointKey p) {
      return static_cast<int>(adj[p].size());
    };

    for (const EdgeKey& start_e : edge_list) {
      if (is_used(start_e.lo, start_e.hi)) {
        continue;
      }
      PointKey start = start_e.lo;
      PointKey next = start_e.hi;
      if (degree(start_e.hi) != 2 && degree(start_e.lo) == 2) {
        start = start_e.hi;
        next = start_e.lo;
      } else if (degree(start_e.lo) != 2) {
        start = start_e.lo;
        next = start_e.hi;
      }
      PolylineOut poly;
      poly.kind = gk.kind;
      poly.id_a = gk.a;
      poly.id_b = gk.b;
      poly.points.push_back(start);
      PointKey cur = next;
      mark_used(start, cur);
      poly.points.push_back(cur);
      while (true) {
        if (degree(cur) != 2) {
          break;
        }
        PointKey nxt = 0;
        bool found = false;
        for (PointKey nb : adj[cur]) {
          if (!is_used(cur, nb)) {
            nxt = nb;
            found = true;
            break;
          }
        }
        if (!found) {
          break;
        }
        mark_used(cur, nxt);
        poly.points.push_back(nxt);
        cur = nxt;
      }
      out.push_back(std::move(poly));
    }
  }
  return out;
}

void encode_polyline_points(std::vector<std::uint8_t>& out,
                            const std::vector<PointKey>& pts) {
  append_u32(out, static_cast<std::uint32_t>(pts.size()));
  if (pts.empty()) {
    return;
  }
  std::int32_t lon = 0;
  std::int32_t lat = 0;
  unpack_point(pts[0], lon, lat);
  append_i32(out, lon);
  append_i32(out, lat);
  for (std::size_t i = 1; i < pts.size(); ++i) {
    std::int32_t lon_i = 0;
    std::int32_t lat_i = 0;
    unpack_point(pts[i], lon_i, lat_i);
    write_uvarint(out, zigzag_encode(lon_i - lon));
    write_uvarint(out, zigzag_encode(lat_i - lat));
    lon = lon_i;
    lat = lat_i;
  }
}

}  // namespace

std::vector<std::size_t> BorderSegmentIndex::country_indices() const {
  std::vector<std::size_t> out;
  for (std::size_t i = 0; i < segments_.size(); ++i) {
    if (segments_[i].kind == SegmentKind::CountryLand ||
        segments_[i].kind == SegmentKind::CountryCoast) {
      out.push_back(i);
    }
  }
  return out;
}

std::vector<std::size_t> BorderSegmentIndex::region_internal_indices() const {
  std::vector<std::size_t> out;
  for (std::size_t i = 0; i < segments_.size(); ++i) {
    if (segments_[i].kind == SegmentKind::RegionInternal) {
      out.push_back(i);
    }
  }
  return out;
}

SegmentStats write_border_segments(const Dataset& dataset, int level,
                                   const std::string& out_manifest_path) {
  if (level < 0 || level > 2) {
    fail("write_border_segments level must be 0, 1, or 2");
  }

  std::vector<std::string> isos;
  std::unordered_map<std::string, std::uint32_t> iso_index;
  for (const Country& c : dataset.countries) {
    iso_index.emplace(c.iso, static_cast<std::uint32_t>(isos.size()));
    isos.push_back(c.iso);
  }
  std::vector<std::string> region_ids;
  std::unordered_map<std::string, std::uint32_t> region_index;
  auto region_id_of = [&](const std::string& id) -> std::uint32_t {
    auto it = region_index.find(id);
    if (it != region_index.end()) {
      return it->second;
    }
    auto idx = static_cast<std::uint32_t>(region_ids.size());
    region_index.emplace(id, idx);
    region_ids.push_back(id);
    return idx;
  };

  // ADM0 raw edges: precise geometry + fuzzy key for cross-country matching.
  struct Adm0Raw {
    EdgeKey fuzzy{};
    EdgeKey precise{};
    std::uint32_t iso = 0;
  };
  std::vector<Adm0Raw> adm0_raw;
  adm0_raw.reserve(1 << 22);
  for (const Country& c : dataset.countries) {
    const auto iso_i = iso_index.at(c.iso);
    for (const Ring& ring : c.rings) {
      // Always keep precise e7 edges (do not drop short segments). Fuzzy
      // keys are only for cross-country ownership matching.
      foreach_ring_edge(ring, /*fuzzy_milli=*/false,
                        [&](EdgeKey precise, PointKey pa, PointKey pb) {
                          std::int32_t lon0 = 0;
                          std::int32_t lat0 = 0;
                          std::int32_t lon1 = 0;
                          std::int32_t lat1 = 0;
                          unpack_point(pa, lon0, lat0);
                          unpack_point(pb, lon1, lat1);
                          PointKey fa = point_key_milli(
                              lon0 / static_cast<double>(kScale),
                              lat0 / static_cast<double>(kScale));
                          PointKey fb = point_key_milli(
                              lon1 / static_cast<double>(kScale),
                              lat1 / static_cast<double>(kScale));
                          Adm0Raw row;
                          row.precise = precise;
                          row.iso = iso_i;
                          if (fa == fb) {
                            // Sub-millidegree edge: match key = precise.
                            row.fuzzy = precise;
                          } else {
                            row.fuzzy = make_edge(fa, fb);
                          }
                          adm0_raw.push_back(row);
                        });
    }
  }
  const std::uint64_t adm0_raw_count = adm0_raw.size();

  // Fuzzy key -> sorted unique owner ISOs.
  std::vector<std::pair<EdgeKey, std::uint32_t>> fuzzy_owners;
  fuzzy_owners.reserve(adm0_raw.size());
  for (const Adm0Raw& row : adm0_raw) {
    fuzzy_owners.emplace_back(row.fuzzy, row.iso);
  }
  std::sort(fuzzy_owners.begin(), fuzzy_owners.end(),
            [](const auto& a, const auto& b) {
              if (!(a.first == b.first)) {
                return a.first < b.first;
              }
              return a.second < b.second;
            });
  fuzzy_owners.erase(std::unique(fuzzy_owners.begin(), fuzzy_owners.end()),
                     fuzzy_owners.end());

  struct FuzzyOwnerRun {
    EdgeKey fuzzy{};
    std::uint32_t id_a = kNoOwner;
    std::uint32_t id_b = kNoOwner;
    std::uint8_t n = 0;
  };
  std::vector<FuzzyOwnerRun> fuzzy_runs;
  for (std::size_t i = 0; i < fuzzy_owners.size();) {
    FuzzyOwnerRun run;
    run.fuzzy = fuzzy_owners[i].first;
    while (i < fuzzy_owners.size() && fuzzy_owners[i].first == run.fuzzy) {
      if (run.n == 0) {
        run.id_a = fuzzy_owners[i].second;
        run.n = 1;
      } else if (run.n == 1 && run.id_a != fuzzy_owners[i].second) {
        run.id_b = fuzzy_owners[i].second;
        run.n = 2;
      }
      ++i;
    }
    fuzzy_runs.push_back(run);
  }
  fuzzy_owners.clear();
  fuzzy_owners.shrink_to_fit();

  auto lookup_fuzzy = [&](const EdgeKey& fk) -> const FuzzyOwnerRun* {
    auto it =
        std::lower_bound(fuzzy_runs.begin(), fuzzy_runs.end(), fk,
                         [](const FuzzyOwnerRun& r, const EdgeKey& k) {
                           return r.fuzzy < k;
                         });
    if (it == fuzzy_runs.end() || !(it->fuzzy == fk)) {
      return nullptr;
    }
    return &(*it);
  };

  // Drop the non-primary ISO's copy of each fuzzy-shared land border edge.
  std::vector<Adm0Raw> adm0_emit;
  adm0_emit.reserve(adm0_raw.size());
  for (const Adm0Raw& row : adm0_raw) {
    const FuzzyOwnerRun* run = lookup_fuzzy(row.fuzzy);
    if (run && run->n >= 2) {
      const std::uint32_t primary = std::min(run->id_a, run->id_b);
      if (row.iso != primary) {
        continue;
      }
    }
    adm0_emit.push_back(row);
  }
  adm0_raw.clear();
  adm0_raw.shrink_to_fit();

  std::sort(adm0_emit.begin(), adm0_emit.end(),
            [](const Adm0Raw& a, const Adm0Raw& b) {
              if (!(a.precise == b.precise)) {
                return a.precise < b.precise;
              }
              return a.iso < b.iso;
            });

  std::vector<LabeledEdge> labeled;
  labeled.reserve(adm0_emit.size() / 2 + 8);
  std::uint64_t adm0_unique_count = 0;
  for (std::size_t i = 0; i < adm0_emit.size();) {
    const Adm0Raw& row = adm0_emit[i];
    const FuzzyOwnerRun* run = lookup_fuzzy(row.fuzzy);
    LabeledEdge le;
    le.key = row.precise;
    if (run && run->n >= 2) {
      le.kind = SegmentKind::CountryLand;
      le.id_a = run->id_a;
      le.id_b = run->id_b;
      if (le.id_a > le.id_b) {
        std::swap(le.id_a, le.id_b);
      }
    } else {
      le.kind = SegmentKind::CountryCoast;
      le.id_a = row.iso;
      le.id_b = kNoOwner;
    }
    labeled.push_back(le);
    ++adm0_unique_count;
    const EdgeKey precise = row.precise;
    while (i < adm0_emit.size() && adm0_emit[i].precise == precise) {
      ++i;
    }
  }
  adm0_emit.clear();
  adm0_emit.shrink_to_fit();

  // ADM1: exact e7 keys.
  struct Adm1Raw {
    EdgeKey key{};
    std::uint32_t region = 0;
  };
  std::vector<Adm1Raw> adm1_raw;
  adm1_raw.reserve(1 << 24);
  for (const Country& c : dataset.countries) {
    for (const Region& region : c.regions) {
      const auto rid = region_id_of(region.id);
      for (const Ring& ring : region.rings) {
        foreach_ring_edge(ring, /*fuzzy_milli=*/false,
                          [&](EdgeKey key, PointKey, PointKey) {
                            adm1_raw.push_back(Adm1Raw{key, rid});
                          });
      }
    }
  }
  const std::uint64_t adm1_raw_count = adm1_raw.size();
  std::sort(adm1_raw.begin(), adm1_raw.end(),
            [](const Adm1Raw& a, const Adm1Raw& b) {
              if (!(a.key == b.key)) {
                return a.key < b.key;
              }
              return a.region < b.region;
            });

  auto precise_as_fuzzy = [&](const EdgeKey& precise) {
    std::int32_t lon0 = 0;
    std::int32_t lat0 = 0;
    std::int32_t lon1 = 0;
    std::int32_t lat1 = 0;
    unpack_point(precise.lo, lon0, lat0);
    unpack_point(precise.hi, lon1, lat1);
    return make_edge(
        point_key_milli(lon0 / static_cast<double>(kScale),
                        lat0 / static_cast<double>(kScale)),
        point_key_milli(lon1 / static_cast<double>(kScale),
                        lat1 / static_cast<double>(kScale)));
  };

  std::uint64_t adm1_unique_count = 0;
  for (std::size_t i = 0; i < adm1_raw.size();) {
    EdgeKey key = adm1_raw[i].key;
    EdgeRec rec;
    rec.key = key;
    rec.geom = key;
    while (i < adm1_raw.size() && adm1_raw[i].key == key) {
      add_owner(rec, adm1_raw[i].region);
      ++i;
    }
    ++adm1_unique_count;
    const EdgeKey fk = precise_as_fuzzy(key);
    const FuzzyOwnerRun* run = lookup_fuzzy(fk);
    if (run) {
      continue;  // coincides with some ADM0 outline edge
    }
    LabeledEdge le;
    le.key = key;
    le.kind = SegmentKind::RegionInternal;
    le.id_a = rec.id_a;
    le.id_b = rec.n_owners >= 2 ? rec.id_b : kNoOwner;
    if (le.id_b != kNoOwner && le.id_a > le.id_b) {
      std::swap(le.id_a, le.id_b);
    }
    labeled.push_back(le);
  }
  adm1_raw.clear();
  adm1_raw.shrink_to_fit();
  fuzzy_runs.clear();
  fuzzy_runs.shrink_to_fit();

  auto polylines = chain_edges(std::move(labeled));

  std::uint64_t country_seg = 0;
  std::uint64_t region_seg = 0;
  for (const auto& p : polylines) {
    if (p.kind == SegmentKind::RegionInternal) {
      ++region_seg;
    } else {
      ++country_seg;
    }
  }

  namespace fs = std::filesystem;
  const fs::path manifest_path(out_manifest_path);
  const fs::path dir = manifest_path.parent_path().empty()
                           ? fs::path(".")
                           : manifest_path.parent_path();
  const fs::path packs_dir = dir / "segment_packs";
  fs::create_directories(packs_dir);

  // Encode each polyline to bytes, then bin-pack.
  struct EncSeg {
    std::vector<std::uint8_t> bytes;
  };
  std::vector<EncSeg> encoded;
  encoded.reserve(polylines.size());
  for (const PolylineOut& p : polylines) {
    EncSeg es;
    es.bytes.push_back(static_cast<std::uint8_t>(p.kind));
    es.bytes.push_back(0);
    es.bytes.push_back(0);
    es.bytes.push_back(0);
    append_u32(es.bytes, p.id_a);
    append_u32(es.bytes, p.id_b);
    encode_polyline_points(es.bytes, p.points);
    encoded.push_back(std::move(es));
  }
  polylines.clear();
  polylines.shrink_to_fit();

  std::vector<std::string> pack_rels;
  std::vector<std::uint8_t> batch;
  std::uint32_t batch_count = 0;
  auto flush = [&]() {
    if (batch_count == 0) {
      return;
    }
    std::vector<std::uint8_t> pack;
    pack.reserve(16 + batch.size());
    append_bytes(pack, kMagic, 4);
    append_u16(pack, kVersion);
    append_u16(pack, 0);
    append_u32(pack, batch_count);
    pack.insert(pack.end(), batch.begin(), batch.end());
    char name[64];
    std::snprintf(name, sizeof(name), "segments_%03zu.gsbs", pack_rels.size());
    write_file(packs_dir / name, pack);
    pack_rels.push_back(std::string("segment_packs/") + name);
    batch.clear();
    batch_count = 0;
  };

  for (auto& es : encoded) {
    if (batch_count > 0 && batch.size() + es.bytes.size() > kMaxPackBytes) {
      flush();
    }
    batch.insert(batch.end(), es.bytes.begin(), es.bytes.end());
    ++batch_count;
    es.bytes.clear();
    es.bytes.shrink_to_fit();
  }
  flush();
  encoded.clear();

  std::ofstream man(manifest_path);
  if (!man) {
    fail(manifest_path.string() + ": could not write manifest");
  }
  man << "GSBSEGMENTMANIFEST 1\n";
  man << "snapshot " << dataset.snapshot << '\n';
  man << "level " << level << '\n';
  man << "adm0_raw_edges " << adm0_raw_count << '\n';
  man << "adm0_unique_edges " << adm0_unique_count << '\n';
  man << "adm1_raw_edges " << adm1_raw_count << '\n';
  man << "adm1_unique_edges " << adm1_unique_count << '\n';
  man << "country_segments " << country_seg << '\n';
  man << "region_segments " << region_seg << '\n';
  man << "countries " << isos.size() << '\n';
  for (const auto& iso : isos) {
    man << "iso " << iso << '\n';
  }
  man << "regions " << region_ids.size() << '\n';
  for (const auto& id : region_ids) {
    // region ids can contain spaces — use length-prefixed line
    man << "region " << id.size() << ' ' << id << '\n';
  }
  man << "packs " << pack_rels.size() << '\n';
  for (const auto& rel : pack_rels) {
    man << "pack " << rel << '\n';
  }

  SegmentStats stats;
  stats.adm0_raw_edges = adm0_raw_count;
  stats.adm0_unique_edges = adm0_unique_count;
  stats.adm1_raw_edges = adm1_raw_count;
  stats.adm1_unique_edges = adm1_unique_count;
  stats.country_segments = country_seg;
  stats.region_segments = region_seg;
  return stats;
}

BorderSegmentIndex BorderSegmentIndex::load(const std::string& manifest_path) {
  std::ifstream in(manifest_path);
  if (!in) {
    fail(manifest_path + ": could not open manifest");
  }
  std::string line;
  if (!std::getline(in, line) || line != "GSBSEGMENTMANIFEST 1") {
    fail(manifest_path + ": bad segment manifest header");
  }

  BorderSegmentIndex idx;
  std::vector<std::string> isos;
  std::vector<std::string> region_ids;
  std::vector<std::string> packs;
  const std::string base = dirname_of(manifest_path);

  while (std::getline(in, line)) {
    if (line.empty()) {
      continue;
    }
    std::istringstream iss(line);
    std::string key;
    iss >> key;
    if (key == "snapshot") {
      iss >> idx.snapshot_;
    } else if (key == "level") {
      iss >> idx.level_;
    } else if (key == "adm0_raw_edges") {
      iss >> idx.stats_.adm0_raw_edges;
    } else if (key == "adm0_unique_edges") {
      iss >> idx.stats_.adm0_unique_edges;
    } else if (key == "adm1_raw_edges") {
      iss >> idx.stats_.adm1_raw_edges;
    } else if (key == "adm1_unique_edges") {
      iss >> idx.stats_.adm1_unique_edges;
    } else if (key == "country_segments") {
      iss >> idx.stats_.country_segments;
    } else if (key == "region_segments") {
      iss >> idx.stats_.region_segments;
    } else if (key == "countries") {
      std::uint32_t n = 0;
      iss >> n;
      isos.reserve(n);
    } else if (key == "iso") {
      std::string iso;
      iss >> iso;
      isos.push_back(iso);
    } else if (key == "regions") {
      std::uint32_t n = 0;
      iss >> n;
      region_ids.reserve(n);
    } else if (key == "region") {
      std::size_t len = 0;
      iss >> len;
      if (iss.peek() == ' ') {
        iss.get();
      }
      std::string id;
      std::getline(iss, id);
      if (id.size() != len) {
        // getline got rest; allow if matches
        if (id.size() > len) {
          id.resize(len);
        }
      }
      region_ids.push_back(id);
    } else if (key == "packs") {
      std::uint32_t n = 0;
      iss >> n;
      packs.reserve(n);
    } else if (key == "pack") {
      std::string rel;
      iss >> rel;
      packs.push_back(join_path(base, rel));
    } else {
      fail(manifest_path + ": unknown key " + key);
    }
  }

  if (packs.empty()) {
    fail(manifest_path + ": no packs");
  }

  for (const auto& pack : packs) {
    const auto bytes = read_file(pack);
    ByteReader r(bytes.data(), bytes.size(), pack);
    char magic[4];
    r.read_exact(magic, 4);
    if (std::memcmp(magic, kMagic, 4) != 0) {
      fail(pack + ": bad magic");
    }
    const auto version = r.read_le<std::uint16_t>();
    (void)r.read_le<std::uint16_t>();
    if (version != kVersion) {
      fail(pack + ": bad version");
    }
    const auto seg_count = r.read_le<std::uint32_t>();
    for (std::uint32_t i = 0; i < seg_count; ++i) {
      BorderSegment seg;
      const auto kind = r.read_le<std::uint8_t>();
      std::uint8_t pad[3];
      r.read_exact(pad, 3);
      seg.kind = static_cast<SegmentKind>(kind);
      const auto id_a = r.read_le<std::uint32_t>();
      const auto id_b = r.read_le<std::uint32_t>();
      if (seg.kind == SegmentKind::RegionInternal) {
        seg.a_region_id = region_ids.at(id_a);
        if (id_b != kNoOwner) {
          seg.b_region_id = region_ids.at(id_b);
        }
      } else {
        seg.a_iso = isos.at(id_a);
        if (id_b != kNoOwner) {
          seg.b_iso = isos.at(id_b);
        }
      }
      const auto npts = r.read_le<std::uint32_t>();
      seg.points.resize(npts);
      auto lon = r.read_le<std::int32_t>();
      auto lat = r.read_le<std::int32_t>();
      seg.points[0] = {lon / static_cast<double>(kScale),
                       lat / static_cast<double>(kScale)};
      for (std::uint32_t pi = 1; pi < npts; ++pi) {
        lon += r.read_zigzag();
        lat += r.read_zigzag();
        seg.points[pi] = {lon / static_cast<double>(kScale),
                          lat / static_cast<double>(kScale)};
      }
      idx.segments_.push_back(std::move(seg));
    }
    if (r.tell() != r.size()) {
      fail(pack + ": trailing bytes");
    }
  }

  if (idx.segments_.size() !=
      idx.stats_.country_segments + idx.stats_.region_segments) {
    fail(manifest_path + ": segment count mismatch");
  }
  return idx;
}

BorderSegmentIndex BorderSegmentIndex::load_lod(const std::string& data_dir,
                                                int level) {
  return load(segments_manifest_for_lod(data_dir, level));
}

}  // namespace gsg::borders
