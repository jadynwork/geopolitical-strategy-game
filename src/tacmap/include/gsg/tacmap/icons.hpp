#pragma once

// Military map icons, drawn as vector shapes (in-house art, no icon font).

#include "gsg/tacmap/canvas.hpp"

namespace gsg::tacmap {

enum class Glyph : std::uint8_t {
  Infantry,     // NATO box with a cross
  Mechanized,   // shield emblem with a chevron
  Armored,      // tank side view
  Recon,        // eye with a slash
  Artillery,    // howitzer
  AntiTank,     // NATO box with an inverted V
  Headquarters, // columned building
  Militia,      // rifle
  Swords,       // crossed swords (contact)
  Grid,         // 3x3 tactical grid (fight manually)
  Oil,          // derrick
  Gas,          // flame
  Minerals,     // pick and ore
  Farmland,     // wheat
  Timber,       // tree
  Tourism,      // beach umbrella
  Move,         // arrow
  Defend,       // shield
  Retreat,      // arrow turning back
  Reinforce,    // plus
  Waypoint,     // map pin
  Recruit,      // flag on a pole
  Star,         // five-pointed star (a favored company)
  Company,      // three chevrons (rank)
  Design,       // pencil over a baseline
  Speed,        // double arrow
  Transport,    // ship with a cargo deck
  Warship,      // ship with a gun and mast
};

/// Draws `glyph` centred in a square of side `size` at `c`.
void draw_glyph(Canvas& cv, Glyph glyph, Pt c, float size, Rgba color);

/// Heraldic shield outline (flat top, chamfered corners, pointed foot),
/// `w` wide and `h` tall, top-left at (x, y).
[[nodiscard]] Polygon shield_shape(float x, float y, float w, float h);

/// Shield badge: dark fill, coloured double edge, soft glow, icon inside.
void draw_shield_badge(Canvas& cv, Pt center, float height, Glyph glyph, Rgba accent,
                       bool highlighted);

/// Unit flag (region view): a rectangular field `height` tall and
/// 1.3 * height wide whose top-left corner hangs from `pole_top`, with the
/// unit glyph on it. The pole itself is drawn by the caller.
void draw_flag_badge(Canvas& cv, Pt pole_top, float height, Glyph glyph, Rgba accent,
                     bool highlighted);
/// Small 3D-ish miniature standing on the map at a ground point: a soldier
/// (infantry kinds) or a vehicle (armour kinds), seen from above at an angle.
enum class Miniature : std::uint8_t { Soldier, Tank, Apc, Gun, Technical, Ship };
void draw_miniature(Canvas& cv, Miniature kind, Pt ground, float scale, Rgba tint, bool facing_left);

} // namespace gsg::tacmap
