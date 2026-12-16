#include "gsg/platform/window.hpp"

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
  wc.hbrBackground = nullptr;  // DX12 draws the client area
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
    case WM_DESTROY:
      should_close_ = true;
      hwnd_ = nullptr;  // DestroyWindow already owns teardown
      PostQuitMessage(0);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd_, msg, wparam, lparam);
}

}  // namespace gsg::platform
