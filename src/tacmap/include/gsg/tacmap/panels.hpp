#pragma once

// War room panels: the battle card, the build card (raise a company, resource
// sites), the unit bar along the bottom and the news list. Pure drawing from
// plain view structs in screen space.
//
// They share one layout so a player learns it once: a title, then icons with
// one number each, then one main button. Anything longer than a few words is
// a hint that shows only for the row under the pointer.

#include "gsg/tacmap/canvas.hpp"
#include "gsg/tacmap/icons.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gsg::tacmap {

struct ButtonHit {
  int id = 0;
  RectF rect;
};

/// Colours for good, worrying and bad figures.
inline constexpr Rgba k_tone_plain{226, 236, 242, 255};
inline constexpr Rgba k_tone_good{130, 220, 170, 255};
inline constexpr Rgba k_tone_warn{240, 190, 100, 255};
inline constexpr Rgba k_tone_bad{240, 120, 110, 255};

// ------------------------------------------------------------------- rank

/// How good a company is: a word and up to three chevrons. Level 0 is
/// untrained, 3 the best; below 0 there is no rank to show.
struct Rank {
  int level = -1;
  std::string name;            // "Veteran"
};
[[nodiscard]] Rgba rank_color(int level) noexcept;

// ------------------------------------------------------------ battle card

struct BattleSide {
  Glyph glyph = Glyph::Infantry;
  std::string name;            // "1st Infantry"
  int men = 0;
  int vehicles = 0;
  Rank rank;
};

struct BattlePanelView {
  std::string title;           // "Defend Gao"
  std::string subtitle;        // "Niger is attacking"
  BattleSide mine;
  BattleSide theirs;
  /// The player's share of the two sides' combined strength, 0 to 1.
  float balance01 = 0.5f;
  std::string verdict;         // "You are stronger"
  std::string fight_note;      // one short line under each button's title
  std::string auto_note;
  std::string stake;           // "Win to keep Gao."
  bool fight_available = true;
  int hovered_button = 0;      // k_button_fight / k_button_auto
};

inline constexpr int k_button_fight = 1;
inline constexpr int k_button_auto = 2;

[[nodiscard]] float battle_panel_height(const BattlePanelView& view);
/// `scale` in this and the calls below is image pixels per layout pixel: areas
/// and the returned hit boxes are in layout pixels.
/// Returns the Fight and Auto-resolve buttons, in that order.
std::vector<ButtonHit> paint_battle_panel(draw::Image& image, RectF area,
                                          const BattlePanelView& view, float scale = 1.f);

// ------------------------------------------------------------- build card

/// One thing to buy: an icon and a name, a stepper or a build button, and
/// either attack and defence bars or a site level.
struct BuildRow {
  Glyph glyph = Glyph::Infantry;
  std::string name;
  bool dim = false;            // none chosen yet
  /// Stepper: shown when `plus_id` is not 0.
  int count = 0;
  int minus_id = 0;
  int plus_id = 0;
  bool minus_enabled = true;
  bool plus_enabled = true;
  std::string price;           // right-aligned, "$6M"
  /// Build button: shown when `button` is not empty.
  std::string button;
  int button_id = 0;
  bool button_enabled = true;
  /// Attack and defence, 0 to 1. Below 0 hides both bars.
  float attack01 = -1.f;
  float defense01 = -1.f;
  /// Level dots, shown when `max_level` is above 0.
  int level = 0;
  int max_level = 0;
  std::string note;            // short text on the second line
  Rgba note_color = k_tone_good;
  std::string hint;            // shown while the row is under the pointer
};

/// One big figure with a small caption.
struct StatTile {
  std::string value;
  std::string caption;
  Rgba color = k_tone_plain;
};

struct PanelTab {
  int id = 0;
  std::string label;
  bool active = false;
  bool enabled = true;
};

struct BuildPanelView {
  std::string title;           // "Raise a company"
  std::string subtitle;        // "Gao"
  std::string money;           // treasury, at the title's right
  /// Choice of one above the rows ("Cheap | Standard | Modern").
  std::vector<PanelTab> tabs;
  std::vector<BuildRow> rows;
  float row_h = 50.f;          // at least 43 with notes, 37 with bars only
  std::string hint;            // when no row is under the pointer
  std::vector<StatTile> tiles;
  std::string action;          // main button; empty = none
  int action_id = 0;
  bool action_enabled = true;
  std::string action_note;     // one line under the button
  Rgba action_note_color{170, 186, 196, 255};
  int hovered = 0;             // button id under the pointer
  Pt pointer{-1.f, -1.f};
};

[[nodiscard]] float build_panel_height(const BuildPanelView& view);
std::vector<ButtonHit> paint_build_panel(draw::Image& image, RectF area,
                                         const BuildPanelView& view, float scale = 1.f);

// ----------------------------------------------------------- company card

/// One set of equipment on offer.
struct GearChip {
  int id = 0;
  std::string name;            // "Modern tanks"
  std::string status;          // "$71M each", "3 in store", "In use"
  Rgba status_color = k_tone_plain;
  float attack01 = 0.f;
  float defense01 = 0.f;
  bool in_use = false;
  bool chosen = false;         // picked, not paid for yet
  bool enabled = true;
  std::string hint;            // shown while the chip is under the pointer
};

/// A unit type of the company and its choices, cheapest first.
struct GearRow {
  Glyph glyph = Glyph::Infantry;
  std::string name;            // "Tanks"
  std::string count;           // "4 platoons"
  std::vector<GearChip> chips;
};

struct CompanyPanelView {
  Glyph glyph = Glyph::Infantry;
  std::string title;           // "1st Armored"
  std::string subtitle;        // "6 battles, 4 won"
  std::string money;           // treasury, at the title's right
  Rank rank;
  float progress01 = 0.f;      // way to the next rank
  std::string rank_note;       // "Win battles to reach Veteran"
  std::string morale;          // "Morale 70%", at the rank's right
  Rgba morale_color = k_tone_plain;
  bool favored = false;
  int favor_id = 0;
  std::string favor_label;     // "Favor"
  std::string favor_hint;
  std::string refill_label;    // "Refill, $4M"
  int refill_id = 0;
  bool refill_enabled = false;
  std::string refill_hint;
  std::vector<GearRow> rows;
  bool compact = false;        // no attack and defence bars on the chips
  bool headless = false;       // the unit type as an icon beside its chips
  std::string hint;            // when nothing is under the pointer
  std::vector<StatTile> tiles;
  std::string action;          // main button; empty = none
  int action_id = 0;
  bool action_enabled = true;
  std::string action_note;     // one line under the button
  Rgba action_note_color{170, 186, 196, 255};
  int hovered = 0;
};

[[nodiscard]] float company_panel_height(const CompanyPanelView& view);
std::vector<ButtonHit> paint_company_panel(draw::Image& image, RectF area,
                                           const CompanyPanelView& view, float scale = 1.f);

// --------------------------------------------------------- vehicle designer

/// One trait to put points in, as a row of segments with - and +.
struct TraitRow {
  Glyph glyph = Glyph::Swords;
  std::string name;            // "Firepower"
  int points = 3;
  int max_points = 5;
  int ordinary = 3;            // marked on the segments
  std::string effect;          // "+30%"
  Rgba effect_color = k_tone_plain;
  int minus_id = 0;
  int plus_id = 0;
  bool minus_enabled = true;
  bool plus_enabled = true;
};

/// A finished design, or the one being developed.
struct DesignChip {
  int id = 0;
  std::string name;
  std::string status;          // "Modern", "120 days"
  bool active = false;
};

struct DesignPanelView {
  std::string title;           // "Design a vehicle"
  std::string subtitle;        // "Next: Modern, needs more research"
  std::string money;
  std::vector<PanelTab> kinds;
  std::vector<PanelTab> generations;
  Miniature vehicle = Miniature::Tank;
  std::string name;            // "Hammer 2"
  std::string summary;         // "Modern tank"
  std::string points_left;     // "2 points left"
  std::vector<TraitRow> traits;
  std::vector<DesignChip> designs;
  std::vector<StatTile> tiles;
  std::string action;
  int action_id = 0;
  bool action_enabled = true;
  /// Fills the main button from the left while a design is under way, 0 to 1.
  float progress01 = -1.f;
  std::string action_note;
  Rgba action_note_color{170, 186, 196, 255};
  int hovered = 0;
};

[[nodiscard]] float design_panel_height(const DesignPanelView& view);
std::vector<ButtonHit> paint_design_panel(draw::Image& image, RectF area,
                                          const DesignPanelView& view, float scale = 1.f);

// --------------------------------------------------------------- unit bar

struct UnitSummary {
  Glyph glyph = Glyph::Infantry;
  std::string name;            // "1st Armored Company"
  std::string status;          // "Moving to Kidal, 3 days"
  std::string strength;        // "102 men, 12 vehicles"
  std::string warning;         // "Out of supply"; empty = none
  float strength01 = 1.f;
  Rank rank;
  bool favored = false;
};

struct CommandButton {
  int id = 0;
  Glyph glyph = Glyph::Move;
  std::string label;           // "Move"
  std::string key;             // "M"
  bool active = false;
};

struct UnitBarView {
  std::optional<UnitSummary> unit;
  std::vector<CommandButton> buttons;
  int hovered = 0;             // button id under the pointer
};

/// Size of the bar for `view`.
[[nodiscard]] RectF unit_bar_rect(const UnitBarView& view, float screen_w, float screen_h);
/// Draws the bar centred along the bottom of the image.
std::vector<ButtonHit> paint_unit_bar(draw::Image& image, const UnitBarView& view, float scale = 1.f);

// -------------------------------------------------------------- news list

struct NewsRow {
  Rgba color = k_tone_plain;   // stripe at the row's left
  std::string text;            // "Won in Gao"
  std::string value;           // "16 lost"
};
[[nodiscard]] float news_height(std::size_t rows);
void paint_news(draw::Image& image, RectF area, const std::vector<NewsRow>& rows, float scale = 1.f);

/// Short message centred at `center_x` on its own plate, above `bottom`.
void paint_toast(draw::Image& image, float center_x, float bottom, std::string_view text,
                 float scale = 1.f);

} // namespace gsg::tacmap
