#pragma once

#include "gsg/ui/ui.hpp"

#include <string>
#include <vector>

namespace gsg::ui {

/// One controls row: the key in its own column, the action in the next.
struct LegendRow {
  std::string key;
  std::string action;
};

/// Compact controls legend. Hidden until H is pressed, because the play
/// screen has no strip that is neither a left panel nor the globe.
/// While open it is an opaque panel; each key is a separate label from
/// its action.
struct ControlsLegend {
  WidgetId panel = k_invalid_id;
  WidgetId title = k_invalid_id;
  std::vector<WidgetId> keys;
  std::vector<WidgetId> labels;
  bool visible = false;

  /// Margin from the chosen corner (pixels).
  int margin = 12;
  int padding = 10;
  int z_panel = 20;
  int z_label = 21;
};

/// Key and action for each control. H shows or hides this legend.
[[nodiscard]] std::vector<LegendRow> controls_legend_rows() noexcept;

/// Create the legend on `ui`, hidden. Laid out in the bottom-right so that,
/// when H shows it, it does not sit on the left panels.
void build_controls_legend(Ui& ui, ControlsLegend& legend, int width,
                           int height);

/// Reposition an existing legend after a resize. Does not change visibility.
void layout_controls_legend(Ui& ui, ControlsLegend& legend, int width,
                            int height);

/// Show or hide the legend. Hidden draws nothing, so the globe stays clear.
void set_controls_legend_visible(Ui& ui, ControlsLegend& legend, bool visible);

/// Toggle visibility; returns the new `legend.visible` state.
bool toggle_controls_legend(Ui& ui, ControlsLegend& legend);

}  // namespace gsg::ui
