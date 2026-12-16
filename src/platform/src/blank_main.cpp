#include "gsg/draw/image.hpp"
#include "gsg/draw/paint.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/controls.hpp"
#include "gsg/globe/mesh.hpp"
#include "gsg/globe/pick.hpp"
#include "gsg/globe/polyline.hpp"
#include "gsg/globe/raster.hpp"
#include "gsg/globe/shade.hpp"
#include "gsg/platform/window.hpp"
#include "gsg/render/renderer.hpp"
#include "gsg/ui/ui.hpp"

#include <cmath>
#include <cstdio>
#include <exception>
#include <iostream>
#include <optional>
#include <string>

namespace {

void draw_marker(gsg::draw::Image& image, int cx, int cy,
                 gsg::draw::Rgba color) {
  // Small crosshair + center pixel.
  image.fill_rect(cx - 4, cy - 1, 9, 3, color);
  image.fill_rect(cx - 1, cy - 4, 3, 9, color);
}

void redraw_scene(gsg::draw::Image& image, const gsg::globe::OrbitCamera& camera,
                  const gsg::globe::Mesh& mesh,
                  const std::optional<gsg::globe::GlobeHit>& selection,
                  gsg::ui::Ui& status_ui, gsg::ui::WidgetId status_label) {
  gsg::globe::draw_shaded_globe(image, camera);

  gsg::globe::WireframeStyle wire{};
  wire.clear_background = false;
  wire.line = {90, 110, 130, 255};
  gsg::globe::draw_wireframe(image, mesh, camera, wire);

  const auto path = gsg::globe::sample_test_polyline();
  gsg::globe::draw_lat_lon_polyline(image, camera, path,
                                    gsg::draw::Rgba{240, 200, 80, 255}, 1.f);

  if (selection) {
    const float aspect = static_cast<float>(image.width()) /
                         static_cast<float>(image.height());
    const auto vp = camera.view_projection_matrix(aspect);
    float px = 0.f;
    float py = 0.f;
    if (gsg::globe::project_to_pixel(vp, selection->point, image.width(),
                                     image.height(), px, py)) {
      draw_marker(image, static_cast<int>(std::lround(px)),
                  static_cast<int>(std::lround(py)),
                  gsg::draw::Rgba{255, 80, 80, 255});
    }
  }

  if (selection) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "Lat %+.2f  Lon %+.2f",
                  selection->latitude_deg, selection->longitude_deg);
    (void)status_ui.set_label_text(status_label, buf);
  } else {
    (void)status_ui.set_label_text(status_label, "No selection");
  }

  gsg::draw::UiTheme theme{};
  theme.panel = {28, 32, 38, 255};
  theme.label = {230, 230, 230, 255};
  gsg::draw::paint_ui(image, status_ui, theme);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  try {
    gsg::platform::WindowDesc desc;
    desc.title = L"Geopolitical Strategy Game";
    desc.width = 1280;
    desc.height = 720;

    gsg::platform::Window window(desc);
    gsg::render::Renderer renderer(window.hwnd(), window.width(),
                                   window.height());

    gsg::globe::OrbitCamera camera;
    camera.distance = 2.8f;
    const auto mesh = gsg::globe::make_uv_sphere(16, 24, 1.f);

    gsg::ui::Ui status_ui;
    (void)status_ui.add_panel({8, 8, 200, 28}, /*z=*/10);
    const auto status_label =
        status_ui.add_label(16, 16, "No selection", /*z=*/11);

    std::optional<gsg::globe::GlobeHit> selection;

    gsg::draw::Image framebuffer(window.width(), window.height());
    bool dirty = true;

    while (window.pump_events()) {
      if (window.consume_resize() && !window.is_minimized()) {
        renderer.resize(window.width(), window.height());
        framebuffer = gsg::draw::Image(window.width(), window.height());
        dirty = true;
      }

      const auto pointer = window.consume_pointer();
      if (pointer.had_input) {
        // Orbit only while dragging (or wheel). Clicks must not rotate.
        const bool drag_orbit =
            pointer.primary_down &&
            (std::fabs(pointer.dx) > 0.f || std::fabs(pointer.dy) > 0.f);
        if (drag_orbit || pointer.wheel_delta != 0.f) {
          gsg::globe::OrbitControlInput input{};
          input.dx = drag_orbit ? pointer.dx : 0.f;
          input.dy = drag_orbit ? pointer.dy : 0.f;
          input.wheel_delta = pointer.wheel_delta;
          input.primary_down = drag_orbit;
          gsg::globe::apply_orbit_controls(camera, input);
          dirty = true;
        }

        if (pointer.click) {
          const auto hit =
              gsg::globe::pick_globe(camera, pointer.click_x, pointer.click_y,
                                    window.width(), window.height(), 1.f);
          if (hit) {
            selection = hit;
          } else {
            selection = std::nullopt;
          }
          dirty = true;
        }
      }

      if (window.is_minimized()) {
        continue;
      }

      if (dirty) {
        redraw_scene(framebuffer, camera, mesh, selection, status_ui,
                     status_label);
        dirty = false;
      }

      renderer.present_rgba(framebuffer.bytes().data(), framebuffer.width(),
                            framebuffer.height());
    }
    return 0;
  } catch (const std::exception& ex) {
    std::cerr << "Fatal: " << ex.what() << '\n';
    MessageBoxA(nullptr, ex.what(), "Geopolitical Strategy Game",
                MB_OK | MB_ICONERROR);
    return 1;
  }
}
