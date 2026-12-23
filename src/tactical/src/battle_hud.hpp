#pragma once

// Panels of the battle screen: the two sides at the top, the squad down the
// left edge, the bar with the selected unit and its orders at the bottom, and
// the pause and result cards. Pure drawing from plain view structs, in the
// style of the war room's panels (gsg/tacmap/panels.hpp), so the battle reads
// like the rest of the game: big figures, few words, one main button.
//
// Views are laid out for a 1280 x 720 window and drawn `scale` times larger.
// Hit boxes are in image pixels.

#include "hud.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace gsg::tactical::hud {

struct Hit {
  int id = 0;
  RectI r;
};

/// Colours for good, worrying and bad figures, as on the war room's cards.
namespace tone {
inline constexpr Rgba bright{238, 244, 248, 255};
inline constexpr Rgba quiet{166, 184, 194, 255};
inline constexpr Rgba off{110, 122, 130, 255};
inline constexpr Rgba good{130, 220, 170, 255};
inline constexpr Rgba warn{240, 190, 100, 255};
inline constexpr Rgba bad{240, 120, 110, 255};
inline constexpr Rgba own{94, 214, 236, 255};
inline constexpr Rgba ally{104, 176, 200, 255};
inline constexpr Rgba foe{236, 84, 78, 255};
}  // namespace tone

/// `s` with only the first letter of each word in upper case: "SGT. SOW" is
/// "Sgt. Sow". Words with a digit and short vehicle names stay ("BTR-60 APC").
[[nodiscard]] std::string plain_name(std::string_view s);

// ------------------------------------------------------------- top of screen

struct SideView {
  std::string name;
  int left = 0;          ///< fighters still standing
  float share01 = 1.f;   ///< of those it came with
  float break01 = 0.f;   ///< the side runs once its share falls to this
};

struct TopView {
  std::string title;     ///< "Attack on Gao"
  std::string subtitle;  ///< "Turn 3"
  std::string turn;      ///< "Your turn"
  Rgba turn_color = tone::own;
  SideView mine;
  SideView theirs;
  bool patrol = false;   ///< no enemy: no second side
};

inline constexpr int k_hit_menu = 1;

/// Returns the menu button. Panels drawn are added to `covered`.
std::vector<Hit> paint_top(Image& img, TextCache& text, const TopView& v, float scale,
                           int mouse_x, int mouse_y, std::vector<RectI>& covered);

// --------------------------------------------------------------------- squad

struct SquadTile {
  int id = 0;                 ///< returned in the hit
  const Image* portrait = nullptr;
  std::string name;           ///< shown while the tile is under the pointer
  float health01 = 1.f;
  int actions = 0;
  int max_actions = 2;
  bool selected = false;
  bool down = false;
  bool watching = false;
  bool special = false;       ///< carries `badge`: medic, marksman...
  Icon badge = Icon::Star;
};

std::vector<Hit> paint_squad(Image& img, TextCache& text, const std::vector<SquadTile>& tiles,
                             float scale, int mouse_x, int mouse_y, std::vector<RectI>& covered);

// ----------------------------------------------------------------- order bar

struct UnitView {
  const Image* portrait = nullptr;
  std::string name;           ///< "Cpl. Keita"
  std::string status;         ///< "In good cover"
  Rgba status_color = tone::quiet;
  std::string left;           ///< "2 actions, 4 shots"
  Rgba left_color = tone::quiet;
  float health01 = 1.f;
};

struct OrderButton {
  int id = 0;
  Icon icon = Icon::Arrow;
  std::string label;          ///< "Move"
  std::string key;            ///< "M"
  bool active = false;
  bool enabled = true;
};

struct OrderBarView {
  UnitView unit;
  std::vector<OrderButton> orders;
  OrderButton end_turn;       ///< `active`: nothing is left to do but this
};

std::vector<Hit> paint_order_bar(Image& img, TextCache& text, const OrderBarView& v, float scale,
                                 int mouse_x, int mouse_y, std::vector<RectI>& covered);

// ------------------------------------------------------------------ messages

/// One short line on a dark plate, centred above the order bar.
void paint_hint(Image& img, TextCache& text, std::string_view message, Rgba color, float scale);

/// Big words across the screen when the turn changes; `show01` fades them.
void paint_turn_banner(Image& img, TextCache& text, std::string_view words, Rgba color,
                       float show01, float scale);

struct TipView {
  std::string figure;         ///< big, at the left: "62%"; may be empty
  Icon icon = Icon::Shield;   ///< drawn when there is no figure
  Rgba color = tone::own;     ///< of the figure or the icon
  std::string title;          ///< "Good cover"
  std::string note;           ///< "7 m, 1 action"
};

/// Size of the tip, then the tip itself with its top-left at (x, y).
[[nodiscard]] RectI tip_size(TextCache& text, const TipView& v, float scale);
void paint_tip(Image& img, TextCache& text, const TipView& v, int x, int y, float scale);

// --------------------------------------------------------------------- cards

struct CardButton {
  int id = 0;
  std::string label;
  std::string note;           ///< small second line; may be empty
  bool main = false;
};

struct ResultSide {
  std::string name;
  int killed = 0;
  int wounded = 0;
  int vehicles = 0;
};

struct CardView {
  std::string title;          ///< "Victory"
  std::string subtitle;       ///< "You took Gao"
  Rgba color = tone::bright;
  bool sides = false;         ///< show both sides' losses
  ResultSide mine;
  ResultSide theirs;
  std::vector<CardButton> buttons;
};

/// A card in the middle of the darkened screen.
std::vector<Hit> paint_card(Image& img, TextCache& text, const CardView& v, float scale,
                            int mouse_x, int mouse_y);

}  // namespace gsg::tactical::hud
