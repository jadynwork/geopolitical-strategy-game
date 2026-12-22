#pragma once

// DX12 battle view (fix log item 23).
//
// Draws the battle scene recorded by gsg::tactical::BattleScreen in GPU mode:
// the static ground and props, moving units and ground overlays, lit like the
// CPU renderer (same materials, sun, sky, bounce, ambient occlusion and tone
// curve, ported to HLSL) but with a real sun shadow map that every prop and
// every unit casts into. The CPU HUD is composited on top (premultiplied).
//
// The CPU renderer stays as the fallback: if try_init() fails, or anything
// later throws, the host keeps presenting BattleScreen's CPU image.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "gsg/tactical/gpu_frame.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>

namespace gsg::render {

class BattleGpu {
public:
  /// Frames in flight: per-frame upload buffers are indexed by `slot`.
  static constexpr int k_slots = 2;

  BattleGpu() = default;
  ~BattleGpu();
  BattleGpu(const BattleGpu&) = delete;
  BattleGpu& operator=(const BattleGpu&) = delete;

  /// Compile shaders and build pipelines. False on failure (see last_error).
  [[nodiscard]] bool try_init(ID3D12Device* device);
  [[nodiscard]] bool ready() const noexcept { return ready_; }
  [[nodiscard]] const std::string& last_error() const noexcept { return last_error_; }

  /// Version of the static scene on the GPU (0: none yet).
  [[nodiscard]] std::uint64_t scene_version() const noexcept { return scene_version_; }

  /// Record copies of the static scene into `list`. The caller executes the
  /// list and waits before calling release_staging(). The GPU must be idle
  /// (old buffers are released here).
  bool set_scene(ID3D12Device* device, ID3D12GraphicsCommandList* list,
                 const gsg::tactical::GpuStaticScene& scene);
  void release_staging();

  /// Record a whole frame into `list`: sun shadow map, lit scene into an HDR
  /// target, then tone mapping and unit outlines into `target` (which must be
  /// an R8G8B8A8_UNORM render target in the RENDER_TARGET state, `width` x
  /// `height`), then the HUD (`ui_rgba`, premultiplied RGBA8 of the same
  /// size; nullptr skips it).
  void record(ID3D12Device* device, ID3D12GraphicsCommandList* list,
              D3D12_CPU_DESCRIPTOR_HANDLE target, int width, int height,
              const gsg::tactical::GpuFrame& frame, const std::uint8_t* ui_rgba,
              int slot);

private:
  template <typename T>
  using ComPtr = Microsoft::WRL::ComPtr<T>;

  bool create_root_signature(ID3D12Device* device);
  bool create_psos(ID3D12Device* device);
  bool ensure_shadow_map(ID3D12Device* device);
  void ensure_size(ID3D12Device* device, int width, int height);
  void ensure_dynamic(ID3D12Device* device, int slot, std::size_t vertex_bytes);
  void write_srv(ID3D12Device* device, int index, ID3D12Resource* resource,
                 DXGI_FORMAT format);

  bool ready_ = false;
  std::string last_error_;

  ComPtr<ID3D12RootSignature> root_;
  ComPtr<ID3D12PipelineState> pso_shadow_;
  ComPtr<ID3D12PipelineState> pso_lit_;
  ComPtr<ID3D12PipelineState> pso_overlay_;
  ComPtr<ID3D12PipelineState> pso_additive_;
  ComPtr<ID3D12PipelineState> pso_resolve_;
  ComPtr<ID3D12PipelineState> pso_ui_;

  // t0 shadow map, t1 ambient occlusion, t2 HDR scene, t3 HUD.
  ComPtr<ID3D12DescriptorHeap> srv_heap_;
  UINT srv_stride_ = 0;
  ComPtr<ID3D12DescriptorHeap> rtv_heap_;
  ComPtr<ID3D12DescriptorHeap> dsv_heap_;  // 0: scene depth, 1: shadow map
  UINT dsv_stride_ = 0;

  // Static scene.
  std::uint64_t scene_version_ = 0;
  ComPtr<ID3D12Resource> static_vb_;
  ComPtr<ID3D12Resource> static_staging_;
  UINT static_count_ = 0;
  UINT caster_first_ = 0;
  ComPtr<ID3D12Resource> ao_tex_;
  ComPtr<ID3D12Resource> ao_staging_;
  gsg::tactical::GpuStaticScene info_;  // bounds, light, AO mapping (no vertices)

  // Sun shadow map.
  static constexpr int k_shadow_res = 4096;
  ComPtr<ID3D12Resource> shadow_tex_;

  // Size-dependent targets.
  int width_ = 0;
  int height_ = 0;
  ComPtr<ID3D12Resource> hdr_;
  ComPtr<ID3D12Resource> depth_;
  ComPtr<ID3D12Resource> ui_tex_;

  // Per-frame upload buffers.
  struct Slot {
    ComPtr<ID3D12Resource> cb;
    void* cb_mapped = nullptr;
    ComPtr<ID3D12Resource> vb;
    void* vb_mapped = nullptr;
    std::size_t vb_capacity = 0;
    ComPtr<ID3D12Resource> ui_upload;
    void* ui_mapped = nullptr;
  };
  Slot slots_[k_slots];
};

}  // namespace gsg::render
