#include "gsg/platform/window.hpp"
#include "gsg/render/renderer.hpp"

#include <exception>
#include <iostream>

namespace {

/// Flat sober charcoal — not a brand accent, just an empty viewport.
constexpr gsg::render::ClearColor k_clear{0.09f, 0.10f, 0.11f, 1.0f};

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  try {
    gsg::platform::WindowDesc desc;
    desc.title = L"Geopolitical Strategy Game — blank DX12";
    desc.width = 1280;
    desc.height = 720;

    gsg::platform::Window window(desc);
    gsg::render::Renderer renderer(window.hwnd(), window.width(),
                                   window.height());

    while (window.pump_events()) {
      if (window.consume_resize() && !window.is_minimized()) {
        renderer.resize(window.width(), window.height());
      }
      if (!window.is_minimized()) {
        renderer.render_frame(k_clear);
      }
    }
    return 0;
  } catch (const std::exception& ex) {
    std::cerr << "Fatal: " << ex.what() << '\n';
    MessageBoxA(nullptr, ex.what(), "Geopolitical Strategy Game",
                MB_OK | MB_ICONERROR);
    return 1;
  }
}
