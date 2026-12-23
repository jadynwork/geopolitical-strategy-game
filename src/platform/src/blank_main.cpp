// The game's Windows entry point: open the window, load the borders, terrain
// and world on a worker while a loading screen shows, then hand over to
// GameApp (game_app.hpp), which runs the menus, the play screen and battles.
#include "game_app.hpp"

#ifndef GSG_UI_FONT_PATH
#define GSG_UI_FONT_PATH "data/fonts/Inter-Variable.ttf"
#define GSG_ICON_FONT_PATH "data/fonts/tabler-icons-subset.ttf"
#endif

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  using namespace gsg::app;
  try {
    gsg::platform::WindowDesc desc;
    desc.title = L"Geopolitical Strategy Game";
    desc.width = 1280;
    desc.height = 720;

    gsg::platform::Window window(desc);
    gsg::render::Renderer renderer(window.hwnd(), window.width(),
                                   window.height());
    // TrueType UI face; without it the 5x7 bitmap face stays in use.
    (void)gsg::text::load_font_file(GSG_UI_FONT_PATH);
    (void)gsg::text::load_icon_font_file(GSG_ICON_FONT_PATH);
    // Monospace faces for the war-room map labels and cards and the battle
    // HUD (one text renderer, fix log item 29).
    (void)gsg::text::load_face_file(gsg::text::Face::Mono, GSG_MONO_FONT_PATH);
    (void)gsg::text::load_face_file(gsg::text::Face::MonoBold,
                                    GSG_MONO_BOLD_FONT_PATH);


    // Heavy CPU loading runs on a worker; this thread keeps the window
    // responsive and shows progress. Renderer calls stay on this thread.
    std::atomic<const char*> load_step{"Starting"};
    auto load_future = std::async(std::launch::async, build_startup_data,
                                  std::ref(load_step));
    {
      gsg::draw::Image loading_image(window.width(), window.height());
      const auto load_t0 = std::chrono::steady_clock::now();
      // Compiling the globe's shaders holds this thread for about a second, so
      // do it while the worker is busy and not before the menu.
      present_loading_screen(renderer, loading_image, load_step.load(), 0.0);
      (void)renderer.try_init_globe_gpu();
      for (;;) {
        if (!window.pump_events()) {
          // Closed mid-load: nothing to save, and the worker cannot be
          // cancelled, so end the process instead of blocking on it.
          ExitProcess(0);
        }
        if (window.consume_resize() && !window.is_minimized()) {
          renderer.resize(window.width(), window.height());
          loading_image = gsg::draw::Image(window.width(), window.height());
        }
        if (!window.is_minimized()) {
          present_loading_screen(
              renderer, loading_image, load_step.load(),
              std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                            load_t0)
                  .count());
        }
        if (load_future.wait_for(std::chrono::milliseconds(30)) ==
            std::future_status::ready) {
          break;
        }
      }
    }
    GameApp app(window, renderer, load_future.get());  // rethrows worker exceptions
    return app.run();
  } catch (const std::exception& ex) {
    std::cerr << "Fatal: " << ex.what() << '\n';
    MessageBoxA(nullptr, ex.what(), "Geopolitical Strategy Game",
                MB_OK | MB_ICONERROR);
    return 1;
  }
}
