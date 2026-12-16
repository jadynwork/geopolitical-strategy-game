#include "gsg/borders/lod.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <queue>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg::borders {
namespace {

constexpr double kClosedEps = 1e-12;

[[noreturn]] void fail(const std::string& detail) {
  throw std::runtime_error("borders: " + detail);
}

bool nearly_same(const Point& a, const Point& b) {
  return std::fabs(a.lon - b.lon) <= kClosedEps &&
         std::fabs(a.lat - b.lat) <= kClosedEps;
}

double triangle_area(const Point& a, const Point& b, const Point& c) {
  return 0.5 * std::fabs((a.lon - c.lon) * (b.lat - a.lat) -
                         (a.lon - b.lon) * (c.lat - a.lat));
}

struct Node {
  Point p{};
  std::size_t prev = 0;
  std::size_t next = 0;
  bool alive = false;
  std::uint32_t version = 0;
  double area = 0.0;
};

struct Cand {
  double area = 0.0;
  std::size_t index = 0;
  std::uint32_t version = 0;

  bool operator>(const Cand& o) const {
    if (area != o.area) {
      return area > o.area;
    }
    return index > o.index;
  }
};

void recompute_area(std::vector<Node>& nodes, std::size_t i) {
  Node& n = nodes[i];
  if (!n.alive) {
    return;
  }
  n.area = triangle_area(nodes[n.prev].p, n.p, nodes[n.next].p);
}

Ring close_if_needed(std::vector<Point> pts, bool was_closed) {
  if (pts.size() < 2) {
    fail("simplified ring collapsed below 2 points");
  }
  if (was_closed && !nearly_same(pts.front(), pts.back())) {
    pts.push_back(pts.front());
  }
  Ring out;
  out.points = std::move(pts);
  return out;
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

void append_le_u16(std::vector<std::uint8_t>& out, std::uint16_t v) {
  out.push_back(static_cast<std::uint8_t>(v & 0xff));
  out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xff));
}

void append_le_u32(std::vector<std::uint8_t>& out, std::uint32_t v) {
  out.push_back(static_cast<std::uint8_t>(v & 0xff));
  out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xff));
  out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xff));
  out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xff));
}

void append_le_i32(std::vector<std::uint8_t>& out, std::int32_t v) {
  append_le_u32(out, static_cast<std::uint32_t>(v));
}

void encode_ring(std::vector<std::uint8_t>& out, const Ring& ring,
                 std::int32_t scale) {
  if (ring.points.size() < 2) {
    fail("cannot encode ring with fewer than 2 points");
  }
  append_le_u32(out, static_cast<std::uint32_t>(ring.points.size()));
  auto to_e7 = [scale](double deg) -> std::int32_t {
    return static_cast<std::int32_t>(
        std::llround(deg * static_cast<double>(scale)));
  };
  std::int32_t lon = to_e7(ring.points[0].lon);
  std::int32_t lat = to_e7(ring.points[0].lat);
  append_le_i32(out, lon);
  append_le_i32(out, lat);
  for (std::size_t i = 1; i < ring.points.size(); ++i) {
    const std::int32_t lon_i = to_e7(ring.points[i].lon);
    const std::int32_t lat_i = to_e7(ring.points[i].lat);
    write_uvarint(out, zigzag_encode(lon_i - lon));
    write_uvarint(out, zigzag_encode(lat_i - lat));
    lon = lon_i;
    lat = lat_i;
  }
}

class StringTable {
 public:
  std::uint32_t add(const std::string& s) {
    const auto it = index_.find(s);
    if (it != index_.end()) {
      return it->second;
    }
    const auto off = static_cast<std::uint32_t>(data_.size());
    if (s.size() > 65535) {
      fail("string too long for GSGB string table");
    }
    append_le_u16(data_, static_cast<std::uint16_t>(s.size()));
    data_.insert(data_.end(), s.begin(), s.end());
    index_.emplace(s, off);
    return off;
  }

  const std::vector<std::uint8_t>& bytes() const { return data_; }

 private:
  std::vector<std::uint8_t> data_;
  std::unordered_map<std::string, std::uint32_t> index_;
};

std::size_t estimate_country_bytes(const Country& c) {
  std::size_t n = 64 + c.name.size() + 3;
  for (const Ring& ring : c.rings) {
    n += 8 + ring.points.size() * 6;
  }
  for (const Region& region : c.regions) {
    n += 64 + region.id.size() + region.name.size();
    for (const Ring& ring : region.rings) {
      n += 8 + ring.points.size() * 6;
    }
  }
  return n;
}

void encode_country_block(std::vector<std::uint8_t>& out, const Country& c,
                          StringTable& strings, std::int32_t scale) {
  if (c.iso.size() != 3) {
    fail("ISO must be 3 chars, got '" + c.iso + "'");
  }
  out.insert(out.end(), c.iso.begin(), c.iso.end());
  append_le_u32(out, strings.add(c.name));
  append_le_u32(out, static_cast<std::uint32_t>(c.rings.size()));
  append_le_u32(out, static_cast<std::uint32_t>(c.regions.size()));
  for (const Ring& ring : c.rings) {
    encode_ring(out, ring, scale);
  }
  for (const Region& region : c.regions) {
    append_le_u32(out, strings.add(region.id));
    append_le_u32(out, strings.add(region.name));
    append_le_u32(out, static_cast<std::uint32_t>(region.rings.size()));
    for (const Ring& ring : region.rings) {
      encode_ring(out, ring, scale);
    }
  }
}

std::vector<std::uint8_t> build_pack(const std::vector<const Country*>& batch,
                                     std::int32_t scale) {
  StringTable strings;
  std::vector<std::uint8_t> blocks;
  std::uint32_t region_count = 0;
  for (const Country* c : batch) {
    encode_country_block(blocks, *c, strings, scale);
    region_count += static_cast<std::uint32_t>(c->regions.size());
  }
  const auto& string_bytes = strings.bytes();
  std::vector<std::uint8_t> out;
  out.reserve(16 + string_bytes.size() + blocks.size());
  out.push_back('G');
  out.push_back('S');
  out.push_back('G');
  out.push_back('B');
  append_le_u16(out, 1);  // version
  append_le_u16(out, 1);  // DELTA_E7
  append_le_u32(out, static_cast<std::uint32_t>(batch.size()));
  append_le_u32(out, region_count);
  append_le_u32(out, static_cast<std::uint32_t>(string_bytes.size()));
  out.insert(out.end(), string_bytes.begin(), string_bytes.end());
  out.insert(out.end(), blocks.begin(), blocks.end());
  return out;
}

void write_bytes(const std::filesystem::path& path,
                 const std::vector<std::uint8_t>& bytes) {
  std::ofstream out(path, std::ios::binary);
  if (!out) {
    fail("could not open " + path.string() + " for writing");
  }
  out.write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
  if (!out) {
    fail("short write to " + path.string());
  }
}

}  // namespace

Ring simplify_ring(const Ring& ring, int keep_divisor) {
  if (keep_divisor < 2) {
    fail("keep_divisor must be >= 2");
  }
  if (ring.points.size() < 3) {
    return ring;
  }

  const bool was_closed =
      ring.points.size() >= 2 &&
      nearly_same(ring.points.front(), ring.points.back());

  std::vector<Point> open;
  open.reserve(ring.points.size());
  for (std::size_t i = 0; i < ring.points.size(); ++i) {
    if (was_closed && i + 1 == ring.points.size()) {
      break;
    }
    open.push_back(ring.points[i]);
  }

  {
    std::vector<Point> dedup;
    dedup.reserve(open.size());
    for (const Point& p : open) {
      if (dedup.empty() || !nearly_same(dedup.back(), p)) {
        dedup.push_back(p);
      }
    }
    open.swap(dedup);
  }

  const std::size_t n = open.size();
  const std::size_t min_keep = was_closed ? 3 : 2;
  if (n <= min_keep) {
    return close_if_needed(std::move(open), was_closed);
  }

  const std::size_t target =
      std::max(min_keep, n / static_cast<std::size_t>(keep_divisor));
  if (n <= target) {
    return close_if_needed(std::move(open), was_closed);
  }

  std::vector<Node> nodes(n);
  for (std::size_t i = 0; i < n; ++i) {
    nodes[i].p = open[i];
    nodes[i].alive = true;
    nodes[i].prev = (i + n - 1) % n;
    nodes[i].next = (i + 1) % n;
    nodes[i].version = 1;
  }

  const bool protect_ends = !was_closed;
  std::priority_queue<Cand, std::vector<Cand>, std::greater<Cand>> heap;
  for (std::size_t i = 0; i < n; ++i) {
    if (protect_ends && (i == 0 || i + 1 == n)) {
      nodes[i].area = 1e300;
      continue;
    }
    recompute_area(nodes, i);
    heap.push(Cand{nodes[i].area, i, nodes[i].version});
  }

  std::size_t alive = n;
  while (alive > target) {
    if (heap.empty()) {
      break;
    }
    const Cand top = heap.top();
    heap.pop();
    Node& node = nodes[top.index];
    if (!node.alive || node.version != top.version) {
      continue;
    }
    if (protect_ends && (top.index == 0 || top.index + 1 == n)) {
      continue;
    }

    const std::size_t prev = node.prev;
    const std::size_t next = node.next;
    if (prev == top.index || next == top.index || prev == next) {
      break;
    }
    nodes[prev].next = next;
    nodes[next].prev = prev;
    node.alive = false;
    --alive;

    auto push_update = [&](std::size_t idx) {
      if (!nodes[idx].alive) {
        return;
      }
      if (protect_ends && (idx == 0 || idx + 1 == n)) {
        return;
      }
      ++nodes[idx].version;
      recompute_area(nodes, idx);
      heap.push(Cand{nodes[idx].area, idx, nodes[idx].version});
    };
    push_update(prev);
    push_update(next);
  }

  std::vector<Point> kept;
  kept.reserve(alive);
  std::size_t i = 0;
  if (!nodes[0].alive) {
    for (std::size_t j = 1; j < n; ++j) {
      if (nodes[j].alive) {
        i = j;
        break;
      }
    }
  }
  const std::size_t start = i;
  do {
    kept.push_back(nodes[i].p);
    i = nodes[i].next;
  } while (i != start && kept.size() <= n);

  return close_if_needed(std::move(kept), was_closed);
}

void simplify_dataset(Dataset& dataset, int keep_divisor) {
  for (Country& country : dataset.countries) {
    for (Ring& ring : country.rings) {
      ring = simplify_ring(ring, keep_divisor);
    }
    for (Region& region : country.regions) {
      for (Ring& ring : region.rings) {
        ring = simplify_ring(ring, keep_divisor);
      }
    }
  }
}

Dataset load_lod(const std::string& data_dir, int level) {
  if (level < 0 || level > 2) {
    fail("load_lod level must be 0, 1, or 2 (got " + std::to_string(level) +
         ")");
  }
  std::string manifest = data_dir;
  if (!manifest.empty() && manifest.back() != '/' && manifest.back() != '\\') {
    manifest.push_back('/');
  }
  if (level == 0) {
    manifest += "manifest.gsgbm";
  } else {
    manifest += "lod" + std::to_string(level) + "/manifest.gsgbm";
  }
  return load_manifest(manifest);
}

std::size_t write_dataset_packs(const Dataset& dataset,
                                const std::string& out_dir,
                                std::size_t max_pack_bytes) {
  namespace fs = std::filesystem;
  const fs::path root(out_dir);
  const fs::path packs_dir = root / "packs";
  fs::create_directories(packs_dir);

  std::vector<const Country*> order;
  order.reserve(dataset.countries.size());
  for (const Country& c : dataset.countries) {
    order.push_back(&c);
  }
  std::sort(order.begin(), order.end(),
            [](const Country* a, const Country* b) { return a->iso < b->iso; });

  std::vector<std::string> pack_rels;
  std::vector<const Country*> batch;
  std::size_t batch_est = 0;
  auto flush = [&]() {
    if (batch.empty()) {
      return;
    }
    const auto bytes = build_pack(batch, dataset.coord_scale);
    char name[64];
    std::snprintf(name, sizeof(name), "borders_%03zu.gsgb", pack_rels.size());
    write_bytes(packs_dir / name, bytes);
    pack_rels.push_back(std::string("packs/") + name);
    batch.clear();
    batch_est = 0;
  };

  for (const Country* c : order) {
    const std::size_t est = estimate_country_bytes(*c);
    if (!batch.empty() && batch_est + est > max_pack_bytes) {
      flush();
    }
    batch.push_back(c);
    batch_est += est;
    if (batch_est > max_pack_bytes && batch.size() == 1) {
      flush();
    }
  }
  flush();

  std::uint32_t region_total = 0;
  for (const Country& c : dataset.countries) {
    region_total += static_cast<std::uint32_t>(c.regions.size());
  }

  const fs::path manifest_path = root / "manifest.gsgbm";
  std::ofstream man(manifest_path);
  if (!man) {
    fail("could not open " + manifest_path.string() + " for writing");
  }
  man << "GSGBMANIFEST 1\n";
  man << "snapshot " << dataset.snapshot << '\n';
  man << "coord_scale " << dataset.coord_scale << '\n';
  man << "countries " << dataset.countries.size() << '\n';
  man << "regions " << region_total << '\n';
  man << "packs " << pack_rels.size() << '\n';
  for (const std::string& rel : pack_rels) {
    man << "pack " << rel << '\n';
  }

  return pack_rels.size();
}

}  // namespace gsg::borders
