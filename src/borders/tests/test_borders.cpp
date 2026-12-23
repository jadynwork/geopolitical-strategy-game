#include "gsg/borders/borders.hpp"
#include "gsg/borders/lookup.hpp"

#include <chrono>
#include <cmath>
#include <exception>
#include <iostream>
#include <string>

#ifndef GSG_BORDERS_DATA_DIR
#error "GSG_BORDERS_DATA_DIR must be defined"
#endif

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

std::size_t total_rings(const gsg::borders::Country& c) {
  std::size_t n = c.rings.size();
  for (const auto& r : c.regions) {
    n += r.rings.size();
  }
  return n;
}

std::size_t total_points(const gsg::borders::Country& c) {
  std::size_t n = 0;
  for (const auto& ring : c.rings) {
    n += ring.points.size();
  }
  for (const auto& region : c.regions) {
    for (const auto& ring : region.rings) {
      n += ring.points.size();
    }
  }
  return n;
}

}  // namespace

int main() {
  const std::string data_dir = GSG_BORDERS_DATA_DIR;
  const std::string manifest = data_dir + "/manifest.gsgbm";

  try {
    const auto t_load0 = std::chrono::steady_clock::now();
    const auto dataset = gsg::borders::load_manifest(manifest);
    const auto t_load1 = std::chrono::steady_clock::now();
    const double load_seconds =
        std::chrono::duration<double>(t_load1 - t_load0).count();

    expect(!dataset.snapshot.empty(), "snapshot id recorded");
    expect(dataset.countries.size() == 233, "ADM0 country count is 233");

    std::size_t regions = 0;
    for (const auto& c : dataset.countries) {
      regions += c.regions.size();
    }
    expect(regions == 3409,
           "ADM1 region count is 3409 (after adm1_overrides and ne_adm1_overrides)");
    std::cout << "info: countries=" << dataset.countries.size()
              << " regions=" << regions
              << " snapshot=" << dataset.snapshot << '\n';
    std::cout << "info: load_manifest_seconds=" << load_seconds << '\n';

    const auto* usa = gsg::borders::find_country(dataset, "USA");
    expect(usa != nullptr, "USA present");
    if (usa) {
      expect(!usa->rings.empty(), "USA has ADM0 rings");
      expect(usa->regions.size() >= 1, "USA has at least one ADM1 region");
      expect(total_points(*usa) > 1000, "USA has substantial vertex data");
      expect(total_rings(*usa) >= 1, "USA ring tally");
      std::cout << "info: USA name=" << usa->name
                << " adm0_rings=" << usa->rings.size()
                << " adm1_regions=" << usa->regions.size()
                << " points=" << total_points(*usa) << '\n';
    }

    // File-error reporting: missing path should throw with useful text.
    bool threw = false;
    try {
      (void)gsg::borders::load_pack(data_dir + "/packs/does-not-exist.gsgb");
    } catch (const std::exception& ex) {
      threw = true;
      const std::string msg = ex.what();
      expect(msg.find("borders:") != std::string::npos,
             "error prefix present");
      expect(msg.find("could not open") != std::string::npos,
             "open failure message");
    }
    expect(threw, "missing pack throws");

    // --- Point-in-polygon lookup ---
    const gsg::borders::BorderIndex index(dataset);
    const auto& st = index.stats();
    std::cout << "info: index_build_seconds=" << st.build_seconds
              << " adm0_parts=" << st.adm0_parts
              << " adm1_parts=" << st.adm1_parts
              << " grid_cells=" << st.grid_cells
              << " grid_entries=" << st.grid_entries << '\n';
    expect(st.adm0_parts > 0, "index has ADM0 parts");
    expect(st.adm1_parts > 0, "index has ADM1 parts");

    // Contiguous US interior (Kansas / geographic-center-ish).
    {
      const auto hit = index.query(/*lat=*/39.0, /*lon=*/-98.0);
      expect(hit.found, "US interior found");
      expect(hit.iso == "USA", "US interior ISO");
      expect(hit.has_region, "US interior has ADM1");
      std::cout << "info: US interior region=" << hit.region_name << " ("
                << hit.region_id << ")\n";
    }

    // Seattle / Washington state.
    {
      const auto hit = index.query(/*lat=*/47.6062, /*lon=*/-122.3321);
      expect(hit.found, "Seattle found");
      expect(hit.iso == "USA", "Seattle in USA");
      expect(hit.has_region, "Seattle has ADM1");
      expect(hit.region_name.find("Washington") != std::string::npos,
             "Seattle in Washington");
      std::cout << "info: Seattle region=" << hit.region_name << " ("
                << hit.region_id << ")\n";
    }

    // ADM1 overrides: units the snapshot had merged under one label.
    {
      const struct {
        double lat;
        double lon;
        const char* iso;
        const char* region;
      } fixed[] = {
          {12.0, 41.0, "ETH", "Afar"},
          {6.5, 37.5, "ETH", "SNNPR"},
          {8.0, 34.5, "ETH", "Gambela"},
          {42.0, 21.43, "MKD", "Skopje"},
          {41.2, 21.4, "MKD", "Pelagonia"},
          {22.0, 93.5, "MMR", "Chin"},
          {19.3, 97.2, "MMR", "Kayah"},
          {11.2, -84.6, "NIC", "Rio San Juan"},
          // gbOpen ADM2 used where gbOpen ADM1 is a statistical grouping.
          {41.9, 12.5, "ITA", "Lazio"},
          {45.5, 9.2, "ITA", "Lombardia"},
          {37.98, 23.73, "GRC", "Attikis"},
          {40.41, 49.87, "AZE", "Baku City"},
          {31.53, 35.1, "PSE", "Hebron"},
          // Natural Earth admin-1 for HUN, NER, OMN, KGZ. Each capital is a
          // hole in the unit that surrounds it (Budapest in Pest, Niamey in
          // Tillaberi, Bishkek in Chuy), so these also check hole handling.
          {47.50, 19.08, "HUN", "Budapest"},
          {13.52, 2.11, "NER", "Niamey"},
          {23.59, 58.38, "OMN", "Muscat"},
          {42.88, 74.58, "KGZ", "Bishkek"},
          // Islands that run into the next cell of the index by a little.
          {17.661218, 38.025531, "SDN", "Red Sea"},
          {8.108952, 126.330026, "PHL", "Caraga"},
      };
      for (const auto& f : fixed) {
        const auto hit = index.query(f.lat, f.lon);
        expect(hit.found && hit.iso == f.iso && hit.has_region &&
                   hit.region_name == f.region,
               std::string(f.iso) + " point is in " + f.region + " (got " +
                   hit.region_name + ")");
      }
      const auto* eth = gsg::borders::find_country(dataset, "ETH");
      expect(eth != nullptr && eth->regions.size() == 11 && !eth->rings.empty(),
             "ETH has 11 ADM1 regions from the override and keeps ADM0 rings");
      const auto* ita = gsg::borders::find_country(dataset, "ITA");
      expect(ita != nullptr && ita->regions.size() == 20, "ITA has its 20 regions");
      const struct {
        const char* iso;
        std::size_t regions;
      } ne_counts[] = {{"HUN", 43}, {"NER", 8}, {"OMN", 11}, {"KGZ", 8}};
      for (const auto& c : ne_counts) {
        const auto* country = gsg::borders::find_country(dataset, c.iso);
        expect(country != nullptr && country->regions.size() == c.regions,
               std::string(c.iso) + " has " + std::to_string(c.regions) +
                   " Natural Earth ADM1 regions");
      }
    }

    // Open ocean (mid-Pacific).
    {
      const auto hit = index.query(/*lat=*/0.0, /*lon=*/-150.0);
      expect(!hit.found, "mid-Pacific is ocean (no country)");
    }

    // Near US–Canada border: just inside USA (North Dakota / Minnesota area).
    {
      const auto hit = index.query(/*lat=*/48.9, /*lon=*/-100.0);
      expect(hit.found, "near-border US point found");
      expect(hit.iso == "USA", "near-border point is USA");
    }

    // Antarctica sample (polar polygon with antimeridian edges).
    {
      const auto hit = index.query(/*lat=*/-80.0, /*lon=*/0.0);
      expect(hit.found, "Antarctica interior found");
      expect(hit.iso == "ATA", "Antarctica ISO");
    }

    // Timed batch of lookups (mix of land and ocean).
    const struct {
      double lat;
      double lon;
    } samples[] = {
        {39.0, -98.0},   {47.6062, -122.3321}, {0.0, -150.0},
        {48.9, -100.0},  {-80.0, 0.0},         {51.5, -0.12},
        {35.68, 139.76}, {-33.87, 151.21},     {0.0, 0.0},
        {64.0, -22.0},
    };
    constexpr int kRounds = 200;
    const auto t0 = std::chrono::steady_clock::now();
    volatile std::size_t sink = 0;
    for (int r = 0; r < kRounds; ++r) {
      for (const auto& s : samples) {
        const auto hit = index.query(s.lat, s.lon);
        sink += hit.found ? 1 : 0;
      }
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double total_s = std::chrono::duration<double>(t1 - t0).count();
    const double n = static_cast<double>(kRounds * std::size(samples));
    const double us_per = (total_s / n) * 1e6;
    std::cout << "info: lookup_batch_count=" << static_cast<long long>(n)
              << " total_seconds=" << total_s
              << " mean_microseconds=" << us_per
              << " sink=" << sink << '\n';
    expect(us_per < 50'000.0, "mean lookup under 50ms");

  } catch (const std::exception& ex) {
    std::cerr << "FAIL: exception while loading borders: " << ex.what() << '\n';
    return 1;
  }

  if (g_failed > 0) {
    std::cerr << g_failed << " assertion(s) failed\n";
    return 1;
  }
  std::cout << "all borders tests passed\n";
  return 0;
}
