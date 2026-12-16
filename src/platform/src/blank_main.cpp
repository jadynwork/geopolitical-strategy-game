#include "gsg/draw/image.hpp"
#include "gsg/globe/controls.hpp"
#include "gsg/globe/mesh.hpp"
#include "gsg/globe/polyline.hpp"
#include "gsg/globe/raster.hpp"
#include "gsg/globe/shade.hpp"
#include "gsg/platform/window.hpp"
#include "gsg/render/renderer.hpp"

#include <exception>
#include <iostream>

namespace {

void redraw_globe(gsg::draw::Image& image, const gsg::globe::OrbitCamera& camera,
                  const gsg::globe::Mesh& mesh) {
  gsg::globe::draw_shaded_globe(image, camera);

  gsg::globe::WireframeStyle wire{};
  wire.clear_background = false;
  wire.line = {90, 110, 130, 255};
  gsg::globe::draw_wireframe(image, mesh, camera, wire);

  const auto path = gsg::globe::sample_test_polyline();
  gsg::globe::draw_lat_lon_polyline(image, camera, path,
                                    gsg::draw::Rgba{240, 200, 80, 255}, 1.f);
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

    gsg::draw::Image framebuffer(window.width(), window.height());
    bool dirty = true;

    while (window.pump_events()) {
      bool resized = false;
      if (window.consume_resize() && !window.is_minimized()) {
        renderer.resize(window.width(), window.height());
        framebuffer = gsg::draw::Image(window.width(), window.height());
        resized = true;
        dirty = true;
      }

      const auto pointer = window.consume_pointer();
      if (pointer.had_input) {
        gsg::globe::OrbitControlInput input{};
        input.dx = pointer.dx;
        input.dy = pointer.dy;
        input.wheel_delta = pointer.wheel_delta;
        input.primary_down = pointer.primary_down;
        gsg::globe::apply_orbit_controls(camera, input);
        dirty = true;
      }

      if (window.is_minimized()) {
        continue;
      }

      if (dirty || resized) {
        redraw_globe(framebuffer, camera, mesh);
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
