#include "gsg/ui/controls_legend.hpp"

#include "gsg/text/font.hpp"
#include "gsg/text/raster.hpp"

#include <algorithm>

namespace gsg::ui {
namespace {

constexpr int k_line_gap = 2;

int line_step() noexcept {
  return gsg::text::k_glyph_height + k_line_gap;
}

}  // namespace

std::vector<std::string> controls_legend_lines() noexcept {
  return {
      "Controls",
      "Drag   rotate",
      "Wheel  zoom",
      "Click  select",
      "R/1    regions",
      "Space  pause",
      "2/3/4  speed",
      "+/-    speed",
      "D      decisions",
      "S      save",
      "Esc    menu",
      "H      hide",
      "X      exit",
  };
}

void layout_controls_legend(Ui& ui, ControlsLegend& legend, int width,
                            int height) {
  if (legend.panel == k_invalid_id || legend.labels.empty()) {
    return;
  }

  const auto lines = controls_legend_lines();
  int max_w = 0;
  for (const auto& line : lines) {
    max_w = std::max(max_w, gsg::text::measure(line).width);
  }
  const int pad = legend.padding;
  const int panel_w = max_w + pad * 2;
  const int panel_h =
      pad * 2 + static_cast<int>(lines.size()) * line_step() - k_line_gap;
  const int panel_x = std::max(legend.margin, width - panel_w - legend.margin);
  const int panel_y =
      std::max(legend.margin, height - panel_h - legend.margin);

  (void)ui.set_bounds(legend.panel, {panel_x, panel_y, panel_w, panel_h});

  for (std::size_t i = 0; i < legend.labels.size() && i < lines.size(); ++i) {
    const int lx = panel_x + pad;
    const int ly = panel_y + pad + static_cast<int>(i) * line_step();
    (void)ui.set_bounds(legend.labels[i], {lx, ly, 0, 0});
    (void)ui.set_label_text(legend.labels[i], lines[i]);
  }

  if (legend.hint != k_invalid_id) {
    const std::string hint_text = "H help";
    const auto metrics = gsg::text::measure(hint_text);
    const int hx =
        std::max(legend.margin, width - metrics.width - legend.margin);
    const int hy =
        std::max(legend.margin, height - metrics.height - legend.margin);
    (void)ui.set_bounds(legend.hint, {hx, hy, 0, 0});
    (void)ui.set_label_text(legend.hint, hint_text);
  }
}

void build_controls_legend(Ui& ui, ControlsLegend& legend, int width,
                           int height) {
  legend.labels.clear();
  legend.panel = ui.add_panel({0, 0, 1, 1}, legend.z_panel);
  const auto lines = controls_legend_lines();
  legend.labels.reserve(lines.size());
  for (const auto& line : lines) {
    legend.labels.push_back(ui.add_label(0, 0, line, legend.z_label));
  }
  legend.hint = ui.add_label(0, 0, "H help", legend.z_hint);
  legend.visible = true;
  layout_controls_legend(ui, legend, width, height);
  set_controls_legend_visible(ui, legend, true);
}

void set_controls_legend_visible(Ui& ui, ControlsLegend& legend, bool visible) {
  legend.visible = visible;
  (void)ui.set_visible(legend.panel, visible);
  for (const auto id : legend.labels) {
    (void)ui.set_visible(id, visible);
  }
  if (legend.hint != k_invalid_id) {
    // Hint only when the full legend is hidden.
    (void)ui.set_visible(legend.hint, !visible);
  }
}

bool toggle_controls_legend(Ui& ui, ControlsLegend& legend) {
  set_controls_legend_visible(ui, legend, !legend.visible);
  return legend.visible;
}

}  // namespace gsg::ui
