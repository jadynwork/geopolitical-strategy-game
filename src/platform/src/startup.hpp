#pragma once
// What the game window loads before the main menu: borders, region outlines,
// border geometry, terrain and the world roster. Built on a worker thread
// while the window shows a loading screen. Split out of blank_main.cpp (fix
// log item 27).

#include "gsg/borders/borders.hpp"
#include "gsg/borders/lookup.hpp"
#include "gsg/data/loader.hpp"
#include "gsg/draw/image.hpp"
#include "gsg/game/menus.hpp"
#include "gsg/globe/border_overlay.hpp"
#include "gsg/globe/polyline.hpp"
#include "gsg/render/renderer.hpp"
#include "gsg/terrain/admin.hpp"
#include "gsg/terrain/features.hpp"
#include "gsg/terrain/terrain.hpp"

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gsg::app {

inline constexpr const char* k_save_path = "gsg_save.txt";

using Outline = std::vector<gsg::globe::LatLonRing>;
using Outlines = std::unordered_map<std::string, Outline>;

struct GroupedRegions {
  // geoBoundaries ADM1 id -> simulation region id.
  std::unordered_map<std::string, std::string> adm1_to_sim;
  // One dissolved outline per sim region (or per unmapped ADM1).
  Outlines outlines;
};

/// CPU-only startup data. Built on a worker thread so the window keeps
/// pumping messages (and stays out of "Not responding") during the
/// multi-second borders and world load. Held by unique_ptr so `dataset`
/// never moves after `border_index` is built from it.
struct StartupData {
  gsg::borders::Dataset dataset;
  std::optional<gsg::borders::BorderIndex> border_index;
  GroupedRegions grouped;
  // Highlights for the outlines with more than k_highlight_points points.
  // Thinning those takes too long for a click.
  Outlines large_countries;
  Outlines large_regions;
  // Every border as the globe draws it (outline_for_globe), and coarser for
  // the CPU path while the globe turns.
  gsg::globe::BorderGeometry adm0_geom;
  gsg::globe::BorderGeometry adm1_geom;
  gsg::globe::BorderGeometry adm0_lod;
  gsg::globe::BorderGeometry adm1_lod;
  gsg::data::WorldData roster;
  std::vector<gsg::game::CountryChoice> country_choices;
  // Terrain textures and theater packs (empty if data/terrain is missing:
  // the globe then keeps the plain shaded sphere).
  gsg::terrain::TerrainSet terrain;
  // Natural Earth features for sector maps of any region.
  gsg::terrain::FeatureSet features;
  // States and provinces the sectors are fitted to.
  gsg::terrain::AdminSet admin;
};

[[nodiscard]] std::unique_ptr<StartupData> build_startup_data(std::atomic<const char*>& step);
void present_loading_screen(gsg::render::Renderer& renderer, gsg::draw::Image& image,
                            std::string_view step, double elapsed_s);
/// The outline to highlight a country or region with: up to k_highlight_points
/// points, and none for an unknown id.
[[nodiscard]] Outline country_highlight_outline(const StartupData& data, const std::string& iso);
[[nodiscard]] Outline region_highlight_outline(const StartupData& data, const std::string& region);
[[nodiscard]] bool save_exists();

}  // namespace gsg::app
