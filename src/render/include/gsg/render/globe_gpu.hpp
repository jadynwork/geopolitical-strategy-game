#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <Windows.h>
#include <d3d12.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace gsg::render {

/// Per-frame constants for the GPU globe (column-major matrices, 256-byte CB).
struct GlobeGpuConstants {
  float view_proj[16]{};
  float eye[3]{};
  float radius_sq = 1.f;
  float light_dir[3]{-0.64f, 0.05f, 0.77f};  ///< Toward the sun (world)
  float ambient = 0.50f;
  float albedo[3]{46.f / 255.f, 92.f / 255.f, 140.f / 255.f};
  float limb_strength = 0.45f;
  float line_color[4]{230.f / 255.f, 235.f / 255.f, 245.f / 255.f, 1.f};
  float center[3]{};
  float front_eps = 1e-4f;
  /// World-space sun position (used by the space-backdrop body shader).
  float sun_pos[3]{-9.2f, 3.8f, 3.2f};
};

struct GlobeGpuVertex {
  float x = 0.f;
  float y = 0.f;
  float z = 0.f;
  float nx = 0.f;
  float ny = 0.f;
  float nz = 0.f;
};

/// Position + normal + RGB for world-space space backdrop meshes.
struct GlobeGpuColorVertex {
  float x = 0.f;
  float y = 0.f;
  float z = 0.f;
  float nx = 0.f;
  float ny = 0.f;
  float nz = 0.f;
  float r = 1.f;
  float g = 1.f;
  float b = 1.f;
};

/// DirectX 12 shaded sphere + line-list borders + world-space solar backdrop.
/// Border line vertices store the other segment endpoint in NORMAL; PSLine
/// rejects far-side source segments and back-hemisphere chord samples using
/// the same planar front metric as the CPU path (continuous at the horizon).
/// Selection fill and outline are triangle meshes on a thin shell just
/// outside the unit sphere and are drawn with PSHighlight, because PSLine's
/// radius cap discards that shell.
class GlobeGpu {
public:
  template <typename T>
  using ComPtr = Microsoft::WRL::ComPtr<T>;

  GlobeGpu() = default;
  ~GlobeGpu();

  GlobeGpu(const GlobeGpu&) = delete;
  GlobeGpu& operator=(const GlobeGpu&) = delete;

  /// Build pipelines/shaders. Returns false on failure (caller keeps CPU path).
  [[nodiscard]] bool try_init(ID3D12Device* device);

  [[nodiscard]] bool ready() const noexcept { return ready_; }

  void resize(ID3D12Device* device, int width, int height);

  void set_sphere(ID3D12Device* device, ID3D12GraphicsCommandList* upload_list,
                  ID3D12CommandQueue* queue,
                  std::span<const GlobeGpuVertex> vertices,
                  std::span<const std::uint32_t> indices);

  /// Full-detail ADM0 (or ADM1) as a line list (2 indices per segment).
  void set_border_lines(ID3D12Device* device,
                        ID3D12GraphicsCommandList* upload_list,
                        ID3D12CommandQueue* queue,
                        std::span<const GlobeGpuVertex> positions,
                        std::span<const std::uint32_t> indices);

  void set_adm1_lines(ID3D12Device* device,
                      ID3D12GraphicsCommandList* upload_list,
                      ID3D12CommandQueue* queue,
                      std::span<const GlobeGpuVertex> positions,
                      std::span<const std::uint32_t> indices);

  /// Selected-country outline ribbon (triangle list, not a PSLine line list).
  void set_country_hl_lines(ID3D12Device* device,
                            ID3D12GraphicsCommandList* upload_list,
                            ID3D12CommandQueue* queue,
                            std::span<const GlobeGpuVertex> positions,
                            std::span<const std::uint32_t> indices);

  /// Selected-region outline ribbon (triangle list).
  void set_region_hl_lines(ID3D12Device* device,
                           ID3D12GraphicsCommandList* upload_list,
                           ID3D12CommandQueue* queue,
                           std::span<const GlobeGpuVertex> positions,
                           std::span<const std::uint32_t> indices);

  /// Warm tint filling the selected country (triangle list on the shell).
  void set_country_fill(ID3D12Device* device,
                        ID3D12GraphicsCommandList* upload_list,
                        ID3D12CommandQueue* queue,
                        std::span<const GlobeGpuVertex> positions,
                        std::span<const std::uint32_t> indices);

  /// Tint filling the selected first-level region.
  void set_region_fill(ID3D12Device* device,
                       ID3D12GraphicsCommandList* upload_list,
                       ID3D12CommandQueue* queue,
                       std::span<const GlobeGpuVertex> positions,
                       std::span<const std::uint32_t> indices);

  /// Outline and fill for the player's own country. Drawn with its own tint,
  /// so it stays visible while a different country is selected.
  void set_player_hl_lines(ID3D12Device* device,
                           ID3D12GraphicsCommandList* upload_list,
                           ID3D12CommandQueue* queue,
                           std::span<const GlobeGpuVertex> positions,
                           std::span<const std::uint32_t> indices);
  void set_player_fill(ID3D12Device* device,
                       ID3D12GraphicsCommandList* upload_list,
                       ID3D12CommandQueue* queue,
                       std::span<const GlobeGpuVertex> positions,
                       std::span<const std::uint32_t> indices);
  void clear_player_hl();
  void clear_player_fill();

  void clear_country_hl();
  void clear_region_hl();
  void clear_country_fill();
  void clear_region_fill();

  /// World-space solar backdrop (stars / bodies / rings). Upload when the
  /// simulation date changes; camera motion only updates constants.
  void set_space_stars(ID3D12Device* device,
                       ID3D12GraphicsCommandList* upload_list,
                       ID3D12CommandQueue* queue,
                       std::span<const GlobeGpuColorVertex> points);
  void set_space_orbits(ID3D12Device* device,
                        ID3D12GraphicsCommandList* upload_list,
                        ID3D12CommandQueue* queue,
                        std::span<const GlobeGpuColorVertex> vertices,
                        std::span<const std::uint32_t> indices);
  void set_space_sun(ID3D12Device* device,
                     ID3D12GraphicsCommandList* upload_list,
                     ID3D12CommandQueue* queue,
                     std::span<const GlobeGpuColorVertex> vertices,
                     std::span<const std::uint32_t> indices);
  void set_space_sun_glow(ID3D12Device* device,
                          ID3D12GraphicsCommandList* upload_list,
                          ID3D12CommandQueue* queue,
                          std::span<const GlobeGpuColorVertex> vertices,
                          std::span<const std::uint32_t> indices);
  void set_space_bodies(ID3D12Device* device,
                        ID3D12GraphicsCommandList* upload_list,
                        ID3D12CommandQueue* queue,
                        std::span<const GlobeGpuColorVertex> vertices,
                        std::span<const std::uint32_t> indices);
  void set_space_rings(ID3D12Device* device,
                       ID3D12GraphicsCommandList* upload_list,
                       ID3D12CommandQueue* queue,
                       std::span<const GlobeGpuColorVertex> vertices,
                       std::span<const std::uint32_t> indices);
  void clear_space_orbits();

  /// Drop the UPLOAD-heap staging buffers. Call only after the GPU has
  /// finished the copies (Renderer::end_upload_list waits before calling).
  void release_staging();

  /// Record draws into an open command list. RTV must already be bound;
  /// this binds the DSV and sets viewports. When `clear_color` is false,
  /// the existing render-target contents (e.g. a space backdrop) are kept.
  /// World-space backdrop meshes are drawn first (depth tested), then Earth.
  void record(ID3D12GraphicsCommandList* cmd, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
              int width, int height, const GlobeGpuConstants& constants,
              bool draw_adm1, bool clear_color = true);

  [[nodiscard]] ID3D12Resource* depth_resource() const noexcept {
    return depth_.Get();
  }

private:
  struct GpuMesh {
    ComPtr<ID3D12Resource> vb;
    ComPtr<ID3D12Resource> ib;
    ComPtr<ID3D12Resource> upload;
    UINT vb_bytes = 0;
    UINT ib_bytes = 0;
    UINT index_count = 0;
    UINT vertex_count = 0;
    UINT stride = sizeof(GlobeGpuVertex);
    D3D12_VERTEX_BUFFER_VIEW vbv{};
    D3D12_INDEX_BUFFER_VIEW ibv{};
  };

  bool create_root_signature(ID3D12Device* device);
  bool create_psos(ID3D12Device* device);
  bool create_depth(ID3D12Device* device, int width, int height);
  bool upload_mesh(ID3D12Device* device, ID3D12GraphicsCommandList* list,
                   ID3D12CommandQueue* queue, GpuMesh& mesh,
                   const void* vb_data, UINT vb_bytes, const void* ib_data,
                   UINT ib_bytes, UINT index_count, UINT stride);
  bool upload_points(ID3D12Device* device, ID3D12GraphicsCommandList* list,
                     ID3D12CommandQueue* queue, GpuMesh& mesh,
                     const void* vb_data, UINT vb_bytes, UINT vertex_count,
                     UINT stride);

  bool ready_ = false;
  int depth_w_ = 0;
  int depth_h_ = 0;

  ComPtr<ID3D12RootSignature> root_;
  ComPtr<ID3D12PipelineState> pso_sphere_;
  ComPtr<ID3D12PipelineState> pso_lines_;
  ComPtr<ID3D12PipelineState> pso_highlight_;
  ComPtr<ID3D12PipelineState> pso_space_body_;
  ComPtr<ID3D12PipelineState> pso_space_emissive_;
  ComPtr<ID3D12PipelineState> pso_space_glow_;
  ComPtr<ID3D12PipelineState> pso_space_line_;
  ComPtr<ID3D12PipelineState> pso_space_ring_;
  ComPtr<ID3D12PipelineState> pso_space_point_;
  ComPtr<ID3D12DescriptorHeap> dsv_heap_;
  ComPtr<ID3D12Resource> depth_;
  ComPtr<ID3D12Resource> cb_upload_;
  void* cb_mapped_ = nullptr;

  GpuMesh sphere_;
  GpuMesh borders_;
  GpuMesh adm1_;
  GpuMesh country_hl_;
  GpuMesh region_hl_;
  GpuMesh country_fill_;
  GpuMesh region_fill_;
  GpuMesh player_hl_;
  GpuMesh player_fill_;
  GpuMesh space_stars_;
  GpuMesh space_orbits_;
  GpuMesh space_sun_;
  GpuMesh space_sun_glow_;
  GpuMesh space_bodies_;
  GpuMesh space_rings_;
};

}  // namespace gsg::render
