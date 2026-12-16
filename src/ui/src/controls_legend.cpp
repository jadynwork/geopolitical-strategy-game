#include "gsg/ui/controls_legend.hpp"

#include "gsg/text/font.hpp"
#include "gsg/text/raster.hpp"

#include <algorithm>

namespace gsg::ui {
namespace {

constexpr int k_line_gap = 6;
constexpr int k_hint_pad = 6;

int line_step() noexcept {
  return gsg::text::k_glyph_height + k_line_gap;
}

struct LegendBox {
  int panel_w = 0;
  int panel_h = 0;
  int pad = 0;
  std::vector<std::string> lines;
};

[[nodiscard]] LegendBox measure_legend(const ControlsLegend& legend) {
  LegendBox box;
  box.lines = controls_legend_lines();
  int max_w = 0;
  for (const auto& line : box.lines) {
    max_w = std::max(max_w, gsg::text::measure(line).width);
  }
  box.pad = legend.padding;
  box.panel_w = max_w + box.pad * 2;
  box.panel_h = box.pad * 2 + static_cast<int>(box.lines.size()) * line_step() -
                k_line_gap;
  return box;
}

void place_legend_box(Ui& ui, ControlsLegend& legend, const LegendBox& box,
                      int panel_x, int panel_y, int hint_x, int hint_y) {
  (void)ui.set_bounds(legend.panel,
                      {panel_x, panel_y, box.panel_w, box.panel_h});

  for (std::size_t i = 0; i < legend.labels.size() && i < box.lines.size();
       ++i) {
    const int lx = panel_x + box.pad;
    const int ly = panel_y + box.pad + static_cast<int>(i) * line_step();
    (void)ui.set_bounds(legend.labels[i], {lx, ly, 0, 0});
    (void)ui.set_label_text(legend.labels[i], box.lines[i]);
  }

  if (legend.hint == k_invalid_id) {
    return;
  }
  const std::string hint_text = "H help";
  const auto metrics = gsg::text::measure(hint_text);
  (void)ui.set_label_text(legend.hint, hint_text);
  (void)ui.set_bounds(legend.hint, {hint_x, hint_y, 0, 0});
  if (legend.hint_panel != k_invalid_id) {
    (void)ui.set_bounds(legend.hint_panel,
                        {hint_x - k_hint_pad, hint_y - k_hint_pad,
                         metrics.width + k_hint_pad * 2,
                         metrics.height + k_hint_pad * 2});
  }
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
      "D      policy",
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

  const LegendBox box = measure_legend(legend);
  const int panel_x =
      std::max(legend.margin, width - box.panel_w - legend.margin);
  const int panel_y =
      std::max(legend.margin, height - box.panel_h - legend.margin);
  const std::string hint_text = "H help";
  const auto hint = gsg::text::measure(hint_text);
  const int hint_w = hint.width + k_hint_pad * 2;
  const int hint_h = hint.height + k_hint_pad * 2;
  const int chip_x =
      std::max(legend.margin, width - hint_w - legend.margin) + k_hint_pad;
  const int chip_y =
      std::max(legend.margin, height - hint_h - legend.margin) + k_hint_pad;
  place_legend_box(ui, legend, box, panel_x, panel_y, chip_x, chip_y);
}

void layout_controls_legend_clear(Ui& ui, ControlsLegend& legend, int width,
                                  int height, int min_x, int min_y) {
  if (legend.panel == k_invalid_id || legend.labels.empty()) {
    return;
  }

  const LegendBox box = measure_legend(legend);
  int panel_x = std::max(legend.margin, min_x);
  if (panel_x + box.panel_w > width - legend.margin) {
    panel_x = std::max(legend.margin, width - box.panel_w - legend.margin);
  }
  int panel_y = height - box.panel_h - legend.margin;
  if (panel_y < min_y) {
    panel_y = min_y;
  }
  if (panel_y + box.panel_h > height - legend.margin) {
    panel_y = std::max(min_y, height - legend.margin - box.panel_h);
  }

  const auto hint = gsg::text::measure("H help");
  const int chip_x = panel_x + k_hint_pad;
  int chip_y = height - legend.margin - hint.height - k_hint_pad;
  if (chip_y < min_y) {
    chip_y = min_y;
  }
  place_legend_box(ui, legend, box, panel_x, panel_y, chip_x, chip_y);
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
  legend.hint_panel = ui.add_panel({0, 0, 1, 1}, legend.z_panel);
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
  if (legend.hint_panel != k_invalid_id) {
    (void)ui.set_visible(legend.hint_panel, !visible);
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
