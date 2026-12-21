#pragma once

// Strategic military map overlay: company badges and labels, ground markers,
// move orders with dashed paths, contact markers, hostile regions, and the
// engagement / command / procurement panels. Pure drawing from plain view
// structs in screen space; the game fills them from the simulation.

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
  std::string title;           // "3rd Infantry Company" (drawn upper-case)
  std::string subtitle;        // "Highway Junction" / "[150 HOSTILES]"
  Glyph glyph = Glyph::Infantry;
  Miniature miniature = Miniature::Soldier;
  Side side = Side::Own;
  bool selected = false;
  bool hovered = false;
  bool in_combat = false;
  /// Too many wounded: an amber cross on the badge and an amber subtitle.
  bool needs_rest = false;
  /// Lines of the order box shown beside a selected company.
  std::vector<std::string> order_lines;
  /// 0..1 bar under the label (troops / establishment). < 0 hides it.
  float strength01 = -1.f;
};

struct MovePath {
  std::vector<Pt> points;      // screen points, start first
  Side side = Side::Own;
  bool selected = false;
  bool attack = false;         // ends in enemy ground: solid arrow
};

struct ContactMarker {
  Pt at;
  std::string line1;           // "CONTACT IN SECTOR B-4"
  std::string line2;           // "3RD INFANTRY CO. VS REBEL MILITIA"
};

/// Region outline to highlight (contested or hostile ground).
struct RegionHighlight {
  std::vector<std::vector<Pt>> rings;
  Side side = Side::Enemy;
  bool filled = true;
  /// Draw as a front line: heavy glowing edge with barbs, faint fill.
  bool front = false;
};

/// Text on the map: place names ("Sector B-3" style) or corner tags.
struct MapLabel {
  Pt at;
  std::string text;
  std::string sub;
  bool tag = false;            // dark plate, upper-case ("SECTOR A-1")
};

/// Small cyan prompt near the cursor ("[MOVE / REINFORCE]").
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
  /// reticle contacts with red "engagement commencing" text. Otherwise
  /// shield badges (Gao reference).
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

// ---------------------------------------------------------------- panels

struct ButtonHit {
  int id = 0;
  RectF rect;
};

struct ForceLine {
  std::string name;            // "3rd Infantry Company"
  std::string detail;          // "120 Men, 8 Light Armor"
  Glyph glyph = Glyph::Infantry;
  Side side = Side::Own;
};

struct EngagementPanelView {
  std::string title;           // "COMPANY ENGAGEMENT //"
  std::string subtitle;        // "SECTOR B-4: URBAN OUTSKIRTS"
  ForceLine attacker;
  ForceLine defender;
  std::vector<std::string> intro;      // wrapped lines
  std::vector<std::string> fight_lines;
  std::vector<std::string> auto_lines;
  std::vector<std::string> feedback_lines;
  bool fight_available = true;
  int hovered_button = 0;      // 1 = fight, 2 = auto
  /// Region-view style: flag icons and side-coloured force names.
  bool flags = false;
};

inline constexpr int k_button_fight = 1;
inline constexpr int k_button_auto = 2;

/// Height the engagement card needs (the card is never taller than `area`).
[[nodiscard]] float engagement_panel_height(const EngagementPanelView& view);

/// Right-hand engagement card. Returns the two button rectangles.
std::vector<ButtonHit> paint_engagement_panel(draw::Image& image, RectF area,
                                              const EngagementPanelView& view);

/// Bracketed command buttons along the bottom ("[MOVE COMPANY]" ...).
struct CommandBarView {
  std::vector<std::string> buttons;
  int active = -1;             // index drawn lit
  int hovered = -1;
  std::vector<bool> enabled;   // empty = all enabled
};
std::vector<ButtonHit> paint_command_bar(draw::Image& image, Pt bottom_left,
                                         const CommandBarView& view);

/// Simple card with a title, rows of text with optional right-aligned
/// buttons, used for "Raise company" and "Resources" panels.
struct CardRow {
  std::string left;
  std::string right;           // value text
  std::string button;          // "[+]" etc.; empty = none
  int button_id = 0;
  bool button_enabled = true;
  std::string button2;         // optional second button left of the first
  int button2_id = 0;
  bool button2_enabled = true;
  Rgba left_color{206, 220, 230, 255};
  Glyph glyph = Glyph::Infantry;
  bool has_glyph = false;
  bool header = false;
  /// Optional second line under the row (what it buys / what it pays).
  std::string sub;
  Rgba sub_color{150, 170, 182, 255};
};
struct CardView {
  std::string title;
  std::string subtitle;
  std::vector<CardRow> rows;
  std::vector<std::string> footer;
  /// Optional colour per footer line (same index); missing = default grey.
  std::vector<Rgba> footer_colors;
  std::string action;          // big button text; empty = none
  int action_id = 0;
  bool action_enabled = true;
  int hovered = 0;             // button id under the pointer
};
std::vector<ButtonHit> paint_card(draw::Image& image, RectF area, const CardView& view);
/// Height the card needs at `width`.
[[nodiscard]] float card_height(const CardView& view);

/// Wraps `text` to lines no wider than `width` px in the map body face.
[[nodiscard]] std::vector<std::string> wrap_text(std::string_view text, float width, int px);

} // namespace gsg::tacmap
