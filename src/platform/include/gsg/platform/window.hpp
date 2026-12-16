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

/// Accumulated pointer deltas since the last consume (plain values for controls).
struct PointerFrame {
  float dx = 0.f;            ///< + right
  float dy = 0.f;            ///< + down
  float wheel_delta = 0.f;   ///< + zoom in (wheel away / up)
  bool primary_down = false; ///< Left button currently held
  bool had_input = false;    ///< Any pointer/wheel event since last consume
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

  /// Snapshot and clear pointer deltas accumulated during `pump_events`.
  [[nodiscard]] PointerFrame consume_pointer();

private:
  static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam,
                                   LPARAM lparam);
  LRESULT handle_message(UINT msg, WPARAM wparam, LPARAM lparam);

  HWND hwnd_ = nullptr;
  int width_ = 0;
  int height_ = 0;
  bool should_close_ = false;
  bool resized_ = false;

  bool primary_down_ = false;
  bool have_last_pos_ = false;
  int last_x_ = 0;
  int last_y_ = 0;
  float accum_dx_ = 0.f;
  float accum_dy_ = 0.f;
  float accum_wheel_ = 0.f;
  bool pointer_event_ = false;
};

}  // namespace gsg::platform
