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

  /// Latest client pointer position (updated on move / press / release).
  int x = 0;
  int y = 0;
  /// True once the current press has moved past the click-slop threshold.
  bool dragging = false;

  /// True if the left button was released with little movement (not a drag).
  bool click = false;
  int click_x = 0;  ///< Client coords of the click
  int click_y = 0;
  /// Right button released without a drag (move order on the map).
  bool right_click = false;
  int right_click_x = 0;
  int right_click_y = 0;
  /// Right or middle button held and dragged: turns and tilts the map
  /// camera. Deltas since the last consume (+ right / + down).
  bool secondary_down = false;
  float turn_dx = 0.f;
  float turn_dy = 0.f;
};

/// Camera keys held right now (not edges): arrows pan, [ and ] turn,
/// Page Up / Page Down tilt.
struct HeldKeys {
  bool left = false;
  bool right = false;
  bool up = false;
  bool down = false;
  bool turn_left = false;
  bool turn_right = false;
  bool tilt_up = false;
  bool tilt_down = false;
  [[nodiscard]] bool any() const noexcept {
    return left || right || up || down || turn_left || turn_right || tilt_up || tilt_down;
  }
};

/// Keyboard edges since the last consume.
struct KeyFrame {
  bool had_input = false;
  /// True once per physical press of R / 1 (toggle ADM1 region borders).
  bool toggle_adm1 = false;
  /// Space — pause / resume simulation time.
  bool toggle_pause = false;
  /// Digits 2 / 3 / 4 — set speed to 1 / 7 / 30 days per second.
  bool speed_1 = false;
  bool speed_7 = false;
  bool speed_30 = false;
  /// + / = — next faster preset; - / _ — next slower.
  bool speed_faster = false;
  bool speed_slower = false;
  /// H — show / hide the on-screen controls legend.
  bool toggle_legend = false;
  /// D — show / hide the in-game policy and diplomacy panels.
  bool toggle_decisions = false;
  /// S — save the current game (in-game only).
  bool save_game = false;
  /// Escape — return to the main menu (in-game) or back from country select.
  bool menu_back = false;
  /// X — request application exit.
  bool quit = false;
  /// Military command letter pressed this frame (M F T E W C G), else 0.
  char command = 0;
  /// Home — reset the map camera (north up, default lean).
  bool reset_view = false;
  /// Every key pressed since the last consume, in order: letters (upper
  /// case), digits, '\t' (Tab), '\r' (Enter) and 27 (Escape). Screens that
  /// need raw keys (the tactical battle) read this instead of the flags above.
  std::string pressed;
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

  /// Snapshot and clear pointer deltas / click flags from `pump_events`.
  [[nodiscard]] PointerFrame consume_pointer();

  /// Snapshot and clear key edges from `pump_events`.
  [[nodiscard]] KeyFrame consume_keys();
  /// Camera keys held right now.
  [[nodiscard]] const HeldKeys& held_keys() const noexcept { return held_; }

  /// While on, the letter and digit hotkeys are off (so typing a search does
  /// not toggle the game), and typed characters are collected for
  /// consume_typed_text(). Escape still sets KeyFrame::menu_back.
  void set_text_input(bool on) noexcept { text_input_ = on; }

  /// Printable ASCII typed since the last call, with '\b' for Backspace and
  /// '\r' for Enter. Only collected while set_text_input(true).
  [[nodiscard]] std::string consume_typed_text();

  /// Ask the window to close (posts WM_CLOSE). Used by the X key.
  void request_close();

private:
  static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam,
                                   LPARAM lparam);
  LRESULT handle_message(UINT msg, WPARAM wparam, LPARAM lparam);

  static constexpr float k_click_slop_px = 4.f;

  HWND hwnd_ = nullptr;
  int width_ = 0;
  int height_ = 0;
  bool should_close_ = false;
  bool resized_ = false;

  bool primary_down_ = false;
  bool secondary_down_ = false;
  bool secondary_drag_ = false;
  float secondary_dist_ = 0.f;
  float accum_turn_dx_ = 0.f;
  float accum_turn_dy_ = 0.f;
  HeldKeys held_{};
  bool pending_reset_view_ = false;
  bool have_last_pos_ = false;
  bool gesture_is_drag_ = false;
  int press_x_ = 0;
  int press_y_ = 0;
  int last_x_ = 0;
  int last_y_ = 0;
  float gesture_dist_ = 0.f;
  float accum_dx_ = 0.f;
  float accum_dy_ = 0.f;
  float accum_wheel_ = 0.f;
  bool pointer_event_ = false;
  bool pending_click_ = false;
  bool pending_right_click_ = false;
  int pending_right_x_ = 0;
  int pending_right_y_ = 0;
  char pending_command_ = 0;
  int pending_click_x_ = 0;
  int pending_click_y_ = 0;

  bool key_event_ = false;
  std::string pressed_keys_;
  bool pending_toggle_adm1_ = false;
  bool pending_toggle_pause_ = false;
  bool pending_speed_1_ = false;
  bool pending_speed_7_ = false;
  bool pending_speed_30_ = false;
  bool pending_speed_faster_ = false;
  bool pending_speed_slower_ = false;
  bool pending_toggle_legend_ = false;
  bool pending_toggle_decisions_ = false;
  bool pending_save_game_ = false;
  bool pending_menu_back_ = false;
  bool text_input_ = false;
  std::string typed_text_;
  bool pending_quit_ = false;
};

}  // namespace gsg::platform
