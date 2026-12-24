#include "gsg/game/map_places.hpp"

#include "gsg/globe/thin_outline.hpp"

#include <fstream>
#include <iterator>
#include <utility>

namespace gsg::game {
namespace {

/// The simulation's region id by the border data's id.
[[nodiscard]] std::unordered_map<std::string, std::string>
load_region_ids(const std::filesystem::path& members_csv) {
  std::unordered_map<std::string, std::string> ids;
  std::ifstream in(members_csv);
  std::string line;
  std::getline(in, line); // iso3,region_id,adm1_id,...
  while (std::getline(in, line)) {
    const auto country_end = line.find(',');
    if (country_end == std::string::npos) continue;
    const auto region_end = line.find(',', country_end + 1);
    if (region_end == std::string::npos) continue;
    const auto adm1_end = line.find(',', region_end + 1);
    std::string region = line.substr(country_end + 1, region_end - country_end - 1);
    std::string adm1 = line.substr(region_end + 1, adm1_end - region_end - 1);
    if (!region.empty() && !adm1.empty()) ids.emplace(std::move(adm1), std::move(region));
  }
  return ids;
}

/// The rings as the map draws them. Leaves `rings` empty.
[[nodiscard]] std::vector<globe::LatLonRing> take_outline(std::vector<borders::Ring>& rings) {
  std::vector<globe::LatLonRing> outline;
  outline.reserve(rings.size());
  for (auto& ring : rings) {
    const auto points = std::exchange(ring.points, {});
    auto& out = outline.emplace_back().points;
    out.reserve(points.size());
    for (const auto& p : points) {
      out.push_back({static_cast<float>(p.lat), static_cast<float>(p.lon)});
    }
  }
  rings = {};
  return outline;
}

} // namespace

MapPlaces::MapPlaces(borders::Dataset dataset, const std::filesystem::path& members_csv) {
  const auto region_ids = load_region_ids(members_csv);
  for (auto& country : dataset.countries) {
    countries_.emplace(country.iso, take_outline(country.rings));
    country_names_.emplace(country.iso, country.name);
    for (auto& region : country.regions) {
      const auto known = region_ids.find(region.id);
      const std::string& id = known != region_ids.end() ? known->second : region.id;
      auto outline = take_outline(region.rings);
      const auto [it, added] = regions_.try_emplace(id, std::move(outline));
      if (added) {
        region_names_.emplace(id, Region{region.name, country.iso});
        continue;
      }
      // Another part of a region, which goes by the name of the larger one. The
      // border between the two goes.
      auto& whole = it->second;
      if (globe::count_points(outline) > globe::count_points(whole)) {
        region_names_.at(id).name = region.name;
      }
      std::move(outline.begin(), outline.end(), std::back_inserter(whole));
      if (auto joined = globe::dissolve_shared_edges(whole); !joined.empty()) {
        whole = std::move(joined);
      }
    }
  }
  country_index_.emplace(countries_);
  region_index_.emplace(regions_);
}

borders::LookupResult MapPlaces::at(double latitude_deg, double longitude_deg) const {
  borders::LookupResult place;
  const auto countries = country_index_->at(latitude_deg, longitude_deg);
  if (countries.empty()) return place;
  place.found = true;
  place.iso = countries.front();
  place.country_name = country_names_.at(place.iso);
  // Neighbours' outlines come from separate surveys and can overlap, so a
  // region only counts in its own country.
  for (const auto id : region_index_->at(latitude_deg, longitude_deg)) {
    const auto& [region_id, region] = *region_names_.find(std::string(id));
    if (region.country != place.iso) continue;
    place.has_region = true;
    place.region_id = region_id;
    place.region_name = region.name;
    break;
  }
  return place;
}

MapPlaces::Pick MapPlaces::pick(double latitude_deg, double longitude_deg, double pixel_km) const {
  Pick out{at(latitude_deg, longitude_deg), latitude_deg, longitude_deg};
  if (out.place.found) return out;
  // Any more, and water between many islands could not be clicked. At the zoom
  // a game starts with, this leaves 9 in 10 points of the Caribbean and nearly
  // all of the Aegean and the seas of Indonesia as water.
  constexpr double k_reach_px = 5.0;
  constexpr double k_too_small_px = 1.5;
  const double reach_km = k_reach_px * pixel_km;
  const double size_km = k_too_small_px * pixel_km;
  auto island = region_index_->small_near(latitude_deg, longitude_deg, reach_km, size_km);
  if (island) {
    const auto& [region_id, region] = *region_names_.find(std::string(island->id));
    out.place.has_region = true;
    out.place.region_id = region_id;
    out.place.region_name = region.name;
    out.place.iso = region.country;
  } else if (island = country_index_->small_near(latitude_deg, longitude_deg, reach_km, size_km);
             island) {
    out.place.iso = std::string(island->id);
  } else {
    return out;
  }
  out.place.found = true;
  out.place.country_name = country_names_.at(out.place.iso);
  out.latitude_deg = island->latitude_deg;
  out.longitude_deg = island->longitude_deg;
  return out;
}

} // namespace gsg::game
