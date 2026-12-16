#include "gsg/borders/borders.hpp"
#include "gsg/borders/caps.hpp"
#include "gsg/borders/labels.hpp"
#include "gsg/borders/lod.hpp"
#include "gsg/borders/lookup.hpp"
#include "gsg/borders/neighbors.hpp"
#include "gsg/borders/country_segments.hpp"
#include "gsg/borders/fill_mesh.hpp"
#include "gsg/borders/region_segments.hpp"
#include "gsg/borders/segment_sides.hpp"
#include "gsg/borders/segments.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <exception>
#include <iostream>
#include <set>
#include <string>
#include <utility>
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

    // --- LOD packs (coarser draw levels; full packs unchanged) ---
    auto dataset_points = [](const gsg::borders::Dataset& ds) {
      std::size_t n = 0;
      for (const auto& c : ds.countries) {
        n += total_points(c);
      }
      return n;
    };
    auto all_rings_closed = [](const gsg::borders::Dataset& ds) {
      auto closed = [](const gsg::borders::Ring& ring) {
        if (ring.points.size() < 2) {
          return false;
        }
        const auto& a = ring.points.front();
        const auto& b = ring.points.back();
        return std::fabs(a.lon - b.lon) <= 1e-12 &&
               std::fabs(a.lat - b.lat) <= 1e-12;
      };
      for (const auto& c : ds.countries) {
        for (const auto& ring : c.rings) {
          if (!closed(ring)) {
            return false;
          }
        }
        for (const auto& region : c.regions) {
          for (const auto& ring : region.rings) {
            if (!closed(ring)) {
              return false;
            }
          }
        }
      }
      return true;
    };
    auto has_washington = [](const gsg::borders::Country& usa) {
      constexpr const char* kWashingtonId = "70603926B98555229882405";
      for (const auto& region : usa.regions) {
        if (region.id == kWashingtonId && !region.rings.empty()) {
          return true;
        }
      }
      return false;
    };

    const std::size_t full_points = dataset_points(dataset);
    expect(full_points > 1'000'000, "full LOD0 has substantial points");
    expect(all_rings_closed(dataset), "LOD0 rings closed");

    const auto lod1 = gsg::borders::load_lod(data_dir, 1);
    const auto lod2 = gsg::borders::load_lod(data_dir, 2);
    expect(lod1.countries.size() == 233, "LOD1 country count");
    expect(lod2.countries.size() == 233, "LOD2 country count");
    const std::size_t lod1_points = dataset_points(lod1);
    const std::size_t lod2_points = dataset_points(lod2);
    expect(lod1_points < full_points, "LOD1 smaller than full");
    expect(lod2_points < lod1_points, "LOD2 smaller than LOD1");
    // About 1/4 and 1/16, with floor on tiny rings.
    expect(lod1_points * 3 < full_points, "LOD1 under ~1/3 of full");
    expect(lod2_points * 10 < full_points, "LOD2 under ~1/10 of full");
    expect(all_rings_closed(lod1), "LOD1 rings closed");
    expect(all_rings_closed(lod2), "LOD2 rings closed");
    std::cout << "info: LOD points full=" << full_points
              << " lod1=" << lod1_points << " lod2=" << lod2_points << '\n';

    for (int level : {0, 1, 2}) {
      const auto& ds = (level == 0) ? dataset : (level == 1 ? lod1 : lod2);
      const auto* usa = gsg::borders::find_country(ds, "USA");
      const auto* isl = gsg::borders::find_country(ds, "ISL");
      expect(usa != nullptr && !usa->rings.empty(),
             "LOD" + std::to_string(level) + " USA rings present");
      expect(isl != nullptr && !isl->rings.empty(),
             "LOD" + std::to_string(level) + " Iceland rings present");
      expect(usa != nullptr && has_washington(*usa),
             "LOD" + std::to_string(level) + " Washington rings present");
    }

    // --- Ring bounding caps (visibility sidecar) ---
    {
      constexpr const char* kWashingtonId = "70603926B98555229882405";
      constexpr double kPi = 3.14159265358979323846;

      auto verify_caps_cover = [&](int level,
                                   const gsg::borders::Dataset& ds,
                                   const gsg::borders::RingCapIndex& caps) {
        expect(caps.size() > 0, "LOD" + std::to_string(level) +
                                    " caps non-empty");
        // Flat walk must match Dataset order.
        std::size_t flat = 0;
        bool all_cover = true;
        for (const auto& c : ds.countries) {
          for (const auto& ring : c.rings) {
            if (flat >= caps.size()) {
              all_cover = false;
              break;
            }
            const auto& cap = caps.cap_at(flat);
            for (const auto& p : ring.points) {
              const auto u =
                  gsg::borders::lat_lon_to_unit(p.lat, p.lon);
              const double d =
                  std::acos(std::max(
                      -1.0,
                      std::min(1.0, cap.center.x * u.x + cap.center.y * u.y +
                                        cap.center.z * u.z)));
              if (d > cap.angle_rad + 1e-4) {
                all_cover = false;
              }
            }
            ++flat;
          }
          for (const auto& region : c.regions) {
            for (const auto& ring : region.rings) {
              if (flat >= caps.size()) {
                all_cover = false;
                break;
              }
              const auto& cap = caps.cap_at(flat);
              for (const auto& p : ring.points) {
                const auto u =
                    gsg::borders::lat_lon_to_unit(p.lat, p.lon);
                const double d = std::acos(std::max(
                    -1.0, std::min(1.0, cap.center.x * u.x +
                                            cap.center.y * u.y +
                                            cap.center.z * u.z)));
                if (d > cap.angle_rad + 1e-4) {
                  all_cover = false;
                }
              }
              ++flat;
            }
          }
        }
        expect(flat == caps.size(), "LOD" + std::to_string(level) +
                                        " caps count matches rings");
        expect(all_cover, "LOD" + std::to_string(level) +
                              " caps contain every vertex");
      };

      // Use LOD2 for speed on containment; also load full for USA/WA query.
      const auto caps2 = gsg::borders::RingCapIndex::load_lod(data_dir, 2);
      verify_caps_cover(2, lod2, caps2);

      const auto caps0 = gsg::borders::RingCapIndex::load_lod(data_dir, 0);
      expect(caps0.size() == caps2.size(),
             "full and LOD2 have same ring count in caps");

      // Eye distance 3 on unit sphere → horizon half-angle acos(1/3).
      const double H = std::acos(1.0 / 3.0);
      const auto view_conus =
          gsg::borders::lat_lon_to_unit(/*lat=*/39.0, /*lon=*/-98.0);
      const auto view_opp =
          gsg::borders::lat_lon_to_unit(/*lat=*/-39.0, /*lon=*/82.0);

      // Synthetic: a tiny ring facing the camera must be included.
      {
        gsg::borders::Ring facing;
        facing.points = {{ -98.0, 39.0}, {-97.9, 39.0}, {-97.9, 39.1},
                         {-98.0, 39.1}, {-98.0, 39.0}};
        const auto cap = gsg::borders::compute_ring_cap(facing);
        expect(gsg::borders::RingCapIndex::cap_may_be_visible(view_conus, H,
                                                              cap),
               "facing ring included");
      }
      // Opposite-side ring excluded.
      {
        gsg::borders::Ring opposite;
        opposite.points = {{82.0, -39.0}, {82.1, -39.0}, {82.1, -38.9},
                           {82.0, -38.9}, {82.0, -39.0}};
        const auto cap = gsg::borders::compute_ring_cap(opposite);
        expect(!gsg::borders::RingCapIndex::cap_may_be_visible(view_conus, H,
                                                               cap),
               "opposite ring excluded");
        expect(gsg::borders::RingCapIndex::cap_may_be_visible(view_opp, H,
                                                              cap),
               "opposite ring included when viewed from its side");
      }
      // Horizon-crossing: center just beyond H, but radius reaches back.
      {
        gsg::borders::BoundingCap cross;
        cross.center = gsg::borders::lat_lon_to_unit(0.0, 0.0);
        // Place view so angle(view, center) = H + α/2 → straddles horizon.
        const double alpha = 0.15;
        cross.angle_rad = alpha;
        // view along equator rotated by H + alpha/2 from +X.
        const double ang = H + alpha * 0.5;
        gsg::borders::Vec3 view{std::cos(ang), 0.0, std::sin(ang)};
        expect(gsg::borders::RingCapIndex::cap_may_be_visible(view, H, cross),
               "horizon-crossing ring included");
        // Farther out: fully behind.
        const double ang_far = H + alpha + 0.05;
        gsg::borders::Vec3 view_far{std::cos(ang_far), 0.0, std::sin(ang_far)};
        expect(!gsg::borders::RingCapIndex::cap_may_be_visible(view_far, H,
                                                              cross),
               "fully far-side ring excluded");
        (void)kPi;
      }

      const auto visible = caps0.query_visible(view_conus, H);
      expect(!visible.empty(), "CONUS view has visible rings");
      bool found_usa = false;
      bool found_wa = false;
      for (std::uint32_t i : visible) {
        const auto id = caps0.id_at(i);
        if (id.iso == "USA" && !id.is_adm1) {
          found_usa = true;
        }
        if (id.iso == "USA" && id.is_adm1 && id.region_id == kWashingtonId) {
          found_wa = true;
        }
      }
      expect(found_usa, "USA ADM0 rings found in visible set");
      expect(found_wa, "Washington ADM1 rings found in visible set");
      std::cout << "info: caps0 rings=" << caps0.size()
                << " visible_conus=" << visible.size() << '\n';
    }

    // --- Deduplicated border segments ---
    {
      const auto segs2 =
          gsg::borders::BorderSegmentIndex::load_lod(data_dir, 2);
      const auto& st = segs2.stats();
      expect(st.adm0_unique_edges < st.adm0_raw_edges,
             "ADM0 unique edges < raw");
      expect(st.adm1_unique_edges < st.adm1_raw_edges,
             "ADM1 unique edges < raw");
      expect(st.country_segments > 0, "country segments present");
      expect(st.region_segments > 0, "region internal segments present");
      std::cout << "info: LOD2 segments adm0_raw=" << st.adm0_raw_edges
                << " adm0_unique=" << st.adm0_unique_edges
                << " adm1_raw=" << st.adm1_raw_edges
                << " adm1_unique=" << st.adm1_unique_edges
                << " country_segs=" << st.country_segments
                << " region_segs=" << st.region_segments << '\n';

      // US–Canada land border present once as CountryLand.
      int usa_can_land = 0;
      int isl_coast = 0;
      for (const auto& seg : segs2.segments()) {
        if (seg.kind == gsg::borders::SegmentKind::CountryLand) {
          const bool pair =
              (seg.a_iso == "USA" && seg.b_iso == "CAN") ||
              (seg.a_iso == "CAN" && seg.b_iso == "USA");
          if (pair) {
            ++usa_can_land;
          }
        }
        if (seg.kind == gsg::borders::SegmentKind::CountryCoast &&
            seg.a_iso == "ISL") {
          ++isl_coast;
        }
      }
      expect(usa_can_land >= 1, "US-Canada land border present");
      // Dedup: should not explode into thousands of duplicate polylines;
      // a handful of chains is expected along the long border.
      expect(usa_can_land < 10000, "US-Canada land border not massively duplicated");
      expect(isl_coast >= 1, "Iceland coastline present");

      // Reconstruct vertex coverage for Iceland from unique country segments
      // vs source ADM0 rings (LOD2).
      auto quant = [](double lon, double lat) {
        const auto lon_e7 =
            static_cast<std::int64_t>(std::llround(lon * 1e7));
        const auto lat_e7 =
            static_cast<std::int64_t>(std::llround(lat * 1e7));
        return std::pair<std::int64_t, std::int64_t>{lon_e7, lat_e7};
      };
      std::set<std::pair<std::int64_t, std::int64_t>> src_verts;
      const auto* isl = gsg::borders::find_country(lod2, "ISL");
      expect(isl != nullptr && !isl->rings.empty(), "Iceland in LOD2");
      if (isl) {
        for (const auto& ring : isl->rings) {
          for (const auto& p : ring.points) {
            src_verts.insert(quant(p.lon, p.lat));
          }
        }
      }
      std::set<std::pair<std::int64_t, std::int64_t>> seg_verts;
      for (const auto& seg : segs2.segments()) {
        if (seg.kind == gsg::borders::SegmentKind::CountryCoast &&
            seg.a_iso == "ISL") {
          for (const auto& p : seg.points) {
            seg_verts.insert(quant(p.lon, p.lat));
          }
        }
      }
      expect(!src_verts.empty() && src_verts == seg_verts,
             "Iceland unique segments cover the same vertices as source");

      // Full-res sidecar loads and also has unique < raw.
      const auto segs0 =
          gsg::borders::BorderSegmentIndex::load_lod(data_dir, 0);
      expect(segs0.stats().adm0_unique_edges < segs0.stats().adm0_raw_edges,
             "full ADM0 unique < raw");
      expect(segs0.country_indices().size() ==
                 segs0.stats().country_segments,
             "country_indices matches stats");
      expect(segs0.region_internal_indices().size() ==
                 segs0.stats().region_segments,
             "region_indices matches stats");
    }

    // --- Segment sides (adjacency sidecar) ---
    {
      const auto segs2 =
          gsg::borders::BorderSegmentIndex::load_lod(data_dir, 2);
      const auto sides2 =
          gsg::borders::SegmentSideIndex::load_lod(data_dir, 2);
      expect(sides2.size() == segs2.size(),
             "sides count matches segment count");
      expect(sides2.level() == 2, "sides LOD2 level");

      bool found_usa_can = false;
      bool found_isl_coast = false;
      bool found_region_pair = false;
      int side_errors = 0;
      for (std::size_t i = 0; i < segs2.size(); ++i) {
        const auto& seg = segs2.at(i);
        const auto& pair = sides2.at(i);
        if (seg.kind == gsg::borders::SegmentKind::CountryLand) {
          if (pair.left.is_ocean || pair.right.is_ocean ||
              pair.left.iso.empty() || pair.right.iso.empty() ||
              pair.left.iso == pair.right.iso) {
            ++side_errors;
          }
          if ((pair.left.iso == "USA" && pair.right.iso == "CAN") ||
              (pair.left.iso == "CAN" && pair.right.iso == "USA")) {
            found_usa_can = true;
          }
        } else if (seg.kind == gsg::borders::SegmentKind::CountryCoast) {
          if (pair.left.is_ocean || !pair.right.is_ocean ||
              pair.left.iso.empty() || !pair.right.iso.empty()) {
            ++side_errors;
          }
          if (pair.left.iso == "ISL" && pair.right.is_ocean) {
            found_isl_coast = true;
          }
        } else if (seg.kind == gsg::borders::SegmentKind::RegionInternal) {
          if (pair.left.is_ocean || pair.left.region_id.empty() ||
              pair.left.iso.empty()) {
            ++side_errors;
          }
          if (!pair.right.is_ocean) {
            if (pair.right.region_id.empty() || pair.right.iso.empty()) {
              ++side_errors;
            } else {
              found_region_pair = true;
            }
          }
        }
      }
      expect(side_errors == 0, "all segment sides well-formed");
      expect(found_usa_can, "sides include USA–Canada land border");
      expect(found_isl_coast, "sides include Iceland coastline vs ocean");
      expect(found_region_pair, "sides include a shared ADM1 region pair");

      const auto sides0 =
          gsg::borders::SegmentSideIndex::load_lod(data_dir, 0);
      const auto segs0 =
          gsg::borders::BorderSegmentIndex::load_lod(data_dir, 0);
      expect(sides0.size() == segs0.size(),
             "full sides count matches segments");
    }

    // --- Per-country ADM0 segment index ---
    {
      const auto segs2 =
          gsg::borders::BorderSegmentIndex::load_lod(data_dir, 2);
      const auto by_iso =
          gsg::borders::CountrySegmentIndex::load_lod(data_dir, 2);
      expect(by_iso.level() == 2, "country index LOD2");
      expect(by_iso.country_count() > 200, "country index has most countries");

      const auto& can = by_iso.segments_for("CAN");
      expect(!can.empty(), "Canada has ADM0 segments");
      bool can_has_usa = false;
      bool can_has_coast = false;
      int can_errors = 0;
      for (std::uint32_t i : can) {
        if (i >= segs2.size()) {
          ++can_errors;
          continue;
        }
        const auto& seg = segs2.at(i);
        if (seg.kind != gsg::borders::SegmentKind::CountryLand &&
            seg.kind != gsg::borders::SegmentKind::CountryCoast) {
          ++can_errors;
          continue;
        }
        const bool on_side =
            seg.a_iso == "CAN" ||
            (seg.kind == gsg::borders::SegmentKind::CountryLand &&
             seg.b_iso == "CAN");
        if (!on_side) {
          ++can_errors;
        }
        if (seg.kind == gsg::borders::SegmentKind::CountryLand &&
            ((seg.a_iso == "CAN" && seg.b_iso == "USA") ||
             (seg.a_iso == "USA" && seg.b_iso == "CAN"))) {
          can_has_usa = true;
        }
        if (seg.kind == gsg::borders::SegmentKind::CountryCoast &&
            seg.a_iso == "CAN") {
          can_has_coast = true;
        }
      }
      expect(can_errors == 0, "Canada index only ADM0 segments for CAN");
      expect(can_has_usa, "Canada index includes USA–Canada land border");
      expect(can_has_coast, "Canada index includes coastline");

      const auto& isl = by_iso.segments_for("ISL");
      expect(!isl.empty(), "Iceland has ADM0 segments");
      bool isl_all_coast = true;
      int isl_errors = 0;
      for (std::uint32_t i : isl) {
        if (i >= segs2.size()) {
          ++isl_errors;
          continue;
        }
        const auto& seg = segs2.at(i);
        if (seg.kind != gsg::borders::SegmentKind::CountryCoast ||
            seg.a_iso != "ISL") {
          isl_all_coast = false;
          ++isl_errors;
        }
      }
      expect(isl_errors == 0 && isl_all_coast,
             "Iceland index is coastline segments only");
      expect(by_iso.segments_for("ZZZ").empty(),
             "unknown ISO returns empty list");

      const auto by0 =
          gsg::borders::CountrySegmentIndex::load_lod(data_dir, 0);
      expect(!by0.segments_for("CAN").empty(),
             "full country index has Canada");
      expect(!by0.segments_for("ISL").empty(),
             "full country index has Iceland");
    }

    // --- Per-region ADM1 segment index ---
    {
      constexpr const char* kKansasId = "70603926B64014601259366";
      constexpr const char* kNebraskaId = "70603926B73402293045483";
      constexpr const char* kWashingtonId = "70603926B98555229882405";

      const auto segs2 =
          gsg::borders::BorderSegmentIndex::load_lod(data_dir, 2);
      const auto sides2 =
          gsg::borders::SegmentSideIndex::load_lod(data_dir, 2);
      const auto by_reg =
          gsg::borders::RegionSegmentIndex::load_lod(data_dir, 2);
      expect(by_reg.level() == 2, "region index LOD2");
      expect(by_reg.region_count() > 1000, "region index has many regions");

      // Inland Kansas: shared borders with neighbors (e.g. Nebraska).
      const auto& ks = by_reg.segments_for("USA", kKansasId);
      expect(!ks.empty(), "Kansas has ADM1 segments");
      bool ks_shares_ne = false;
      int ks_errors = 0;
      for (std::uint32_t i : ks) {
        if (i >= segs2.size()) {
          ++ks_errors;
          continue;
        }
        const auto& seg = segs2.at(i);
        if (seg.kind != gsg::borders::SegmentKind::RegionInternal) {
          ++ks_errors;
          continue;
        }
        const bool on_side = seg.a_region_id == kKansasId ||
                             seg.b_region_id == kKansasId;
        if (!on_side) {
          ++ks_errors;
        }
        if ((seg.a_region_id == kKansasId &&
             seg.b_region_id == kNebraskaId) ||
            (seg.a_region_id == kNebraskaId &&
             seg.b_region_id == kKansasId)) {
          ks_shares_ne = true;
        }
      }
      expect(ks_errors == 0, "Kansas index only ADM1 segments for KS");
      expect(ks_shares_ne, "Kansas index includes shared Kansas–Nebraska border");

      // Coastal Washington: has ADM1 segments; at least one coast-like
      // (unmatched / ocean side) among some coastal region in the index.
      const auto& wa = by_reg.segments_for("USA", kWashingtonId);
      expect(!wa.empty(), "Washington has ADM1 segments");
      int wa_errors = 0;
      bool wa_has_shared = false;
      for (std::uint32_t i : wa) {
        if (i >= segs2.size()) {
          ++wa_errors;
          continue;
        }
        const auto& seg = segs2.at(i);
        if (seg.kind != gsg::borders::SegmentKind::RegionInternal) {
          ++wa_errors;
          continue;
        }
        if (!(seg.a_region_id == kWashingtonId ||
              seg.b_region_id == kWashingtonId)) {
          ++wa_errors;
        }
        if (!seg.b_region_id.empty() &&
            (seg.a_region_id == kWashingtonId ||
             seg.b_region_id == kWashingtonId)) {
          wa_has_shared = true;
        }
      }
      expect(wa_errors == 0, "Washington index only ADM1 segments for WA");
      expect(wa_has_shared, "Washington has shared ADM1 neighbor segments");

      // Coastal region: prefer Washington if it has an ocean-side ADM1 edge;
      // otherwise any USA region with an ocean-side RegionInternal segment.
      auto region_has_ocean_side =
          [&](const std::string& iso, const std::string& rid) {
            for (std::uint32_t i : by_reg.segments_for(iso, rid)) {
              if (i >= sides2.size()) {
                continue;
              }
              const auto& pair = sides2.at(i);
              if (pair.left.is_ocean || pair.right.is_ocean) {
                return true;
              }
            }
            return false;
          };
      std::string coastal_iso = "USA";
      std::string coastal_region = kWashingtonId;
      if (!region_has_ocean_side(coastal_iso, coastal_region)) {
        coastal_region.clear();
        for (const auto& key : by_reg.keys()) {
          if (key.iso != "USA") {
            continue;
          }
          if (region_has_ocean_side(key.iso, key.region_id)) {
            coastal_region = key.region_id;
            break;
          }
        }
      }
      expect(!coastal_region.empty(),
             "found a USA coastal region with ocean-side ADM1 segments");
      if (!coastal_region.empty()) {
        expect(!by_reg.segments_for(coastal_iso, coastal_region).empty(),
               "coastal region index non-empty");
        std::cout << "info: coastal region sample " << coastal_iso << "/"
                  << coastal_region << '\n';
      }

      expect(by_reg.segments_for("USA", "not-a-real-region").empty(),
             "unknown region returns empty");

      const auto by0 =
          gsg::borders::RegionSegmentIndex::load_lod(data_dir, 0);
      expect(!by0.segments_for("USA", kKansasId).empty(),
             "full region index has Kansas");
      expect(!by0.segments_for("USA", kWashingtonId).empty(),
             "full region index has Washington");
    }

    // --- Fill meshes ---
    {
      constexpr const char* kWashingtonId = "70603926B98555229882405";
      const auto fills2 =
          gsg::borders::FillMeshIndex::load_lod(data_dir, 2);
      expect(fills2.country_mesh_count() > 200, "many country fill meshes");
      expect(fills2.region_mesh_count() > 1000, "many region fill meshes");

      const auto& isl = fills2.triangles_for("ISL");
      expect(!isl.empty() && isl.triangle_count() > 0,
             "Iceland fill mesh non-empty");
      expect(isl.indices.size() % 3 == 0, "Iceland indices are triples");

      // Containment must use the same LOD as the fill meshes.
      gsg::borders::BorderIndex lod2_index(lod2);

      auto triangle_signed_area = [](const gsg::borders::FillVertex& a,
                                     const gsg::borders::FillVertex& b,
                                     const gsg::borders::FillVertex& c) {
        return 0.5 * ((b.lon - a.lon) * (c.lat - a.lat) -
                      (c.lon - a.lon) * (b.lat - a.lat));
      };
      int winding_bad = 0;
      int inside_bad = 0;
      const int sample_n =
          static_cast<int>(std::min<std::size_t>(isl.triangle_count(), 64));
      for (int t = 0; t < sample_n; ++t) {
        const auto i0 = isl.indices[static_cast<std::size_t>(t) * 3];
        const auto i1 = isl.indices[static_cast<std::size_t>(t) * 3 + 1];
        const auto i2 = isl.indices[static_cast<std::size_t>(t) * 3 + 2];
        const auto& a = isl.vertices[i0];
        const auto& b = isl.vertices[i1];
        const auto& c = isl.vertices[i2];
        if (triangle_signed_area(a, b, c) <= 0.0) {
          ++winding_bad;
        }
        const double clon = (a.lon + b.lon + c.lon) / 3.0;
        const double clat = (a.lat + b.lat + c.lat) / 3.0;
        double qlon = clon;
        while (qlon < -180.0) {
          qlon += 360.0;
        }
        while (qlon >= 180.0) {
          qlon -= 360.0;
        }
        const auto hit = lod2_index.query(clat, qlon);
        if (!hit.found || hit.iso != "ISL") {
          ++inside_bad;
        }
      }
      expect(winding_bad == 0, "Iceland triangle winding CCW");
      expect(inside_bad == 0,
             "Iceland triangle centroids inside Iceland");

      // Multi-part / islands: Australia has many parts at LOD2.
      const auto& aus = fills2.triangles_for("AUS");
      expect(!aus.empty() && aus.triangle_count() > isl.triangle_count(),
             "Australia fill mesh larger than Iceland (islands/parts)");
      int aus_wind_bad = 0;
      const int aus_sample =
          static_cast<int>(std::min<std::size_t>(aus.triangle_count(), 32));
      for (int t = 0; t < aus_sample; ++t) {
        const auto i0 = aus.indices[static_cast<std::size_t>(t) * 3];
        const auto i1 = aus.indices[static_cast<std::size_t>(t) * 3 + 1];
        const auto i2 = aus.indices[static_cast<std::size_t>(t) * 3 + 2];
        if (triangle_signed_area(aus.vertices[i0], aus.vertices[i1],
                                 aus.vertices[i2]) <= 0.0) {
          ++aus_wind_bad;
        }
      }
      expect(aus_wind_bad == 0, "Australia sample triangles CCW");

      const auto& wa = fills2.triangles_for("USA", kWashingtonId);
      expect(!wa.empty() && wa.triangle_count() > 0,
             "Washington ADM1 fill mesh non-empty");
      int wa_wind_bad = 0;
      const int wa_sample =
          static_cast<int>(std::min<std::size_t>(wa.triangle_count(), 32));
      for (int t = 0; t < wa_sample; ++t) {
        const auto i0 = wa.indices[static_cast<std::size_t>(t) * 3];
        const auto i1 = wa.indices[static_cast<std::size_t>(t) * 3 + 1];
        const auto i2 = wa.indices[static_cast<std::size_t>(t) * 3 + 2];
        if (triangle_signed_area(wa.vertices[i0], wa.vertices[i1],
                                 wa.vertices[i2]) <= 0.0) {
          ++wa_wind_bad;
        }
      }
      expect(wa_wind_bad == 0, "Washington triangles CCW");

      expect(fills2.triangles_for("ZZZ").empty(),
             "unknown ISO fill empty");
      const auto fills0 =
          gsg::borders::FillMeshIndex::load_lod(data_dir, 0);
      expect(!fills0.triangles_for("ISL").empty(),
             "full fill has Iceland");

      // Polygon with a hole: Switzerland (CHE) has hole rings. Pick a point
      // inside a hole and assert no fill triangle covers it.
      {
        auto signed_area_test = [](const gsg::borders::Ring& ring) {
          if (ring.points.size() < 3) {
            return 0.0;
          }
          double a = 0.0;
          for (std::size_t i = 0; i + 1 < ring.points.size(); ++i) {
            const auto& p = ring.points[i];
            const auto& q = ring.points[i + 1];
            a += p.lon * q.lat - q.lon * p.lat;
          }
          const auto& first = ring.points.front();
          const auto& last = ring.points.back();
          if (first.lon != last.lon || first.lat != last.lat) {
            a += last.lon * first.lat - first.lon * last.lat;
          }
          return 0.5 * a;
        };
        auto point_in_ring = [](const gsg::borders::Ring& ring, double lon,
                                double lat) {
          bool inside = false;
          const std::size_t n = ring.points.size();
          for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
            const double yi = ring.points[i].lat;
            const double yj = ring.points[j].lat;
            const double xi = ring.points[i].lon;
            const double xj = ring.points[j].lon;
            if ((yi > lat) == (yj > lat)) {
              continue;
            }
            const double denom = yj - yi;
            if (denom == 0.0) {
              continue;
            }
            const double x_int = (xj - xi) * (lat - yi) / denom + xi;
            if (lon < x_int) {
              inside = !inside;
            }
          }
          return inside;
        };
        auto point_in_triangle_ll =
            [](const gsg::borders::FillVertex& a,
               const gsg::borders::FillVertex& b,
               const gsg::borders::FillVertex& c, double lon, double lat) {
              const double area =
                  (b.lon - a.lon) * (c.lat - a.lat) -
                  (c.lon - a.lon) * (b.lat - a.lat);
              if (area == 0.0) {
                return false;
              }
              const double w0 =
                  (c.lon - b.lon) * (lat - b.lat) - (c.lat - b.lat) * (lon - b.lon);
              const double w1 =
                  (a.lon - c.lon) * (lat - c.lat) - (a.lat - c.lat) * (lon - c.lon);
              const double w2 =
                  (b.lon - a.lon) * (lat - a.lat) - (b.lat - a.lat) * (lon - a.lon);
              if (area > 0.0) {
                return w0 >= 0.0 && w1 >= 0.0 && w2 >= 0.0;
              }
              return w0 <= 0.0 && w1 <= 0.0 && w2 <= 0.0;
            };

        const gsg::borders::Country* che = nullptr;
        for (const auto& c : lod2.countries) {
          if (c.iso == "CHE") {
            che = &c;
            break;
          }
        }
        expect(che != nullptr, "CHE present in LOD2");
        const gsg::borders::Ring* hole = nullptr;
        for (const auto& r : che->rings) {
          if (r.points.size() >= 3 && signed_area_test(r) < 0.0) {
            hole = &r;
            break;
          }
        }
        expect(hole != nullptr, "CHE has a hole ring");

        double hole_lon = 0.0;
        double hole_lat = 0.0;
        bool found_hole_pt = false;
        double min_lat = hole->points.front().lat;
        double max_lat = min_lat;
        for (const auto& p : hole->points) {
          min_lat = std::min(min_lat, p.lat);
          max_lat = std::max(max_lat, p.lat);
        }
        for (int s = 1; s < 16 && !found_hole_pt; ++s) {
          const double y = min_lat + (max_lat - min_lat) * (s / 16.0);
          std::vector<double> xs;
          const std::size_t n = hole->points.size();
          for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
            const double yi = hole->points[i].lat;
            const double yj = hole->points[j].lat;
            if ((yi > y) == (yj > y)) {
              continue;
            }
            const double denom = yj - yi;
            if (denom == 0.0) {
              continue;
            }
            xs.push_back((hole->points[j].lon - hole->points[i].lon) *
                             (y - yi) / denom +
                         hole->points[i].lon);
          }
          std::sort(xs.begin(), xs.end());
          for (std::size_t i = 0; i + 1 < xs.size(); i += 2) {
            const double mid = 0.5 * (xs[i] + xs[i + 1]);
            if (point_in_ring(*hole, mid, y)) {
              hole_lon = mid;
              hole_lat = y;
              found_hole_pt = true;
              break;
            }
          }
        }
        expect(found_hole_pt, "found interior point of CHE hole");

        const auto& che_mesh = fills2.triangles_for("CHE");
        expect(!che_mesh.empty(), "CHE fill mesh non-empty");
        int hole_covered = 0;
        for (std::size_t t = 0; t < che_mesh.triangle_count(); ++t) {
          const auto i0 = che_mesh.indices[t * 3];
          const auto i1 = che_mesh.indices[t * 3 + 1];
          const auto i2 = che_mesh.indices[t * 3 + 2];
          if (point_in_triangle_ll(che_mesh.vertices[i0], che_mesh.vertices[i1],
                                   che_mesh.vertices[i2], hole_lon, hole_lat)) {
            ++hole_covered;
          }
        }
        expect(hole_covered == 0,
               "CHE fill triangles do not cover hole interior (lod2)");
        const auto hole_hit = lod2_index.query(hole_lat, hole_lon);
        expect(!hole_hit.found || hole_hit.iso != "CHE",
               "hole point is not CHE in PIP");

        for (int level : {0, 1}) {
          const auto fills_l =
              gsg::borders::FillMeshIndex::load_lod(data_dir, level);
          const auto& mesh_l = fills_l.triangles_for("CHE");
          expect(!mesh_l.empty(),
                 level == 0 ? "CHE fill non-empty (full)"
                            : "CHE fill non-empty (lod1)");
          int covered_l = 0;
          for (std::size_t t = 0; t < mesh_l.triangle_count(); ++t) {
            const auto i0 = mesh_l.indices[t * 3];
            const auto i1 = mesh_l.indices[t * 3 + 1];
            const auto i2 = mesh_l.indices[t * 3 + 2];
            if (point_in_triangle_ll(mesh_l.vertices[i0], mesh_l.vertices[i1],
                                     mesh_l.vertices[i2], hole_lon, hole_lat)) {
              ++covered_l;
            }
          }
          expect(covered_l == 0,
                 level == 0 ? "CHE hole uncovered (full)"
                            : "CHE hole uncovered (lod1)");
        }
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
