#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "gsg/render/battle_gpu.hpp"
#include "gsg/render/globe_gpu.hpp"
#include "gsg/render/land_patch_loader.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace gsg::render {

struct ClearColor {
  float r = 0.09f;
  float g = 0.10f;
  float b = 0.11f;
  float a = 1.0f;
};

/// DirectX 12 device + flip-model swap chain.
/// CPU path: present_rgba uploads a framebuffer.
/// GPU path: present_globe draws a shaded sphere + border lines, then blends a
/// CPU UI overlay (transparent where a==0).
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

  /// Try to build the GPU globe pipeline (shaders/PSOs). Safe to call once.
  /// Returns false on failure — keep using present_rgba.
  [[nodiscard]] bool try_init_globe_gpu();

  [[nodiscard]] bool globe_gpu_ready() const noexcept;

  /// Upload sphere mesh / border line lists (full detail). Heavy; call at load
  /// or when selection geometry changes — not every drag frame.
  void upload_globe_sphere(std::span<const GlobeGpuVertex> vertices,
                           std::span<const std::uint32_t> indices);
  void upload_globe_borders(std::span<const GlobeGpuVertex> vertices,
                            std::span<const std::uint32_t> indices);
  void upload_globe_adm1(std::span<const GlobeGpuVertex> vertices,
                         std::span<const std::uint32_t> indices);
  /// Selected-country outline ribbon (triangle list on the highlight shell).
  void upload_globe_country_hl(std::span<const GlobeGpuColorVertex> vertices,
                               std::span<const std::uint32_t> indices);
  /// Selected-region outline ribbon (triangle list on the highlight shell).
  void upload_globe_region_hl(std::span<const GlobeGpuColorVertex> vertices,
                              std::span<const std::uint32_t> indices);
  /// Warm fill triangles for the selected country.
  void upload_globe_country_fill(std::span<const GlobeGpuVertex> vertices,
                                 std::span<const std::uint32_t> indices);
  /// Fill triangles for the selected first-level region.
  void upload_globe_region_fill(std::span<const GlobeGpuVertex> vertices,
                                std::span<const std::uint32_t> indices);
  void clear_globe_country_hl();
  void clear_globe_region_hl();
  void clear_globe_country_fill();
  void clear_globe_region_fill();
  /// The player's own country: outline and fill, in their own tint.
  void upload_globe_player_hl(std::span<const GlobeGpuColorVertex> vertices,
                              std::span<const std::uint32_t> indices);
  void upload_globe_player_fill(std::span<const GlobeGpuVertex> vertices,
                                std::span<const std::uint32_t> indices);
  void clear_globe_player_hl();
  void clear_globe_player_fill();

  /// Terrain textures (world colour/elevation, active theater), the close-zoom
  /// patch grid and sector borders. See GlobeGpu.
  bool upload_globe_texture(GlobeTextureSlot slot, DXGI_FORMAT format,
                            int width, int height,
                            std::span<const GlobeGpuTextureMip> mips);
  void upload_globe_patch_grid(int cells);
  void upload_globe_sector_lines(std::span<const GlobeGpuColorVertex> vertices,
                                 std::span<const std::uint32_t> indices);
  void clear_globe_sector_lines();
  void upload_globe_admin_lines(std::span<const GlobeGpuColorVertex> vertices,
                                std::span<const std::uint32_t> indices);
  void clear_globe_admin_lines();
  /// Buildings and trees of the active theater (see GlobeGpu::set_props).
  void upload_globe_props(std::span<const GlobeGpuPropInstance> props,
                          std::uint32_t building_count);
  void clear_globe_props();

  /// Loads the ground around the camera from another thread; the window then
  /// swaps it in with show_globe_land_patch.
  [[nodiscard]] LandPatchLoader make_land_patch_loader() const {
    return LandPatchLoader(device_.Get());
  }
  void show_globe_land_patch(GlobeGpuLandPatch patch);

  /// Upload a full-frame space backdrop (legacy screen-space underlay).
  /// Prefer upload_space_backdrop_* world meshes so the camera can orbit.
  void upload_globe_background(const std::uint8_t* rgba, int width, int height);

  /// World-space solar backdrop meshes (stars / bodies / rings).
  /// Rebuild when the simulation date changes; camera motion is transform-only.
  void upload_space_stars(std::span<const GlobeGpuColorVertex> points);
  void upload_space_orbits(std::span<const GlobeGpuColorVertex> vertices,
                           std::span<const std::uint32_t> indices);
  void clear_space_orbits();
  void upload_space_sun(std::span<const GlobeGpuColorVertex> vertices,
                        std::span<const std::uint32_t> indices);
  void upload_space_sun_glow(std::span<const GlobeGpuColorVertex> vertices,
                             std::span<const std::uint32_t> indices);
  void upload_space_bodies(std::span<const GlobeGpuColorVertex> vertices,
                           std::span<const std::uint32_t> indices);
  void upload_space_rings(std::span<const GlobeGpuColorVertex> vertices,
                          std::span<const std::uint32_t> indices);

  /// Clear deep space, draw world-space backdrop + GPU globe + borders, then
  /// alpha-blend UI overlay (`ui_rgba` nullptr skips overlay).
  void present_globe(const GlobeGpuConstants& constants, bool draw_adm1,
                     const std::uint8_t* ui_rgba, int ui_width, int ui_height);

  /// Try to build the DX12 battle pipeline (fix log item 23). Safe to call
  /// more than once. False: keep presenting the CPU battle image.
  [[nodiscard]] bool try_init_battle_gpu();
  [[nodiscard]] const std::string& battle_gpu_error() const noexcept {
    return battle_gpu_.last_error();
  }

  /// Draw a battle frame recorded by BattleScreen in GPU mode, uploading the
  /// static scene first when its version changed, then composite the HUD
  /// (`ui_rgba`: premultiplied RGBA8 at the swap-chain size) and present.
  /// Throws on device errors; the caller falls back to the CPU path.
  void present_battle(const gsg::tactical::GpuStaticScene& scene,
                      const gsg::tactical::GpuFrame& frame, const std::uint8_t* ui_rgba,
                      int ui_width, int ui_height);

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
  void ensure_ui_overlay_pipeline();
  void wait_for_gpu();
  void move_to_next_frame();
  void begin_upload_list();
  void end_upload_list();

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

  // Opaque space backdrop under the GPU globe (starfield / orbits).
  ComPtr<ID3D12Resource> bg_texture_;
  ComPtr<ID3D12Resource> bg_upload_;
  int bg_tex_w_ = 0;
  int bg_tex_h_ = 0;
  bool bg_ready_ = false;

  // UI overlay (alpha blend over GPU globe).
  ComPtr<ID3D12RootSignature> ui_root_;
  ComPtr<ID3D12PipelineState> ui_pso_;
  ComPtr<ID3D12DescriptorHeap> ui_srv_heap_;
  ComPtr<ID3D12Resource> ui_texture_;
  ComPtr<ID3D12Resource> ui_upload_;
  int ui_tex_w_ = 0;
  int ui_tex_h_ = 0;
  bool ui_pipeline_ready_ = false;

  GlobeGpu globe_gpu_;
  bool globe_gpu_init_attempted_ = false;
  BattleGpu battle_gpu_;
  bool battle_gpu_init_attempted_ = false;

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
