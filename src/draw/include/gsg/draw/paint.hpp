#pragma once

#include "gsg/draw/image.hpp"
#include "gsg/ui/ui.hpp"

namespace gsg::draw {

/// Dark strategy-panel palette. Headings use the same face, drawn heavier and
/// brighter; body is the default; muted is secondary chrome.
struct UiTheme {
  Rgba background{11, 14, 19, 255};
  Rgba panel{22, 28, 37, 255};
  /// 1px panel outline. Alpha 0 draws no outline (panel fill only).
  Rgba panel_edge{48, 60, 76, 255};
  /// 1px rule under a panel heading (`Widget::divider`).
  Rgba separator{44, 56, 70, 255};
  Rgba label{206, 214, 224, 255};
  Rgba label_heading{244, 247, 251, 255};
  Rgba label_muted{138, 150, 164, 255};
  /// Values read as good, a warning, or bad (TextStyle::Good and so on).
  Rgba label_good{120, 210, 150, 255};
  Rgba label_warning{238, 186, 80, 255};
  Rgba label_bad{236, 110, 110, 255};
  /// Cyan accent for card titles (TextStyle::Accent).
  Rgba label_accent{120, 210, 240, 255};
  /// Level bars (WidgetKind::Bar): the empty track and the plain fill.
  Rgba bar_track{42, 52, 66, 255};
  Rgba bar{96, 150, 214, 255};
  Rgba button_normal{30, 40, 52, 255};
  Rgba button_hover{44, 72, 104, 255};
  Rgba button_pressed{18, 24, 32, 255};
  Rgba button_selected{74, 98, 136, 255};
  Rgba button_selected_hover{92, 120, 162, 255};
  Rgba button_text{236, 241, 247, 255};
  Rgba button_edge{62, 78, 98, 255};
  Rgba button_edge_hover{122, 168, 220, 255};
  Rgba button_edge_selected{120, 176, 232, 255};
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
