#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "gsg/render/globe_gpu.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <wrl/client.h>

#include <cstdint>
#include <span>

namespace gsg::render {

/// Puts the ground around the camera on the graphics card without holding up
/// the window.
///
/// A patch is up to 45 MB. Finding room for it, copying it and waiting until it
/// has arrived takes longer than a frame should, so this has a queue of its own
/// and is meant for a thread of its own. The window only swaps the finished
/// patch in (Renderer::show_globe_land_patch).
class LandPatchLoader {
public:
  explicit LandPatchLoader(ID3D12Device* device);

  /// `picture` is RGBA8, `size` x `size`, and the lines are ribbons as in
  /// GlobeGpu::set_sector_lines. Returns once the graphics card has it all, or
  /// an empty patch if it has no room. For one thread at a time.
  [[nodiscard]] GlobeGpuLandPatch load(std::span<const std::uint8_t> picture, int size,
                                       std::span<const GlobeGpuColorVertex> vertices,
                                       std::span<const std::uint32_t> indices);

private:
  template <typename T>
  using ComPtr = Microsoft::WRL::ComPtr<T>;

  ComPtr<ID3D12Device> device_;
  ComPtr<ID3D12CommandQueue> queue_;
  ComPtr<ID3D12CommandAllocator> allocator_;
  ComPtr<ID3D12GraphicsCommandList> list_;
  ComPtr<ID3D12Fence> fence_;
  UINT64 loads_ = 0;
  bool ready_ = false;
};

}  // namespace gsg::render
