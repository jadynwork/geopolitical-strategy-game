#include "gsg/borders/borders.hpp"
#include "gsg/borders/labels.hpp"
#include "gsg/borders/lookup.hpp"
#include "gsg/borders/neighbors.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <iostream>
#include <string>
#include <vector>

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
    expect(regions == 3243, "ADM1 region count is 3243");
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

    // --- Neighbor graph ---
    const auto neighbors =
        gsg::borders::NeighborGraph::load(data_dir + "/neighbors.txt");
    expect(neighbors.country_count() == 233, "neighbor graph ADM0 count");
    expect(neighbors.region_count() == 3243, "neighbor graph ADM1 count");
    expect(neighbors.country_edge_count() == 323, "ADM0 undirected edge count");
    expect(neighbors.region_edge_count() == 7503, "ADM1 undirected edge count");
    std::cout << "info: neighbor_edges adm0=" << neighbors.country_edge_count()
              << " adm1=" << neighbors.region_edge_count()
              << " cell_deg=" << neighbors.cell_degrees()
              << " min_shared=" << neighbors.min_shared_cells() << '\n';

    const auto usa_n = neighbors.country_neighbors("USA");
    expect(std::find(usa_n.begin(), usa_n.end(), "CAN") != usa_n.end(),
           "USA neighbors Canada");
    expect(std::find(usa_n.begin(), usa_n.end(), "MEX") != usa_n.end(),
           "USA neighbors Mexico");
    expect(std::is_sorted(usa_n.begin(), usa_n.end()),
           "USA neighbor list sorted");

    const auto isl_n = neighbors.country_neighbors("ISL");
    expect(isl_n.empty(), "Iceland has no land neighbors");

    // Kansas–Nebraska (known contiguous US ADM1 pair).
    constexpr const char* kKansasId = "70603926B64014601259366";
    constexpr const char* kNebraskaId = "70603926B73402293045483";
    const auto ks_n = neighbors.region_neighbors("USA", kKansasId);
    bool ks_has_ne = false;
    for (const auto& r : ks_n) {
      if (r.iso == "USA" && r.region_id == kNebraskaId) {
        ks_has_ne = true;
        break;
      }
    }
    expect(ks_has_ne, "Kansas neighbors Nebraska");

    // Washington–British Columbia (cross-border ADM1).
    constexpr const char* kWashingtonId = "70603926B98555229882405";
    constexpr const char* kBcId = "82249235B24619009834807";
    const auto wa_n = neighbors.region_neighbors("USA", kWashingtonId);
    bool wa_has_bc = false;
    for (const auto& r : wa_n) {
      if (r.iso == "CAN" && r.region_id == kBcId) {
        wa_has_bc = true;
        break;
      }
    }
    expect(wa_has_bc, "Washington neighbors British Columbia");

    // --- Label points (interior anchors) ---
    const auto labels =
        gsg::borders::LabelIndex::load(data_dir + "/labels.txt");
    expect(labels.country_count() == 233, "label ADM0 count");
    expect(labels.region_count() == 3243, "label ADM1 count");

    auto check_country_label = [&](const char* iso) {
      const auto* pt = labels.country_label(iso);
      expect(pt != nullptr, std::string(iso) + " label present");
      if (!pt) {
        return;
      }
      const auto hit = index.query(pt->lat, pt->lon);
      expect(hit.found, std::string(iso) + " label inside some country");
      expect(hit.iso == iso, std::string(iso) + " label inside that country");
      std::cout << "info: " << iso << " label lat=" << pt->lat
                << " lon=" << pt->lon << '\n';
    };
    check_country_label("USA");
    check_country_label("CAN");
    check_country_label("FRA");
    check_country_label("ISL");

    // Washington state label must resolve to USA / Washington via lookup.
    {
      constexpr const char* kWashingtonId = "70603926B98555229882405";
      const auto* pt = labels.region_label("USA", kWashingtonId);
      expect(pt != nullptr, "Washington label present");
      if (pt) {
        const auto hit = index.query(pt->lat, pt->lon);
        expect(hit.found && hit.iso == "USA", "Washington label in USA");
        expect(hit.has_region, "Washington label has ADM1");
        expect(hit.region_id == kWashingtonId ||
                   hit.region_name.find("Washington") != std::string::npos,
               "Washington label inside Washington");
        std::cout << "info: Washington label lat=" << pt->lat
                  << " lon=" << pt->lon << " region=" << hit.region_name
                  << '\n';
      }
    }

    // Kansas label.
    {
      constexpr const char* kKansasId = "70603926B64014601259366";
      const auto* pt = labels.region_label("USA", kKansasId);
      expect(pt != nullptr, "Kansas label present");
      if (pt) {
        const auto hit = index.query(pt->lat, pt->lon);
        expect(hit.found && hit.iso == "USA", "Kansas label in USA");
        expect(hit.has_region && (hit.region_id == kKansasId ||
                                  hit.region_name.find("Kansas") !=
                                      std::string::npos),
               "Kansas label inside Kansas");
      }
    }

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
