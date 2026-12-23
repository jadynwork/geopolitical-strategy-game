#include "gsg/terrain/admin.hpp"
#include "gsg/terrain/dds.hpp"
#include "gsg/terrain/features.hpp"
#include "gsg/terrain/props.hpp"
#include "gsg/terrain/synth.hpp"
#include "gsg/terrain/terrain.hpp"

#include <cmath>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failed = 0;

void expect(bool cond, const std::string& label) {
  if (!cond) {
    std::cerr << "FAIL: " << label << '\n';
    ++g_failed;
  } else {
    std::cout << "ok: " << label << '\n';
  }
}

void put32(std::vector<std::uint8_t>& v, std::size_t at, std::uint32_t x) {
  for (int i = 0; i < 4; ++i) {
    v[at + i] = static_cast<std::uint8_t>((x >> (8 * i)) & 255u);
  }
}

std::vector<std::uint8_t> dds_header(int w, int h, int mips, std::uint32_t fmt) {
  std::vector<std::uint8_t> v(148, 0);
  std::memcpy(v.data(), "DDS ", 4);
  put32(v, 4, 124);
  put32(v, 12, static_cast<std::uint32_t>(h));
  put32(v, 16, static_cast<std::uint32_t>(w));
  put32(v, 28, static_cast<std::uint32_t>(mips));
  std::memcpy(v.data() + 4 + 72 + 8, "DX10", 4);
  put32(v, 128, fmt);
  return v;
}

void test_parse_and_bc4() {
  // 8x4 BC4: two blocks. Block 0 constant 200 (e0 == e1), block 1 ramps.
  auto f = dds_header(8, 4, 1, 80);
  const std::uint8_t b0[8] = {200, 200, 0, 0, 0, 0, 0, 0};
  // e0=255, e1=0, every index 1 -> value 0.
  std::uint8_t b1[8] = {255, 0, 0, 0, 0, 0, 0, 0};
  std::uint64_t bits = 0;
  for (int i = 0; i < 16; ++i) {
    bits |= 1ull << (3 * i);
  }
  for (int k = 0; k < 6; ++k) {
    b1[2 + k] = static_cast<std::uint8_t>((bits >> (8 * k)) & 255u);
  }
  f.insert(f.end(), b0, b0 + 8);
  f.insert(f.end(), b1, b1 + 8);
  gsg::terrain::Texture tex;
  std::string err;
  expect(gsg::terrain::parse_dds(f, tex, err), "parse BC4 dds");
  expect(tex.width == 8 && tex.height == 4 && tex.mips.size() == 1, "dds size");
  std::vector<std::uint8_t> out;
  expect(gsg::terrain::decode_bc_channel(tex, 0, out), "decode BC4");
  expect(out.size() == 32 && out[0] == 200 && out[4] == 0, "BC4 values");

  auto bad = f;
  bad.resize(bad.size() - 4);
  expect(!gsg::terrain::parse_dds(bad, tex, err), "truncated dds rejected");
}

void test_elevation_code() {
  using gsg::terrain::decode_elevation;
  expect(std::abs(decode_elevation(128.f)) < 1e-3f, "code 128 is sea level");
  expect(std::abs(decode_elevation(255.f) - 8850.f) < 1.f, "code 255 is 8850 m");
  expect(std::abs(decode_elevation(0.f) + 11000.f) < 1.f, "code 0 is -11000 m");
  expect(decode_elevation(100.f) < 0.f, "codes below 128 are under sea");
}

void test_sectors() {
  gsg::terrain::Theater t;
  t.id = "test";
  t.center = {16.27, -0.04};
  t.west = -0.26;
  t.east = 0.18;
  t.south = 16.05;
  t.north = 16.49;
  const auto s = gsg::terrain::make_sectors(t, 5, 4);
  expect(s.size() == 20, "5x4 sectors");
  expect(s.front().name == "A-1" && s.back().name == "E-4", "sector names");
  int hits = 0;
  for (const auto& sec : s) {
    const int i = gsg::terrain::sector_at(s, sec.label.lat, sec.label.lon);
    hits += (i >= 0 && s[static_cast<std::size_t>(i)].name == sec.name) ? 1 : 0;
  }
  expect(hits == 20, "each sector contains its own label point");
  expect(gsg::terrain::sector_at(s, 16.27, -0.04) >= 0, "theater centre is in a sector");
  expect(gsg::terrain::sector_at(s, 16.06, -0.25) < 0, "pack corner is outside the sectors");
  const auto again = gsg::terrain::make_sectors(t, 5, 4);
  expect(again[7].ring.size() == s[7].ring.size() &&
             again[7].ring[0].lat == s[7].ring[0].lat,
         "sectors are deterministic");
}

void test_repo_data() {
  gsg::terrain::TerrainSet set;
  std::string err;
  if (!set.load(GSG_TERRAIN_DATA_DIR, err)) {
    expect(false, "load data/terrain: " + err);
    return;
  }
  expect(set.world_color().width == 8192, "world colour 8192 wide");
  expect(set.world_terrain().width == 8192, "world terrain 8192 wide");
  expect(set.height_m(27.99, 86.93) > 6000.f, "Everest area is high");
  expect(set.height_m(11.35, 142.2) < -6000.f, "Mariana trench is deep");
  expect(set.water(0.0, -30.0) > 0.9f, "mid Atlantic is water");
  expect(set.water(0.0, 22.0) < 0.1f, "Congo basin is land");
  const auto* gao = set.theater_at(16.27, -0.04);
  expect(gao != nullptr && gao->id == "gao", "Gao theater loaded");
  if (gao) {
    const float h = gao->height_m(16.27, -0.04);
    expect(h > 200.f && h < 400.f, "Gao ground about 250-300 m");
    expect(gao->sectors.size() == 20, "Gao has 20 sectors");
  }
  expect(set.nearest_theater(16.5, 0.2, 2.0) == gao, "nearest theater finds Gao");
  expect(set.displacement_units(0.0, -30.0, 3.f) == 0.f, "sea is not lifted");
}

void test_cells() {
  using gsg::terrain::theater_cell;
  const auto a = theater_cell(16.27, -0.04);
  const auto b = theater_cell(16.27, -0.04);
  expect(a.id == b.id && a.center.lat == b.center.lat, "cells are stable");
  expect(a.south < 16.27 && a.north > 16.27 && a.west < -0.04 && a.east > -0.04,
         "cell pack contains the point");
  // Plates (central third) of neighbouring cells meet edge to edge.
  const double plate_n = a.north - (a.north - a.south) / 6.0;
  const auto up = theater_cell(plate_n + 1e-6, a.center.lon);
  expect(up.row == a.row + 1, "next row starts at the plate edge");
  const auto far = theater_cell(16.27, 179.999);
  const auto wrap = theater_cell(16.27, -180.0);
  expect(far.col != wrap.col && wrap.col == 0, "columns wrap at the dateline");
}

void test_synth() {
  gsg::terrain::TerrainSet set;
  std::string err;
  if (!set.load(GSG_TERRAIN_DATA_DIR, err)) {
    expect(false, "load repo terrain for synth: " + err);
    return;
  }
  gsg::terrain::FeatureSet features;
  expect(features.load(std::string(GSG_TERRAIN_DATA_DIR) + "/world/features.bin", err),
         "features.bin loads");
  std::vector<std::uint32_t> ids;
  features.query(-0.3, 16.0, 0.2, 16.5, ids);
  bool niger = false;
  bool gao_town = false;
  for (auto id : ids) {
    const auto& f = features.at(id);
    niger = niger || (f.kind == gsg::terrain::FeatureKind::River && f.name == "Niger");
    gao_town = gao_town || (f.kind == gsg::terrain::FeatureKind::Town && f.name == "Gao");
  }
  expect(niger, "Niger river near Gao");
  expect(gao_town, "Gao town point");

  gsg::terrain::SynthOptions opt;
  opt.color_px = 256;
  opt.height_px = 128;
  const auto cell = gsg::terrain::theater_cell(31.6, 65.7);
  const auto t = gsg::terrain::synthesize_theater(set, &features, cell, opt);
  expect(t.synthetic && t.id == cell.id, "synth theater id");
  expect(t.color.width == 256 && t.color.format == gsg::terrain::TexFormat::Rgba8 &&
             t.color.mips.size() == 9,
         "synth colour 256 RGBA8 with mips");
  expect(t.height.width == 128 && t.height.format == gsg::terrain::TexFormat::R16,
         "synth height 128 R16");
  const float h = t.height_m(31.6, 65.7);
  expect(h > 700.f && h < 1400.f, "Kandahar ground about 1000 m");
  expect(t.sectors.size() == 20, "synth theater has 20 sectors");
  bool kandahar = false;
  for (const auto& s : t.sectors) {
    kandahar = kandahar || s.subtitle == "Kandahar";
    expect(!s.subtitle.empty(), "sector " + s.name + " has a subtitle");
  }
  expect(kandahar, "a sector is named after Kandahar");
  const auto again = gsg::terrain::synthesize_theater(set, &features, cell, opt);
  expect(again.color.bytes == t.color.bytes, "synthesis is deterministic");
  expect(gsg::terrain::cell_land_fraction(set, gsg::terrain::theater_cell(0.0, -30.0)) < 0.05f,
         "mid Atlantic cell is sea");
}

}  // namespace

void test_admin_fit() {
  using gsg::terrain::LatLon;
  gsg::terrain::Theater t;
  t.west = 0.0;
  t.south = 0.0;
  t.east = 3.0;
  t.north = 3.0;
  t.center = {1.5, 1.5};
  t.id = "test";
  t.sectors = gsg::terrain::make_sectors(t, 5, 4);
  const std::size_t before = t.sectors.size();
  // Two provinces split the frame along lon 1.5; a third lies far away.
  gsg::terrain::AdminSet admin;
  admin.add("West", "AAA", {{{-1, -1}, {-1, 1.5}, {4, 1.5}, {4, -1}}});
  admin.add("East", "AAA", {{{-1, 1.5}, {-1, 4}, {4, 4}, {4, 1.5}}});
  admin.add("Far", "BBB", {{{40, 40}, {40, 41}, {41, 41}, {41, 40}}});
  admin.finish();
  gsg::terrain::fit_sectors_to_admin(t, admin);
  int west_n = 0;
  int east_n = 0;
  for (const auto& sec : t.sectors) {
    (sec.label.lon < 1.5 ? west_n : east_n) += 1;
  }
  expect(west_n >= 2 && east_n >= 2 && t.sectors.size() + 2 >= before,
         "each province is split into its own sectors");
  bool crosses = false;
  for (const auto& sec : t.sectors) {
    bool west = false;
    bool east = false;
    for (const LatLon& p : sec.ring) {
      west = west || p.lon < 1.5 - 1e-6;
      east = east || p.lon > 1.5 + 1e-6;
    }
    crosses = crosses || (west && east);
  }
  expect(!crosses, "no sector crosses the province line");
  expect(t.areas.size() == 2, "both provinces are named on the map");
  expect(!t.admin_edges.empty(), "province border drawn across the frame");
}


// The ground around the camera in the region view: land, sea and the outlines
// as lines.
void test_land_patch() {
  using namespace gsg::terrain;
  // A square province in a box of 10 degrees and 100 pixels, and off its coast
  // an islet smaller than one of them.
  AdminSet admin;
  admin.add("Square", "AAA", {{{2, 2}, {2, 6}, {6, 6}, {6, 2}}});
  admin.add("Islet", "AAA", {{{8.01, 8.01}, {8.01, 8.04}, {8.04, 8.04}}});
  admin.finish();
  const auto patch = make_land_patch(TerrainSet{}, admin, 0, 0, 10, 10, 100);
  const auto land = [&patch](double lat, double lon) {
    const auto row = static_cast<std::size_t>((10 - lat) * 10);
    const auto col = static_cast<std::size_t>(lon * 10);
    return patch.rgba[(row * 100 + col) * 4] > 128;
  };
  expect(land(4, 4) && land(2.2, 5.8), "land patch: the province is land");
  expect(!land(1, 4) && !land(4, 7) && !land(9, 1), "land patch: the rest is sea");
  bool lines = true;
  for (const auto& [from, to] : patch.edges) {
    lines = lines && (from.lat != to.lat || from.lon != to.lon);
  }
  expect(patch.edges.size() == 4 && lines,
         "land patch: a line for every side of the province, none for the islet");
}

// Map props (fix log item 21): houses only inside towns, crowns on dark
// green spots, nothing on smooth desert or water.
void test_props() {
  using namespace gsg::terrain;
  constexpr int n = 512;
  // 6 km square near Gao: ~12 m pixels.
  const double south = 16.20, north = 16.254, west = -0.08, east = -0.0238;
  std::vector<std::uint8_t> rgb(static_cast<std::size_t>(n) * n * 3);
  std::uint32_t h = 12345u;
  const auto rnd = [&h] {
    h = h * 1664525u + 1013904223u;
    return static_cast<int>(h >> 24);
  };
  for (int y = 0; y < n; ++y) {
    for (int x = 0; x < n; ++x) {
      std::uint8_t* p = &rgb[(static_cast<std::size_t>(y) * n + x) * 3];
      if (x < n / 2) {
        // West half: a town, grey-beige roofs and yards with sharp texture.
        const int v = 150 + rnd() % 90;
        p[0] = static_cast<std::uint8_t>(v);
        p[1] = static_cast<std::uint8_t>(v * 0.86);
        p[2] = static_cast<std::uint8_t>(v * 0.72);
      } else if (y < n / 2) {
        // North-east: smooth orange desert.
        p[0] = 230; p[1] = 160; p[2] = 95;
      } else {
        // South-east: a meadow with a dark crown every 8 pixels.
        const bool crown = (x % 8 == 4) && (y % 8 == 4);
        p[0] = crown ? 40 : 150;
        p[1] = crown ? 75 : 172;
        p[2] = crown ? 35 : 105;
      }
    }
  }
  FeatureSet features;
  Feature town;
  town.kind = FeatureKind::Town;
  town.klass = 6;
  town.name = "Testville";
  town.lon = {west + (east - west) * 0.25};
  town.lat = {0.5 * (south + north)};
  town.west = town.east = town.lon[0];
  town.south = town.north = town.lat[0];
  features.add(town);
  features.index();
  constexpr int mask_w = 128;
  const auto settled = settlement_mask(features, west, south, east, north, mask_w);
  expect(settled[64 * mask_w + 32] > 0.9f, "props: town centre is settled");
  expect(settled[64 * mask_w + 120] < 0.05f, "props: far east is not settled");

  const auto props =
      scatter_props_rgb(rgb.data(), n, n, west, south, east, north, settled, mask_w, 7u);
  std::size_t houses = 0, houses_east = 0, trees = 0, trees_desert = 0;
  bool buildings_first = true;
  bool seen_tree = false;
  bool heights_ok = true;
  const double mid_lon = 0.5 * (west + east);
  const double mid_lat = 0.5 * (south + north);
  for (const Prop& p : props) {
    if (p.kind == PropKind::Building) {
      ++houses;
      // (a house may sit on the first desert pixel past the town's edge)
      houses_east += p.lon > mid_lon + 0.001 ? 1 : 0;
      buildings_first = buildings_first && !seen_tree;
      heights_ok = heights_ok && p.height_m > 2.f && p.height_m < 30.f;
    } else {
      seen_tree = true;
      ++trees;
      trees_desert += (p.lon > mid_lon && p.lat > mid_lat) ? 1 : 0;
    }
  }
  expect(houses > 200, "props: the town gets houses (" + std::to_string(houses) + ")");
  expect(houses_east == 0, "props: no houses outside the town");
  expect(trees > 300, "props: crowns become trees (" + std::to_string(trees) + ")");
  expect(trees_desert == 0, "props: no trees on smooth desert");
  expect(buildings_first, "props: buildings come before trees");
  expect(heights_ok, "props: house heights 2-30 m");
  const auto again =
      scatter_props_rgb(rgb.data(), n, n, west, south, east, north, settled, mask_w, 7u);
  expect(again.size() == props.size() && !again.empty() && again[0].lat == props[0].lat,
         "props: same every run");
  const auto no_mask = scatter_props_rgb(rgb.data(), n, n, west, south, east, north, {}, 0, 7u);
  std::size_t no_mask_houses = 0;
  for (const Prop& p : no_mask) no_mask_houses += p.kind == PropKind::Building ? 1 : 0;
  expect(no_mask_houses == 0, "props: no town data, no houses");
}

int main() {
  test_props();
  test_cells();
  test_admin_fit();
  test_land_patch();
  test_synth();
  test_parse_and_bc4();
  test_elevation_code();
  test_sectors();
  test_repo_data();
  if (g_failed) {
    std::cerr << g_failed << " terrain test(s) failed\n";
    return 1;
  }
  std::cout << "all terrain tests passed\n";
  return 0;
}
