// The countries and regions on the map, on a made-up world and on the real one.
#include "gsg/game/map_places.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using gsg::borders::LookupResult;
using gsg::game::MapPlaces;

namespace {

int g_failed = 0;

void expect(bool ok, std::string_view what) {
  if (!ok) {
    std::cerr << "FAIL: " << what << '\n';
    ++g_failed;
  }
}

gsg::borders::Ring box(double south, double west, double north, double east) {
  return {{{west, south}, {east, south}, {east, north}, {west, north}, {west, south}}};
}

void test_made_up_world() {
  const auto members = std::filesystem::temp_directory_path() / "gsg_test_region_members.csv";
  std::ofstream(members) << "iso3,region_id,adm1_id,adm1_name,area_km2,pop_weight\n"
                            "AAA,AAA_north,1,Strip,1.0,1.0\n"
                            "AAA,AAA_north,2,North,9.0,1.0\n"
                            "BBB,BBB_all,4,All of B,9.0,1.0\n";
  gsg::borders::Dataset world;
  auto& a = world.countries.emplace_back();
  a.iso = "AAA";
  a.name = "A-land";
  a.rings = {box(0, 0, 9, 9)};
  auto north = box(5, 0, 9, 9);
  north.points.insert(north.points.begin() + 1, {4.5, 5.0});
  a.regions = {{"1", "Strip", {box(4, 0, 5, 9)}},
               {"2", "North", {north}},
               {"3", "South", {box(0, 0, 4, 9)}}};
  auto& b = world.countries.emplace_back();
  b.iso = "BBB";
  b.name = "B-land";
  b.rings = {box(0, 9, 9, 12)};
  // Its region runs a little way into the other country.
  b.regions = {{"4", "All of B", {box(0, 8.5, 9, 12)}}};
  auto& c = world.countries.emplace_back();
  c.iso = "CCC";
  c.name = "C-island";
  c.rings = {box(20, 20, 21, 21)};

  const MapPlaces places(std::move(world), members);
  std::filesystem::remove(members);

  expect(places.countries().size() == 3 && places.regions().size() == 3,
         "three countries, and three regions once two parts are joined");
  expect(places.regions().at("AAA_north").size() == 1, "no border is left between the parts");
  const auto in_north = places.at(7, 4);
  expect(in_north.found && in_north.iso == "AAA" && in_north.country_name == "A-land" &&
             in_north.has_region && in_north.region_id == "AAA_north" &&
             in_north.region_name == "North",
         "a point is in its country and in the simulation's region");
  expect(places.at(4.5, 4).region_id == "AAA_north", "so is one in the region's other part");
  const auto in_south = places.at(2, 4);
  expect(in_south.region_id == "3" && in_south.region_name == "South",
         "a region that the simulation does not have keeps its own id");
  const auto by_border = places.at(2, 8.8);
  expect(by_border.iso == "AAA" && by_border.region_id == "3",
         "a region that runs over the border does not count there");
  const auto on_island = places.at(20.5, 20.5);
  expect(on_island.found && on_island.iso == "CCC" && !on_island.has_region &&
             on_island.region_id.empty(),
         "a country without regions");
  const auto at_sea = places.at(-20, 4);
  expect(!at_sea.found && at_sea.iso.empty() && !at_sea.has_region, "the sea");
}

bool same_place(const LookupResult& a, const LookupResult& b) {
  return a.iso == b.iso && a.country_name == b.country_name && a.region_name == b.region_name;
}

/// Whether the place changes within about 3 m, where rounding decides.
bool by_a_border(const MapPlaces& places, double lat, double lon) {
  const auto here = places.at(lat, lon);
  for (int i = 0; i < 8; ++i) {
    const double way = i * 0.785398;
    if (!same_place(here, places.at(lat + 3e-5 * std::sin(way),
                                    lon + 3e-5 * std::cos(way) / std::cos(lat / 57.29577951)))) {
      return true;
    }
  }
  return false;
}

void test_real_world() {
  const std::string data = GSG_DATA_ROOT_DIR;
  auto dataset = gsg::borders::load_manifest(data + "/borders/manifest.gsgbm");
  // Points all over the world, and some within 200 m of a country's outline.
  struct Asked {
    double lat;
    double lon;
    LookupResult raw;
  };
  std::vector<Asked> asked;
  std::size_t country_rings = 0;
  {
    std::mt19937 rng(5);
    // Not a standard distribution: those give other points on other compilers.
    const auto random = [&rng] { return rng() / 2'147'483'648.0 - 1.0; }; // -1 to 1
    for (int i = 0; i < 4'000; ++i) {
      asked.push_back({std::asin(random()) * 57.29577951, random() * 180.0, {}});
    }
    for (const auto& country : dataset.countries) {
      country_rings += country.rings.size();
      for (int i = 0; i < 8; ++i) {
        const auto& ring = country.rings[rng() % country.rings.size()].points;
        const auto& p = ring[rng() % ring.size()];
        asked.push_back({p.lat + random() * 0.002, p.lon + random() * 0.002, {}});
      }
    }
    const gsg::borders::BorderIndex index(dataset);
    for (auto& a : asked) a.raw = index.query(a.lat, a.lon);
  }
  const MapPlaces places(std::move(dataset),
                         data + "/world/roster/observed/region_members.csv");

  int on_land = 0;
  int differ = 0;
  for (const auto& a : asked) {
    const auto now = places.at(a.lat, a.lon);
    on_land += now.found ? 1 : 0;
    // Egypt and Saudi Arabia both have Tiran and Sanafir, with the same outline.
    const bool in_both = a.lat > 27.9 && a.lat < 28.05 && a.lon > 34.4 && a.lon < 34.8;
    if (same_place(now, a.raw) || in_both || by_a_border(places, a.lat, a.lon)) continue;
    std::cerr << "at " << a.lat << ", " << a.lon << ": " << now.iso << " " << now.region_name
              << ", but the border data says " << a.raw.iso << " " << a.raw.region_name << '\n';
    ++differ;
  }
  std::cout << "info: " << asked.size() << " points, " << on_land << " on land\n";
  expect(on_land > 1'500, "many of the points are on land");
  expect(differ == 0, "every point is where the border data has it");

  expect(places.countries().size() == 233, "every country has an outline");
  std::size_t rings = 0;
  for (const auto& [iso, outline] : places.countries()) rings += outline.size();
  expect(rings == country_rings, "with all of its rings");
  const auto ottawa = places.at(45.4, -75.7);
  expect(ottawa.iso == "CAN" && ottawa.region_id == "CAN_ontario" &&
             places.regions().contains("CAN_ontario"),
         "Ottawa is in the simulation's Ontario");
  // Two regions of the border data. The other one, Cunene, is a sliver.
  const auto omusati = places.at(-18.4, 14.8);
  expect(omusati.region_id == "NAM_omusati" && omusati.region_name == "Omusati",
         "a joined region goes by the name of its larger part");
  const auto pristina = places.at(42.66, 21.16);
  expect(pristina.iso == "XKX" && pristina.has_region &&
             places.regions().contains(pristina.region_id),
         "a region that the simulation does not have still has an outline");

  // Where a game starts, a pixel is some 11 km wide, and so is Saint Kitts.
  constexpr double k_pixel_km = 11.0;
  const auto beside = places.pick(17.1, -63.0, k_pixel_km);
  expect(!places.at(17.1, -63.0).found && beside.place.iso == "KNA" && beside.place.has_region &&
             beside.place.country_name == places.at(17.35, -62.78).country_name,
         "a click beside Saint Kitts is one on it: " + beside.place.iso);
  expect(std::abs(beside.latitude_deg - 17.25) < 0.3 && std::abs(beside.longitude_deg + 62.75) < 0.3,
         "and the spot moves onto it");
  expect(!places.pick(17.1, -63.0, 0.5).place.found, "close up, water is water");
  expect(!places.pick(30.0, -45.0, k_pixel_km).place.found, "the open ocean stays empty");
  std::set<std::string> parishes;
  for (double lat = 16.9; lat < 17.7; lat += 0.05) {
    for (double lon = -63.2; lon < -62.2; lon += 0.05) {
      if (const auto hit = places.pick(lat, lon, k_pixel_km); hit.place.iso == "KNA") {
        parishes.insert(hit.place.region_id);
      }
    }
  }
  std::cout << "info: " << parishes.size() << " of 14 regions of Saint Kitts and Nevis picked\n";
  expect(parishes.size() >= 12, "nearly every region of Saint Kitts and Nevis can be clicked");
  // Water between many islands still is water nearly everywhere.
  struct Sea {
    const char* name;
    double south, north, west, east;
    double most; // of its water that may pick an island
  };
  for (const Sea& sea : {Sea{"the Caribbean", 10.0, 27.0, -86.0, -59.0, 0.12},
                         Sea{"the seas of Indonesia", -11.0, 7.0, 95.0, 141.0, 0.02},
                         Sea{"the Aegean", 35.0, 41.0, 22.5, 28.0, 0.02}}) {
    int water = 0;
    int islands = 0;
    for (double lat = sea.south; lat < sea.north; lat += (sea.north - sea.south) / 60.0) {
      for (double lon = sea.west; lon < sea.east; lon += (sea.east - sea.west) / 60.0) {
        if (places.at(lat, lon).found) continue;
        ++water;
        islands += places.pick(lat, lon, k_pixel_km).place.found ? 1 : 0;
      }
    }
    const double share = static_cast<double>(islands) / std::max(1, water);
    std::cout << "info: " << sea.name << ": " << std::lround(100.0 * share)
              << "% of the water picks an island\n";
    expect(water > 500 && share <= sea.most, "a click on water there clears the selection");
  }
  const auto inland = places.pick(45.4, -75.7, k_pixel_km);
  expect(inland.place.region_id == "CAN_ontario" && inland.latitude_deg == 45.4,
         "a hit on land stays where it is");
}

} // namespace

int main() {
  test_made_up_world();
  test_real_world();
  if (g_failed != 0) {
    std::cerr << g_failed << " check(s) failed\n";
    return 1;
  }
  std::cout << "map places: all checks passed\n";
  return 0;
}
