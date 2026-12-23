// Split out of blank_main.cpp (fix log item 27).
#include "startup.hpp"

#include "gsg/draw/paint.hpp"
#include "gsg/globe/map_view.hpp"
#include "gsg/sim/rules.hpp"
#include "gsg/terrain/synth.hpp"
#include "gsg/ui/ui.hpp"
#include "map_render.hpp"
#include "state_overlays.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <execution>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numeric>
#include <stdexcept>

#ifndef GSG_BORDERS_MANIFEST
#error "GSG_BORDERS_MANIFEST must be set to the border manifest path"
#endif
#ifndef GSG_DEFAULT_WORLD_DIR
#error "GSG_DEFAULT_WORLD_DIR must be set to the world roster directory"
#endif

using namespace gsg::game;

namespace gsg::app {
namespace {


[[nodiscard]] gsg::globe::LatLonRing ring_to_latlon(
    const gsg::borders::Ring& ring) {
  gsg::globe::LatLonRing out;
  out.points.reserve(ring.points.size());
  for (const auto& p : ring.points) {
    out.points.push_back(gsg::globe::LatLon{static_cast<float>(p.lat),
                                            static_cast<float>(p.lon)});
  }
  return out;
}

[[nodiscard]] std::vector<gsg::globe::LatLonRing> adm0_rings_from_dataset(
    const gsg::borders::Dataset& dataset) {
  std::vector<gsg::globe::LatLonRing> rings;
  rings.reserve(4096);
  for (const auto& country : dataset.countries) {
    for (const auto& ring : country.rings) {
      rings.push_back(ring_to_latlon(ring));
    }
  }
  return rings;
}

[[nodiscard]] GroupedRegions build_grouped_regions(
    const gsg::borders::Dataset& dataset, const std::filesystem::path& csv_path) {
  GroupedRegions out;
  std::ifstream in(csv_path);
  if (in) {
    std::string line;
    std::getline(in, line);
    while (std::getline(in, line)) {
      const auto c1 = line.find(',');
      if (c1 == std::string::npos) {
        continue;
      }
      const auto c2 = line.find(',', c1 + 1);
      if (c2 == std::string::npos) {
        continue;
      }
      const auto c3 = line.find(',', c2 + 1);
      std::string sim_id = line.substr(c1 + 1, c2 - c1 - 1);
      std::string adm1 = c3 == std::string::npos
                             ? line.substr(c2 + 1)
                             : line.substr(c2 + 1, c3 - c2 - 1);
      if (!sim_id.empty() && !adm1.empty()) {
        out.adm1_to_sim.emplace(std::move(adm1), std::move(sim_id));
      }
    }
  }
  std::unordered_map<std::string, std::vector<gsg::globe::LatLonRing>> buckets;
  for (const auto& country : dataset.countries) {
    for (const auto& region : country.regions) {
      std::string key = region.id;
      if (const auto it = out.adm1_to_sim.find(region.id); it != out.adm1_to_sim.end()) {
        key = it->second;
      }
      auto& dest = buckets[key];
      dest.reserve(dest.size() + region.rings.size());
      for (const auto& ring : region.rings) {
        dest.push_back(ring_to_latlon(ring));
      }
    }
  }
  // ~63M ADM1 points across ~1,170 buckets. Buckets are independent, so
  // dissolve them in parallel, then assemble in bucket order.
  std::vector<std::pair<const std::string*, std::vector<gsg::globe::LatLonRing>*>>
      work;
  work.reserve(buckets.size());
  for (auto& [id, rings] : buckets) {
    work.emplace_back(&id, &rings);
  }
  std::vector<std::vector<gsg::globe::LatLonRing>> dissolved(work.size());
  std::vector<std::size_t> order(work.size());
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::for_each(std::execution::par, order.begin(), order.end(),
                [&](std::size_t i) {
                  dissolved[i] = gsg::globe::dissolve_shared_edges(*work[i].second);
                });
  out.all.reserve(buckets.size() * 2);
  for (std::size_t i = 0; i < work.size(); ++i) {
    if (dissolved[i].empty()) {
      dissolved[i] = std::move(*work[i].second);
    }
    auto& stored = out.outlines[*work[i].first];
    stored = std::move(dissolved[i]);
    out.all.insert(out.all.end(), stored.begin(), stored.end());
    // This bucket's raw copy is no longer used; free it now, not at return.
    *work[i].second = {};
  }
  return out;
}
[[nodiscard]] gsg::data::WorldData load_roster_world() {
  namespace fs = std::filesystem;
  const fs::path world_dir{GSG_DEFAULT_WORLD_DIR};
  const auto countries = world_dir / "countries.gsd";
  const auto regions = world_dir / "regions.gsd";
  const auto result =
      gsg::data::load_world(countries.string(), regions.string());
  if (!result.ok() || !result.world) {
    std::string msg = "Failed to load world roster from ";
    msg += world_dir.string();
    if (!result.errors.empty()) {
      msg += ": ";
      msg += result.errors.front().message;
    }
    throw std::runtime_error(msg);
  }
  return *result.world;
}

[[nodiscard]] std::vector<CountryChoice> build_country_choices(
    const gsg::data::WorldData& world) {
  std::vector<CountryChoice> out;
  out.reserve(world.countries.size());
  for (const auto& c : world.countries) {
    out.push_back(CountryChoice{c.id, c.iso2, c.name});
  }
  std::sort(out.begin(), out.end(),
            [](const CountryChoice& a, const CountryChoice& b) {
              if (a.name != b.name) {
                return a.name < b.name;
              }
              return a.id < b.id;
            });
  return out;
}

}  // namespace

[[nodiscard]] std::vector<gsg::globe::LatLonRing> adm0_rings_for_iso(
    const gsg::borders::Dataset& dataset, const std::string& iso) {
  std::vector<gsg::globe::LatLonRing> rings;
  const auto* country = gsg::borders::find_country(dataset, iso);
  if (!country) {
    return rings;
  }
  rings.reserve(country->rings.size());
  for (const auto& ring : country->rings) {
    rings.push_back(ring_to_latlon(ring));
  }
  return rings;
}

[[nodiscard]] bool save_exists() {
  return std::filesystem::exists(k_save_path);
}

[[nodiscard]] std::unique_ptr<StartupData> build_startup_data(
    std::atomic<const char*>& step) {
  auto d = std::make_unique<StartupData>();
  // Per-step wall time to stderr, so slow startups can be diagnosed.
  auto t = std::chrono::steady_clock::now();
  auto mark = [&](const char* next) {
    const auto now = std::chrono::steady_clock::now();
    std::cerr << "startup: " << step.load() << " "
              << std::chrono::duration<double>(now - t).count() << " s\n";
    t = now;
    step = next;
  };
  step = "Loading borders";
  d->dataset = gsg::borders::load_manifest(GSG_BORDERS_MANIFEST);
  mark("Indexing borders");
  d->border_index.emplace(d->dataset);
  mark("Grouping regions");
  d->grouped = build_grouped_regions(
      d->dataset, std::filesystem::path(GSG_DEFAULT_WORLD_DIR) / "observed" /
                      "region_members.csv");
  mark("Building border geometry");
  d->adm0_geom = gsg::globe::build_border_geometry(
      adm0_rings_from_dataset(d->dataset), 1.f);
  d->adm1_geom = gsg::globe::build_border_geometry(d->grouped.all, 1.f);
  d->adm0_lod = gsg::globe::build_lod_border_geometry(
      d->adm0_geom, gsg::globe::k_interactive_border_stride);
  d->adm1_lod = gsg::globe::build_lod_border_geometry(
      d->adm1_geom, gsg::globe::k_interactive_border_stride);
  mark("Loading terrain");
  {
    std::string terrain_error;
    if (!d->terrain.load(GSG_TERRAIN_DIR, terrain_error)) {
      std::cerr << "terrain: " << terrain_error << " (plain globe)\n";
    } else if (!terrain_error.empty()) {
      std::cerr << "terrain: " << terrain_error;
    }
    std::string features_error;
    if (!d->features.load(std::string(GSG_TERRAIN_DIR) + "/world/features.bin",
                          features_error)) {
      std::cerr << "terrain features: " << features_error << "\n";
    }
    mark("Placing buildings and trees");
    gsg::app::scatter_real_theater_props(d->terrain, &d->features);
    gsg::app::build_admin_set(d->dataset, d->admin);
  }
  mark("Loading world");
  // Unit specs, laws and site economics (fix log item 28).
  if (const auto rules = gsg::load_rules(
          (std::filesystem::path{GSG_DEFAULT_WORLD_DIR}.parent_path() / "rules").string());
      !rules.ok) {
    throw std::runtime_error("Bad rules file: " + rules.error);
  }
  d->roster = load_roster_world();
  d->country_choices = build_country_choices(d->roster);
  mark("Starting");
  return d;
}

void present_loading_screen(gsg::render::Renderer& renderer,
                            gsg::draw::Image& image, std::string_view step,
                            double elapsed_s) {
  const int panel_w = 320;
  const int panel_h = 76;
  const int pad = 16;
  const int x = std::max(pad, (image.width() - panel_w) / 2);
  const int y = std::max(pad, (image.height() - panel_h) / 2);
  gsg::ui::Ui ui;
  (void)ui.add_panel({x, y, panel_w, panel_h}, 10);
  (void)ui.add_label(x + pad, y + pad, "Geopolitical Strategy", 11,
                     gsg::ui::TextStyle::Heading);
  char line[96];
  std::snprintf(line, sizeof(line), "%.*s... %.0fs",
                static_cast<int>(step.size()), step.data(), elapsed_s);
  (void)ui.add_label(x + pad, y + 44, line, 11, gsg::ui::TextStyle::Muted);
  image.clear(gsg::draw::Rgba{18, 22, 28, 255});
  gsg::draw::paint_ui(image, ui, gsg::draw::UiTheme{});
  renderer.present_rgba(image.bytes().data(), image.width(), image.height());
}

}  // namespace gsg::app
