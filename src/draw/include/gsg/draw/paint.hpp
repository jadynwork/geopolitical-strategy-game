#pragma once

#include "gsg/draw/image.hpp"
#include "gsg/ui/ui.hpp"

namespace gsg::draw {

struct UiTheme {
  Rgba background{32, 34, 36, 255};
  Rgba panel{48, 52, 56, 255};
  /// 1px panel outline. Alpha 0 draws no outline (panel fill only).
  Rgba panel_edge{0, 0, 0, 0};
  Rgba label{220, 220, 220, 255};
  Rgba button_normal{70, 90, 110, 255};
  Rgba button_hover{90, 120, 150, 255};
  Rgba button_pressed{50, 70, 90, 255};
  Rgba button_text{240, 240, 240, 255};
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
