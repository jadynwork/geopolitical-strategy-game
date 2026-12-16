#pragma once

#include "gsg/draw/image.hpp"
#include "gsg/ui/ui.hpp"

namespace gsg::draw {

/// Dark strategy-panel palette. One 5×7 face: headings are a heavier,
/// brighter draw of that face; body is the default; muted is secondary chrome.
struct UiTheme {
  Rgba background{14, 16, 20, 255};
  Rgba panel{28, 34, 42, 255};
  /// 1px panel outline. Alpha 0 draws no outline (panel fill only).
  Rgba panel_edge{64, 76, 90, 255};
  /// 1px rule under a panel heading (`Widget::divider`).
  Rgba separator{52, 62, 74, 255};
  Rgba label{214, 220, 226, 255};
  Rgba label_heading{246, 248, 250, 255};
  Rgba label_muted{158, 168, 178, 255};
  Rgba button_normal{36, 44, 54, 255};
  Rgba button_hover{62, 86, 112, 255};
  Rgba button_pressed{22, 28, 36, 255};
  Rgba button_selected{96, 78, 40, 255};
  Rgba button_selected_hover{124, 102, 52, 255};
  Rgba button_text{238, 242, 246, 255};
  Rgba button_edge{78, 92, 108, 255};
  Rgba button_edge_hover{168, 196, 220, 255};
  Rgba button_edge_selected{220, 184, 96, 255};
};

/// Paint a retained UI tree into `image` (back-to-front by z, then id).
/// Does not clear the image; call `image.clear` first if needed.
void paint_ui(Image& image, const gsg::ui::Ui& ui,
              const UiTheme& theme = {}) noexcept;

/// Build a tiny demo UI (panel + label + button), apply pointer, paint.
void paint_demo_scene(Image& image, const gsg::ui::PointerInput& pointer,
                      const UiTheme& theme = {});

/// Status panel (top-left) + controls legend (bottom-right) for samples.
void paint_controls_legend_scene(Image& image, bool legend_visible = true,
                                 const UiTheme& theme = {});

}  // namespace gsg::draw
