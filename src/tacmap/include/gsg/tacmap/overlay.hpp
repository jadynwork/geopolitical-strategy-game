#pragma once

// Strategic military map overlay: company badges, ground markers, move orders
// with dashed paths, battle markers and hostile regions. Pure drawing from
// plain view structs in screen space; the game fills them from the
// simulation. The panels over the map are in panels.hpp.

#include "gsg/tacmap/canvas.hpp"
#include "gsg/tacmap/icons.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gsg::tacmap {

enum class Side : std::uint8_t { Own, Allied, Enemy, Neutral };

/// Accent colour of a side: cyan (own), green (allied), red (enemy), grey.
[[nodiscard]] Rgba side_color(Side side) noexcept;

struct CompanyMarker {
  int id = 0;                  // caller's id (company id), returned by hit tests
  Pt ground;                   // map point (region centroid) on screen
  std::string title;           // "3rd Infantry Company"; shown when lit
  std::string status;          // "Moving to Kidal, 3 days"; shown when hovered
  Glyph glyph = Glyph::Infantry;
  Miniature miniature = Miniature::Soldier;
  Side side = Side::Own;
  bool selected = false;
  bool hovered = false;
  bool in_combat = false;
  /// Too many wounded: an amber cross on the badge.
  bool needs_rest = false;
  /// Short of supply: an amber exclamation mark on the badge.
  bool low_supply = false;
  /// Men in the line, shown on the counter under the badge. 0 hides it.
  int men = 0;
  /// 0..1 bar under the men (troops / establishment). < 0 hides it.
  float strength01 = -1.f;
};

struct MovePath {
  std::vector<Pt> points;      // screen points, start first
  Side side = Side::Own;
  bool selected = false;
  bool attack = false;         // ends in enemy ground: solid arrow
};

/// A battle on the map. Who fights is on the badges around it.
struct ContactMarker {
  Pt at;
};

/// Region outline to highlight (contested or hostile ground).
struct RegionHighlight {
  std::vector<std::vector<Pt>> rings;
  Side side = Side::Enemy;
  bool filled = true;
  /// Draw as a front line: heavy glowing edge with barbs, faint fill.
  bool front = false;
};

/// Text on the map: place names or corner tags.
struct MapLabel {
  Pt at;
  std::string text;
  std::string sub;
  bool tag = false;            // dark plate, upper-case
};

/// Small cyan prompt near the cursor ("Move here").
struct CursorHint {
  Pt at;
  std::string text;
  bool visible = false;
};

struct OverlayScene {
  std::vector<RegionHighlight> regions;
  std::vector<MapLabel> labels;
  std::vector<MovePath> paths;
  std::vector<CompanyMarker> companies;
  std::vector<ContactMarker> contacts;
  CursorHint hint;
  /// 0 = whole globe, 1 = closest zoom. Below ~0.35 badges drop their
  /// labels and miniatures so the globe view stays readable.
  float detail = 1.f;
  /// Animation time in seconds (dash crawl, pulse).
  float time_s = 0.f;
  /// Region view style (Kupyansk reference): flag badges on poles, target
  /// reticle contacts. Otherwise shield badges (Gao reference).
  bool flags = false;
  /// Screen areas badges should stay out of (panels drawn over the map).
  std::vector<RectF> keep_clear;
};

/// Where each company badge ended up, for clicks.
struct MarkerHit {
  int id = 0;
  RectF rect;
};

/// Draws the scene. Returns badge / label rectangles for hit testing.
std::vector<MarkerHit> paint_overlay(draw::Image& image, const OverlayScene& scene);

} // namespace gsg::tacmap
