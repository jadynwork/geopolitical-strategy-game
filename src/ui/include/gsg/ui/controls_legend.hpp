#pragma once

#include "gsg/ui/ui.hpp"

#include <string>
#include <vector>

namespace gsg::ui {

/// Compact on-screen controls legend (solid panel + labels). Uses the retained
/// UI layer and built-in bitmap text. The play screen docks it beside the
/// left column so it does not sit on the open globe. H toggles it.
struct ControlsLegend {
  WidgetId panel = k_invalid_id;
  std::vector<WidgetId> labels;
  /// Tiny "H help" cue shown only while the full legend is hidden.
  WidgetId hint = k_invalid_id;
  /// Solid backing for the H cue, so the hint is not bare text on the globe.
  WidgetId hint_panel = k_invalid_id;
  bool visible = true;

  /// Margin from the chosen corner (pixels).
  int margin = 8;
  int padding = 8;
  int z_panel = 20;
  int z_label = 21;
  int z_hint = 21;
};

/// Control lines shown in the legend (ASCII, single-line bitmap font).
[[nodiscard]] std::vector<std::string> controls_legend_lines() noexcept;

/// Create legend widgets on `ui`. The default position is the bottom-right.
/// `layout_controls_legend_clear` docks it beside the left panels instead.
void build_controls_legend(Ui& ui, ControlsLegend& legend, int width,
                           int height);

/// Reposition an existing legend after a resize (bottom-right).
void layout_controls_legend(Ui& ui, ControlsLegend& legend, int width,
                            int height);

/// Place the legend in the open area to the right of the left panels
/// (`min_x`) and below the top bar (`min_y`), bottom-aligned. Keeps the
/// solid panel off the far side of the globe. H still toggles it.
void layout_controls_legend_clear(Ui& ui, ControlsLegend& legend, int width,
                                  int height, int min_x, int min_y);

/// Show or hide the full legend; when hidden, shows the small H hint instead.
void set_controls_legend_visible(Ui& ui, ControlsLegend& legend, bool visible);

/// Toggle visibility; returns the new `legend.visible` state.
bool toggle_controls_legend(Ui& ui, ControlsLegend& legend);

}  // namespace gsg::ui
