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

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace gsg::render {

/// Puts ground on the graphics card without holding up the window: the patch
/// around the camera, and close-up pictures.
///
/// Each is about 50 MB. Finding room for it, copying it and waiting until it
/// has arrived takes longer than a frame should, so this has a queue of its own
/// and is meant for a thread of its own. The window only swaps the finished
/// ground in (Renderer::show_globe_land_patch, show_globe_theater).
///
/// A load returns once the graphics card has it all, or nothing if there is no
/// room. For one thread at a time.
class GroundLoader {
public:
  explicit GroundLoader(ID3D12Device* device);

  /// `picture` is RGBA8, `size` x `size`, and the lines are ribbons as in
  /// GlobeGpu::set_sector_lines.
  [[nodiscard]] GlobeGpuLandPatch load_land_patch(std::span<const std::uint8_t> picture, int size,
                                                  std::span<const GlobeGpuColorVertex> vertices,
                                                  std::span<const std::uint32_t> indices);
  /// The first `buildings` props are buildings, the rest trees.
  [[nodiscard]] GlobeGpuTheater load_theater(const GlobeGpuPicture& color,
                                             const GlobeGpuPicture& height,
                                             std::span<const GlobeGpuPropInstance> props,
                                             std::uint32_t buildings);

private:
  template <typename T>
  using ComPtr = Microsoft::WRL::ComPtr<T>;

  /// The pictures, then the buffers, each in the common state; none if any of
  /// them fails. An empty buffer gives a null one.
  [[nodiscard]] std::vector<ComPtr<ID3D12Resource>> load(
      std::span<const GlobeGpuPicture> pictures,
      std::span<const std::span<const std::byte>> buffers);

  ComPtr<ID3D12Device> device_;
  ComPtr<ID3D12CommandQueue> queue_;
  ComPtr<ID3D12CommandAllocator> allocator_;
  ComPtr<ID3D12GraphicsCommandList> list_;
  ComPtr<ID3D12Fence> fence_;
  UINT64 loads_ = 0;
  bool ready_ = false;
};

}  // namespace gsg::render
