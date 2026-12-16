#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <Windows.h>

#include <cstdint>
#include <string>

namespace gsg::platform {

struct WindowDesc {
  std::wstring title = L"Geopolitical Strategy Game";
  int width = 1280;
  int height = 720;
};

/// Minimal Win32 window: create, pump messages, track client size, close cleanly.
class Window {
public:
  explicit Window(const WindowDesc& desc);
  ~Window();

  Window(const Window&) = delete;
  Window& operator=(const Window&) = delete;
  Window(Window&&) = delete;
  Window& operator=(Window&&) = delete;

  [[nodiscard]] HWND hwnd() const noexcept { return hwnd_; }
  [[nodiscard]] int width() const noexcept { return width_; }
  [[nodiscard]] int height() const noexcept { return height_; }
  [[nodiscard]] bool should_close() const noexcept { return should_close_; }
  [[nodiscard]] bool is_minimized() const noexcept {
    return width_ == 0 || height_ == 0;
  }

  /// Pump pending Win32 messages. Returns false when the window should quit.
  bool pump_events();

  /// True if client size changed since the last call; clears the flag.
  [[nodiscard]] bool consume_resize();

private:
  static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam,
                                   LPARAM lparam);
  LRESULT handle_message(UINT msg, WPARAM wparam, LPARAM lparam);

  HWND hwnd_ = nullptr;
  int width_ = 0;
  int height_ = 0;
  bool should_close_ = false;
  bool resized_ = false;
};

}  // namespace gsg::platform
