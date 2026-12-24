#include "gsg/ui/controls_legend.hpp"

#include "gsg/text/font.hpp"
#include "gsg/text/raster.hpp"

#include <algorithm>

namespace gsg::ui {
namespace {

constexpr int k_row_gap = 3;
/// Wide enough that a key does not run into its action.
constexpr int k_key_gap = 36;

int row_step() noexcept {
  return gsg::text::cell_height() + k_row_gap;
}

struct MeasuredLegend {
  int key_w = 0;
  int action_w = 0;
  int panel_w = 0;
  int panel_h = 0;
  std::vector<LegendRow> rows;
};

[[nodiscard]] MeasuredLegend measure_legend(const ControlsLegend& legend) {
  MeasuredLegend box;
  box.rows = controls_legend_rows();
  for (const auto& row : box.rows) {
    box.key_w = std::max(box.key_w, gsg::text::measure(row.key).width);
    box.action_w = std::max(box.action_w, gsg::text::measure(row.action).width);
  }
  const int text_rows = static_cast<int>(box.rows.size()) + 1;
  box.panel_w = legend.padding * 2 + box.key_w + k_key_gap + box.action_w;
  box.panel_h = legend.padding * 2 + text_rows * row_step() - k_row_gap;
  return box;
}

}  // namespace

std::vector<LegendRow> controls_legend_rows() noexcept {
  return {
      {"Drag", "Turn the globe"},
      {"Wheel", "Zoom, close up for one region"},
      {"Click", "Select a country or company"},
      {"Right-click", "Deal with a country, or move a company or fleet"},
      {"Space", "Pause or play"},
      {"2  3  4", "Day, week or month speed"},
      {"+  -", "Faster or slower"},
      {"R", "Region borders"},
      {"D", "Policy page"},
      {"C", "Recruit a company"},
      {"G", "Build mines, farms and depots"},
      {"L", "Build ships"},
      {"N", "Design a vehicle"},
      {"K", "Company card"},
      {"M  W", "Move a company, add a stop"},
      {"F  T  E", "Defend, retreat, reinforce"},
      {"V", "Tactical view of a region"},
      {"S", "Save"},
      {"Esc", "Back, then the menu"},
      {"H", "Show or hide this list"},
      {"X", "Quit"},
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

  for (std::size_t i = 0; i < box.rows.size() && i < legend.keys.size() &&
                          i < legend.labels.size();
       ++i) {
    const int x0 = panel_x + legend.padding;
    const int y = panel_y + legend.padding +
                  row_step() * (static_cast<int>(i) + 1);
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
  // Rule sits under the title and above the first key row (padding + line).
  const int divider = legend.padding + gsg::text::cell_height() + 1;
  legend.panel = ui.add_panel({0, 0, 1, 1}, legend.z_panel, divider);
  legend.title =
      ui.add_label(0, 0, "Controls", legend.z_label, TextStyle::Heading);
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
