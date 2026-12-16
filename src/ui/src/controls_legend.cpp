#include "gsg/ui/controls_legend.hpp"

#include "gsg/text/font.hpp"
#include "gsg/text/raster.hpp"

#include <algorithm>

namespace gsg::ui {
namespace {

constexpr int k_row_gap = 8;
constexpr int k_key_gap = 20;
constexpr int k_col_gap = 24;

int row_step() noexcept {
  return gsg::text::k_glyph_height + k_row_gap;
}

struct MeasuredLegend {
  int key_w = 0;
  int action_w = 0;
  int pair_w = 0;
  int panel_w = 0;
  int panel_h = 0;
  int rows_per_col = 0;
  std::vector<LegendRow> rows;
};

[[nodiscard]] MeasuredLegend measure_legend(const ControlsLegend& legend) {
  MeasuredLegend box;
  box.rows = controls_legend_rows();
  for (const auto& row : box.rows) {
    box.key_w = std::max(box.key_w, gsg::text::measure(row.key).width);
    box.action_w = std::max(box.action_w, gsg::text::measure(row.action).width);
  }
  box.pair_w = box.key_w + k_key_gap + box.action_w;
  const int columns = box.rows.size() > 6 ? 2 : 1;
  box.rows_per_col =
      columns == 1
          ? static_cast<int>(box.rows.size())
          : static_cast<int>((box.rows.size() + 1) / 2);
  const int text_rows = box.rows_per_col + 1;  // title, then entries
  box.panel_w = legend.padding * 2 + box.pair_w * columns +
                (columns > 1 ? k_col_gap : 0);
  box.panel_h =
      legend.padding * 2 + text_rows * row_step() - k_row_gap;
  return box;
}

}  // namespace

std::vector<LegendRow> controls_legend_rows() noexcept {
  return {
      {"Drag", "rotate"}, {"Wheel", "zoom"},   {"Click", "select"},
      {"R/1", "regions"}, {"Space", "pause"},  {"2/3/4", "speed"},
      {"+/-", "speed"},   {"D", "policy"},     {"S", "save"},
      {"Esc", "menu"},    {"H", "show"},       {"X", "exit"},
  };
}

void layout_controls_legend(Ui& ui, ControlsLegend& legend, int width,
                            int height) {
  if (legend.panel == k_invalid_id) {
    return;
  }
  const MeasuredLegend box = measure_legend(legend);
  const int panel_x =
      std::max(legend.margin, width - box.panel_w - legend.margin);
  const int panel_y =
      std::max(legend.margin, height - box.panel_h - legend.margin);
  (void)ui.set_bounds(legend.panel,
                      {panel_x, panel_y, box.panel_w, box.panel_h});
  (void)ui.set_label_text(legend.title, "Controls");
  (void)ui.set_bounds(legend.title,
                      {panel_x + legend.padding, panel_y + legend.padding, 0,
                       0});

  const int columns = box.rows.size() > 6 ? 2 : 1;
  for (std::size_t i = 0; i < box.rows.size() && i < legend.keys.size() &&
                          i < legend.labels.size();
       ++i) {
    const int column = columns == 1 ? 0 : static_cast<int>(i) / box.rows_per_col;
    const int row = static_cast<int>(i) % box.rows_per_col;
    const int x0 = panel_x + legend.padding +
                   column * (box.pair_w + k_col_gap);
    const int y =
        panel_y + legend.padding + row_step() * (row + 1);
    (void)ui.set_label_text(legend.keys[i], box.rows[i].key);
    (void)ui.set_label_text(legend.labels[i], box.rows[i].action);
    (void)ui.set_bounds(legend.keys[i], {x0, y, 0, 0});
    (void)ui.set_bounds(legend.labels[i],
                        {x0 + box.key_w + k_key_gap, y, 0, 0});
  }
}

void build_controls_legend(Ui& ui, ControlsLegend& legend, int width,
                           int height) {
  legend.keys.clear();
  legend.labels.clear();
  legend.panel = ui.add_panel({0, 0, 1, 1}, legend.z_panel);
  legend.title = ui.add_label(0, 0, "Controls", legend.z_label);
  const auto rows = controls_legend_rows();
  legend.keys.reserve(rows.size());
  legend.labels.reserve(rows.size());
  for (const auto& row : rows) {
    legend.keys.push_back(ui.add_label(0, 0, row.key, legend.z_label));
    legend.labels.push_back(ui.add_label(0, 0, row.action, legend.z_label));
  }
  legend.visible = false;
  layout_controls_legend(ui, legend, width, height);
  set_controls_legend_visible(ui, legend, false);
}

void set_controls_legend_visible(Ui& ui, ControlsLegend& legend, bool visible) {
  legend.visible = visible;
  (void)ui.set_visible(legend.panel, visible);
  (void)ui.set_visible(legend.title, visible);
  for (const auto id : legend.keys) {
    (void)ui.set_visible(id, visible);
  }
  for (const auto id : legend.labels) {
    (void)ui.set_visible(id, visible);
  }
}

bool toggle_controls_legend(Ui& ui, ControlsLegend& legend) {
  set_controls_legend_visible(ui, legend, !legend.visible);
  return legend.visible;
}

}  // namespace gsg::ui
