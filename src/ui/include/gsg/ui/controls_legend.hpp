#pragma once

#include "gsg/ui/ui.hpp"

#include <string>
#include <vector>

namespace gsg::ui {

/// Compact on-screen controls legend (panel + labels). Uses the retained UI
/// layer and built-in bitmap text. Place in a corner away from the status panel.
struct ControlsLegend {
  WidgetId panel = k_invalid_id;
  std::vector<WidgetId> labels;
  /// Tiny "H help" cue shown only while the full legend is hidden.
  WidgetId hint = k_invalid_id;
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

/// Create legend widgets on `ui`. Positions for a `width`×`height` framebuffer
/// in the bottom-right corner (status panel stays top-left).
void build_controls_legend(Ui& ui, ControlsLegend& legend, int width,
                           int height);

/// Reposition an existing legend after a resize.
void layout_controls_legend(Ui& ui, ControlsLegend& legend, int width,
                            int height);

/// Show or hide the full legend; when hidden, shows the small H hint instead.
void set_controls_legend_visible(Ui& ui, ControlsLegend& legend, bool visible);

/// Toggle visibility; returns the new `legend.visible` state.
bool toggle_controls_legend(Ui& ui, ControlsLegend& legend);

}  // namespace gsg::ui
