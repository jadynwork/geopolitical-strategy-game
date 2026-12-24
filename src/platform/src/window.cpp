#include "gsg/platform/window.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace gsg::platform {
namespace {

constexpr const wchar_t* k_window_class = L"GsgMainWindowClass";

void throw_last_error(const char* what) {
  const DWORD code = GetLastError();
  throw std::runtime_error(std::string(what) + " (Win32 error " +
                           std::to_string(code) + ")");
}

}  // namespace

Window::Window(const WindowDesc& desc) {
  if (desc.width <= 0 || desc.height <= 0) {
    throw std::invalid_argument("WindowDesc width/height must be positive");
  }

  HINSTANCE instance = GetModuleHandleW(nullptr);
  if (!instance) {
    throw_last_error("GetModuleHandleW failed");
  }

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = &Window::wnd_proc;
  wc.hInstance = instance;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = nullptr;
  wc.lpszClassName = k_window_class;

  const ATOM atom = RegisterClassExW(&wc);
  if (!atom && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
    throw_last_error("RegisterClassExW failed");
  }

  RECT rect{0, 0, desc.width, desc.height};
  AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);

  hwnd_ = CreateWindowExW(
      0, k_window_class, desc.title.c_str(), WS_OVERLAPPEDWINDOW,
      CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left,
      rect.bottom - rect.top, nullptr, nullptr, instance, this);
  if (!hwnd_) {
    throw_last_error("CreateWindowExW failed");
  }

  width_ = desc.width;
  height_ = desc.height;

  ShowWindow(hwnd_, SW_SHOW);
  UpdateWindow(hwnd_);
}

Window::~Window() {
  if (hwnd_) {
    DestroyWindow(hwnd_);
    hwnd_ = nullptr;
  }
}

bool Window::pump_events() {
  MSG msg{};
  while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
    if (msg.message == WM_QUIT) {
      should_close_ = true;
      break;
    }
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  return !should_close_;
}

bool Window::consume_resize() {
  const bool changed = resized_;
  resized_ = false;
  return changed;
}

PointerFrame Window::consume_pointer() {
  PointerFrame frame{};
  frame.dx = accum_dx_;
  frame.dy = accum_dy_;
  frame.wheel_delta = accum_wheel_;
  frame.primary_down = primary_down_;
  frame.had_input = pointer_event_ || pending_click_;
  frame.x = last_x_;
  frame.y = last_y_;
  frame.dragging = gesture_is_drag_;
  frame.click = pending_click_;
  frame.click_x = pending_click_x_;
  frame.click_y = pending_click_y_;
  frame.right_click = pending_right_click_;
  frame.right_click_x = pending_right_x_;
  frame.right_click_y = pending_right_y_;
  pending_right_click_ = false;
  frame.secondary_down = secondary_down_;
  frame.turn_dx = accum_turn_dx_;
  frame.turn_dy = accum_turn_dy_;
  frame.had_input = frame.had_input || accum_turn_dx_ != 0.f || accum_turn_dy_ != 0.f;
  accum_turn_dx_ = 0.f;
  accum_turn_dy_ = 0.f;
  accum_dx_ = 0.f;
  accum_dy_ = 0.f;
  accum_wheel_ = 0.f;
  pointer_event_ = false;
  pending_click_ = false;
  return frame;
}

std::string Window::consume_typed_text() {
  std::string out;
  out.swap(typed_text_);
  return out;
}

KeyFrame Window::consume_keys() {
  KeyFrame frame{};
  frame.had_input = key_event_;
  frame.toggle_adm1 = pending_toggle_adm1_;
  frame.toggle_pause = pending_toggle_pause_;
  frame.speed_1 = pending_speed_1_;
  frame.speed_7 = pending_speed_7_;
  frame.speed_30 = pending_speed_30_;
  frame.speed_faster = pending_speed_faster_;
  frame.speed_slower = pending_speed_slower_;
  frame.toggle_legend = pending_toggle_legend_;
  frame.toggle_decisions = pending_toggle_decisions_;
  frame.save_game = pending_save_game_;
  frame.menu_back = pending_menu_back_;
  frame.quit = pending_quit_;
  frame.command = pending_command_;
  pending_command_ = 0;
  frame.reset_view = pending_reset_view_;
  pending_reset_view_ = false;
  frame.pressed.swap(pressed_keys_);
  pressed_keys_.clear();
  key_event_ = false;
  pending_toggle_adm1_ = false;
  pending_toggle_pause_ = false;
  pending_speed_1_ = false;
  pending_speed_7_ = false;
  pending_speed_30_ = false;
  pending_speed_faster_ = false;
  pending_speed_slower_ = false;
  pending_toggle_legend_ = false;
  pending_toggle_decisions_ = false;
  pending_save_game_ = false;
  pending_menu_back_ = false;
  pending_quit_ = false;
  return frame;
}

void Window::request_close() {
  if (hwnd_) {
    PostMessageW(hwnd_, WM_CLOSE, 0, 0);
  } else {
    should_close_ = true;
  }
}

LRESULT CALLBACK Window::wnd_proc(HWND hwnd, UINT msg, WPARAM wparam,
                                  LPARAM lparam) {
  Window* self = nullptr;
  if (msg == WM_NCCREATE) {
    auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
    self = static_cast<Window*>(create->lpCreateParams);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    self->hwnd_ = hwnd;
  } else {
    self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  }

  if (self) {
    return self->handle_message(msg, wparam, lparam);
  }
  return DefWindowProcW(hwnd, msg, wparam, lparam);
}

LRESULT Window::handle_message(UINT msg, WPARAM wparam, LPARAM lparam) {
  switch (msg) {
    case WM_SIZE: {
      width_ = static_cast<int>(LOWORD(lparam));
      height_ = static_cast<int>(HIWORD(lparam));
      resized_ = true;
      return 0;
    }
    case WM_LBUTTONDOWN: {
      primary_down_ = true;
      pointer_event_ = true;
      gesture_is_drag_ = false;
      gesture_dist_ = 0.f;
      press_x_ = static_cast<int>(static_cast<short>(LOWORD(lparam)));
      press_y_ = static_cast<int>(static_cast<short>(HIWORD(lparam)));
      last_x_ = press_x_;
      last_y_ = press_y_;
      have_last_pos_ = true;
      SetCapture(hwnd_);
      return 0;
    }
    case WM_LBUTTONUP: {
      const int x = static_cast<int>(static_cast<short>(LOWORD(lparam)));
      const int y = static_cast<int>(static_cast<short>(HIWORD(lparam)));
      if (primary_down_ && !gesture_is_drag_) {
        pending_click_ = true;
        pending_click_x_ = x;
        pending_click_y_ = y;
      }
      primary_down_ = false;
      pointer_event_ = true;
      have_last_pos_ = false;
      gesture_is_drag_ = false;
      gesture_dist_ = 0.f;
      ReleaseCapture();
      return 0;
    }
    case WM_MOUSEMOVE: {
      const int x = static_cast<int>(static_cast<short>(LOWORD(lparam)));
      const int y = static_cast<int>(static_cast<short>(HIWORD(lparam)));
      if (secondary_down_ && have_last_pos_) {
        const float ddx = static_cast<float>(x - last_x_);
        const float ddy = static_cast<float>(y - last_y_);
        secondary_dist_ += std::sqrt(ddx * ddx + ddy * ddy);
        if (!secondary_drag_ && secondary_dist_ >= k_click_slop_px) {
          secondary_drag_ = true;
        }
        if (secondary_drag_) {
          accum_turn_dx_ += ddx;
          accum_turn_dy_ += ddy;
        }
        pointer_event_ = true;
      }
      if (primary_down_ && have_last_pos_) {
        const float ddx = static_cast<float>(x - last_x_);
        const float ddy = static_cast<float>(y - last_y_);
        gesture_dist_ += std::sqrt(ddx * ddx + ddy * ddy);
        if (!gesture_is_drag_ && gesture_dist_ >= k_click_slop_px) {
          gesture_is_drag_ = true;
        }
        // Only feed orbit deltas after the gesture is a drag (not a click).
        if (gesture_is_drag_) {
          accum_dx_ += ddx;
          accum_dy_ += ddy;
        }
        pointer_event_ = true;
      }
      last_x_ = x;
      last_y_ = y;
      have_last_pos_ = true;
      return 0;
    }
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN: {
      // Right or middle drag turns and tilts the camera; a right click
      // without a drag stays a click (move orders).
      secondary_down_ = true;
      secondary_drag_ = false;
      secondary_dist_ = 0.f;
      last_x_ = static_cast<int>(static_cast<short>(LOWORD(lparam)));
      last_y_ = static_cast<int>(static_cast<short>(HIWORD(lparam)));
      have_last_pos_ = true;
      pointer_event_ = true;
      SetCapture(hwnd_);
      return 0;
    }
    case WM_MBUTTONUP: {
      secondary_down_ = false;
      secondary_drag_ = false;
      pointer_event_ = true;
      if (!primary_down_) {
        ReleaseCapture();
      }
      return 0;
    }
    case WM_RBUTTONUP: {
      if (!secondary_drag_) {
        pending_right_click_ = true;
        pending_right_x_ = static_cast<int>(static_cast<short>(LOWORD(lparam)));
        pending_right_y_ = static_cast<int>(static_cast<short>(HIWORD(lparam)));
      }
      secondary_down_ = false;
      secondary_drag_ = false;
      pointer_event_ = true;
      if (!primary_down_) {
        ReleaseCapture();
      }
      return 0;
    }
    case WM_MOUSEWHEEL: {
      const int delta = GET_WHEEL_DELTA_WPARAM(wparam);
      accum_wheel_ += static_cast<float>(delta) / static_cast<float>(WHEEL_DELTA);
      pointer_event_ = true;
      return 0;
    }
    case WM_CHAR: {
      // Only plain printable ASCII, Backspace and Enter reach the search box.
      if (text_input_ && ((wparam >= 0x20 && wparam <= 0x7E) ||
                          wparam == '\b' || wparam == '\r')) {
        if (typed_text_.size() < 256) {
          typed_text_.push_back(static_cast<char>(wparam));
        }
      }
      return 0;
    }
    case WM_KEYUP:
    case WM_KEYDOWN: {
      if (!text_input_) {
        const bool down = msg == WM_KEYDOWN;
        switch (wparam) {
          case VK_LEFT: held_.left = down; break;
          case VK_RIGHT: held_.right = down; break;
          case VK_UP: held_.up = down; break;
          case VK_DOWN: held_.down = down; break;
          case VK_OEM_4: held_.turn_left = down; break;   // [
          case VK_OEM_6: held_.turn_right = down; break;  // ]
          case VK_PRIOR: held_.tilt_up = down; break;
          case VK_NEXT: held_.tilt_down = down; break;
          default: break;
        }
      }
      if (msg == WM_KEYUP) {
        return 0;
      }
      // Ignore auto-repeat so one physical press toggles once.
      if ((lparam & (1 << 30)) != 0) {
        return 0;
      }
      if (wparam == VK_HOME && !text_input_) {
        pending_reset_view_ = true;
        key_event_ = true;
        return 0;
      }
      if (text_input_) {
        // Typing goes to WM_CHAR. Escape still goes back.
        if (wparam == VK_ESCAPE) {
          pending_menu_back_ = true;
          key_event_ = true;
        }
        return 0;
      }
      if (pressed_keys_.size() < 64) {
        if ((wparam >= 'A' && wparam <= 'Z') || (wparam >= '0' && wparam <= '9')) {
          pressed_keys_.push_back(static_cast<char>(wparam));
        } else if (wparam == VK_TAB) {
          pressed_keys_.push_back('\t');
        } else if (wparam == VK_RETURN) {
          pressed_keys_.push_back('\r');
        } else if (wparam == VK_ESCAPE) {
          pressed_keys_.push_back(static_cast<char>(27));
        }
        if (!pressed_keys_.empty()) {
          key_event_ = true;
        }
      }
      if (wparam == 'R' || wparam == 'r' || wparam == '1') {
        pending_toggle_adm1_ = true;
        key_event_ = true;
      } else if (wparam == VK_SPACE) {
        pending_toggle_pause_ = true;
        key_event_ = true;
      } else if (wparam == '2') {
        pending_speed_1_ = true;
        key_event_ = true;
      } else if (wparam == '3') {
        pending_speed_7_ = true;
        key_event_ = true;
      } else if (wparam == '4') {
        pending_speed_30_ = true;
        key_event_ = true;
      } else if (wparam == VK_OEM_PLUS || wparam == VK_ADD || wparam == '=') {
        pending_speed_faster_ = true;
        key_event_ = true;
      } else if (wparam == VK_OEM_MINUS || wparam == VK_SUBTRACT ||
                 wparam == '-') {
        pending_speed_slower_ = true;
        key_event_ = true;
      } else if (wparam == 'H' || wparam == 'h') {
        pending_toggle_legend_ = true;
        key_event_ = true;
      } else if (wparam == 'D' || wparam == 'd') {
        pending_toggle_decisions_ = true;
        key_event_ = true;
      } else if (wparam == 'S' || wparam == 's') {
        pending_save_game_ = true;
        key_event_ = true;
      } else if (wparam == VK_ESCAPE) {
        pending_menu_back_ = true;
        key_event_ = true;
      } else if (wparam == 'X' || wparam == 'x') {
        pending_quit_ = true;
        key_event_ = true;
      } else if (wparam == 'M' || wparam == 'F' || wparam == 'T' || wparam == 'E' ||
                 wparam == 'W' || wparam == 'C' || wparam == 'G' || wparam == 'K' ||
                 wparam == 'N' || wparam == 'L') {
        // Military commands (move, defend, retreat, reinforce, waypoint,
        // raise company, resources, company card, vehicle designer, ships).
        pending_command_ = static_cast<char>(wparam);
        key_event_ = true;
      }
      return 0;
    }
    case WM_CLOSE: {
      should_close_ = true;
      DestroyWindow(hwnd_);
      return 0;
    }
    case WM_KILLFOCUS: {
      held_ = HeldKeys{};
      break;
    }
    case WM_CAPTURECHANGED: {
      if (reinterpret_cast<HWND>(lparam) != hwnd_) {
        secondary_down_ = false;
        secondary_drag_ = false;
        primary_down_ = false;
        have_last_pos_ = false;
        gesture_is_drag_ = false;
        gesture_dist_ = 0.f;
      }
      return 0;
    }
    case WM_DESTROY:
      should_close_ = true;
      hwnd_ = nullptr;
      PostQuitMessage(0);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd_, msg, wparam, lparam);
}

}  // namespace gsg::platform
