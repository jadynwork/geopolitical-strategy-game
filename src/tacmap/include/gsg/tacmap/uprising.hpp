#pragma once

// Civil war on the map: the towns a revolt is fought over, marked with who
// holds them, and the card that says why a region rose and how it stands.
// Pure drawing from plain view structs, in the war room's card style.

#include "gsg/tacmap/canvas.hpp"
#include "gsg/tacmap/panels.hpp"

#include <string>
#include <vector>

namespace gsg::tacmap {

/// A town or district of a region in revolt.
struct TownMarker {
  Pt at;
  std::string name;
  bool rebels = false;
  bool fighting = false;  ///< a battle is on here
};

/// Red for the rebels, cyan for the player. Names keep off `avoid` (company
/// badges) and each other; one with no room is left out, so list the most
/// important town first. `names` false draws the marks alone (the view from
/// far out). A town with a battle on shows only its name: the battle marker
/// is drawn there.
void paint_towns(draw::Image& image, const std::vector<TownMarker>& towns, bool names,
                 const std::vector<RectF>& avoid = {}, float scale = 1.f);

/// Moves marks that would sit on each other or on `fixed` points apart, at
/// least `gap` pixels, each in the direction it already lies.
void spread_towns(std::vector<TownMarker>& towns, const std::vector<Pt>& fixed, float gap);

struct UprisingCause {
  std::string text;      ///< "Unemployment"
  float share01 = 0.f;
  bool growing = false;  ///< still making it worse
};

struct UprisingPanelView {
  std::string title;     ///< "Revolt in Gombe"
  std::string subtitle;  ///< "Civil war, day 34"
  struct Town {
    std::string name;
    bool rebels = false;
  };
  std::vector<Town> towns;
  std::string stake;     ///< "They break away in 26 days if they take every town"
  Rgba stake_color = k_tone_warn;
  std::vector<UprisingCause> causes;
  std::string advice;    ///< "Bring unemployment down and support drains away"
  std::string action;    ///< main button; empty = none
  int action_id = 0;
  bool hovered = false;
  std::string action_note;
};

[[nodiscard]] float uprising_panel_height(const UprisingPanelView& view);
/// Same units as the other cards: `area` and the hits are in layout pixels.
std::vector<ButtonHit> paint_uprising_panel(draw::Image& image, RectF area,
                                            const UprisingPanelView& view, float scale = 1.f);

} // namespace gsg::tacmap
