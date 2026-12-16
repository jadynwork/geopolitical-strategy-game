#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <cstdint>
#include <vector>

namespace gsg::render {

struct ClearColor {
  float r = 0.09f;
  float g = 0.10f;
  float b = 0.11f;
  float a = 1.0f;
};

/// DirectX 12 device + flip-model swap chain.
/// Can clear to a flat color or present a CPU RGBA8 framebuffer as a
/// fullscreen copy (no globe shaders — CPU content is uploaded as-is).
class Renderer {
public:
  Renderer(HWND hwnd, int width, int height);
  ~Renderer();

  Renderer(const Renderer&) = delete;
  Renderer& operator=(const Renderer&) = delete;
  Renderer(Renderer&&) = delete;
  Renderer& operator=(Renderer&&) = delete;

  [[nodiscard]] int width() const noexcept { return width_; }
  [[nodiscard]] int height() const noexcept { return height_; }

  void resize(int width, int height);

  /// Clear the back buffer to `color` and present.
  void render_frame(const ClearColor& color);

  /// Upload row-major RGBA8 (`width * height * 4` bytes) and present fullscreen.
  /// Size must match the current swap-chain client size.
  void present_rgba(const std::uint8_t* rgba, int width, int height,
                    std::size_t row_pitch_bytes = 0);

private:
  template <typename T>
  using ComPtr = Microsoft::WRL::ComPtr<T>;

  void create_device();
  void create_command_objects();
  void create_swap_chain(HWND hwnd, int width, int height);
  void create_rtv_heap();
  void create_frame_resources();
  void release_frame_resources();
  void ensure_upload_resources(int width, int height);
  void wait_for_gpu();
  void move_to_next_frame();

  static constexpr UINT k_frame_count = 2;

  ComPtr<ID3D12Device> device_;
  ComPtr<ID3D12CommandQueue> command_queue_;
  ComPtr<IDXGISwapChain3> swap_chain_;
  ComPtr<ID3D12DescriptorHeap> rtv_heap_;
  ComPtr<ID3D12Resource> render_targets_[k_frame_count];
  ComPtr<ID3D12CommandAllocator> command_allocators_[k_frame_count];
  ComPtr<ID3D12GraphicsCommandList> command_list_;
  ComPtr<ID3D12Fence> fence_;

  ComPtr<ID3D12Resource> upload_buffer_;
  ComPtr<ID3D12Resource> staging_texture_;
  UINT64 upload_buffer_size_ = 0;
  int staging_width_ = 0;
  int staging_height_ = 0;

  UINT rtv_descriptor_size_ = 0;
  UINT frame_index_ = 0;
  UINT64 fence_values_[k_frame_count]{};
  UINT64 fence_value_ = 0;
  HANDLE fence_event_ = nullptr;

  int width_ = 0;
  int height_ = 0;
  HWND hwnd_ = nullptr;
};

}  // namespace gsg::render
