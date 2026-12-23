#include "gsg/render/ground_loader.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace gsg::render {
namespace {

using Microsoft::WRL::ComPtr;

[[nodiscard]] D3D12_RESOURCE_DESC picture_of(const GlobeGpuPicture& picture) {
  D3D12_RESOURCE_DESC desc{};
  desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  desc.Width = static_cast<UINT64>(picture.width);
  desc.Height = static_cast<UINT>(picture.height);
  desc.DepthOrArraySize = 1;
  desc.MipLevels = static_cast<UINT16>(picture.mips.size());
  desc.Format = picture.format;
  desc.SampleDesc.Count = 1;
  return desc;
}

[[nodiscard]] D3D12_RESOURCE_DESC buffer_of(UINT64 bytes) {
  D3D12_RESOURCE_DESC desc{};
  desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  desc.Width = bytes;
  desc.Height = 1;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  return desc;
}

[[nodiscard]] ComPtr<ID3D12Resource> make(ID3D12Device* device, D3D12_HEAP_TYPE where,
                                          const D3D12_RESOURCE_DESC& desc,
                                          D3D12_RESOURCE_STATES state) {
  D3D12_HEAP_PROPERTIES heap{};
  heap.Type = where;
  ComPtr<ID3D12Resource> made;
  if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr,
                                             IID_PPV_ARGS(&made)))) {
    return nullptr;
  }
  return made;
}

/// One level of a picture on its way.
struct Level {
  GlobeGpuTextureMip from;
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
  UINT rows = 0;
  UINT64 row_bytes = 0;
  ID3D12Resource* to = nullptr;
  UINT index = 0;
};

}  // namespace

GroundLoader::GroundLoader(ID3D12Device* device) : device_(device) {
  D3D12_COMMAND_QUEUE_DESC queue{};
  queue.Type = D3D12_COMMAND_LIST_TYPE_COPY;
  ready_ = device_ && SUCCEEDED(device_->CreateCommandQueue(&queue, IID_PPV_ARGS(&queue_))) &&
           SUCCEEDED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COPY,
                                                     IID_PPV_ARGS(&allocator_))) &&
           SUCCEEDED(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_COPY, allocator_.Get(),
                                                nullptr, IID_PPV_ARGS(&list_))) &&
           SUCCEEDED(list_->Close()) &&
           SUCCEEDED(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)));
}

GlobeGpuLandPatch GroundLoader::load_land_patch(std::span<const std::uint8_t> picture, int size,
                                                std::span<const GlobeGpuColorVertex> vertices,
                                                std::span<const std::uint32_t> indices) {
  const auto rows = static_cast<std::size_t>(std::max(0, size));
  const std::size_t pitch = rows * 4;
  if (rows == 0 || picture.size() < rows * pitch) {
    return {};
  }
  const std::array mips{GlobeGpuTextureMip{picture.data(), pitch, size}};
  const std::array pictures{GlobeGpuPicture{DXGI_FORMAT_R8G8B8A8_UNORM, size, size, mips}};
  const std::array buffers{std::as_bytes(vertices), std::as_bytes(indices)};
  const auto loaded = load(pictures, buffers);
  if (loaded.empty()) {
    return {};
  }
  GlobeGpuLandPatch patch;
  patch.picture = loaded[0];
  if (loaded[1] && loaded[2]) {
    patch.vertices = loaded[1];
    patch.indices = loaded[2];
    patch.vertex_view = {patch.vertices->GetGPUVirtualAddress(),
                         static_cast<UINT>(vertices.size_bytes()),
                         static_cast<UINT>(sizeof(GlobeGpuColorVertex))};
    patch.index_view = {patch.indices->GetGPUVirtualAddress(),
                        static_cast<UINT>(indices.size_bytes()), DXGI_FORMAT_R32_UINT};
    patch.index_count = static_cast<UINT>(indices.size());
  }
  return patch;
}

GlobeGpuTheater GroundLoader::load_theater(const GlobeGpuPicture& color,
                                           const GlobeGpuPicture& height,
                                           std::span<const GlobeGpuPropInstance> props,
                                           std::uint32_t buildings) {
  const std::array pictures{color, height};
  const std::array buffers{std::as_bytes(props)};
  const auto loaded = load(pictures, buffers);
  if (loaded.empty()) {
    return {};
  }
  GlobeGpuTheater theater;
  theater.color = loaded[0];
  theater.height = loaded[1];
  if (loaded[2]) {
    const auto count = static_cast<UINT>(props.size());
    theater.props = loaded[2];
    theater.props_view = {theater.props->GetGPUVirtualAddress(),
                          static_cast<UINT>(props.size_bytes()),
                          static_cast<UINT>(sizeof(GlobeGpuPropInstance))};
    theater.buildings = std::min<UINT>(buildings, count);
    theater.trees = count - theater.buildings;
  }
  return theater;
}

std::vector<ComPtr<ID3D12Resource>> GroundLoader::load(
    std::span<const GlobeGpuPicture> pictures,
    std::span<const std::span<const std::byte>> buffers) {
  if (!ready_) {
    return {};
  }
  // Left in the common state: the copy queue and then the drawing take what
  // they need from there without a barrier.
  std::vector<ComPtr<ID3D12Resource>> loaded;
  std::vector<Level> levels;
  UINT64 staged = 0;  // bytes of the staging buffer in use
  for (const GlobeGpuPicture& picture : pictures) {
    if (picture.width <= 0 || picture.height <= 0 || picture.mips.empty()) {
      return {};
    }
    const auto desc = picture_of(picture);
    loaded.push_back(
        make(device_.Get(), D3D12_HEAP_TYPE_DEFAULT, desc, D3D12_RESOURCE_STATE_COMMON));
    if (!loaded.back()) {
      return {};
    }
    constexpr UINT64 k_align = D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT;
    staged = (staged + k_align - 1) / k_align * k_align;
    for (UINT i = 0; i < static_cast<UINT>(picture.mips.size()); ++i) {
      Level level{.from = picture.mips[i], .to = loaded.back().Get(), .index = i};
      UINT64 bytes = 0;
      device_->GetCopyableFootprints(&desc, i, 1, staged, &level.layout, &level.rows,
                                     &level.row_bytes, &bytes);
      staged = (staged + bytes + k_align - 1) / k_align * k_align;
      levels.push_back(level);
    }
  }
  std::vector<UINT64> places;  // of the buffers
  for (const auto& buffer : buffers) {
    places.push_back(staged);
    staged += buffer.size();
    loaded.push_back(buffer.empty() ? nullptr
                                    : make(device_.Get(), D3D12_HEAP_TYPE_DEFAULT,
                                           buffer_of(buffer.size()), D3D12_RESOURCE_STATE_COMMON));
    if (!buffer.empty() && !loaded.back()) {
      return {};
    }
  }
  const auto staging = make(device_.Get(), D3D12_HEAP_TYPE_UPLOAD, buffer_of(staged),
                            D3D12_RESOURCE_STATE_GENERIC_READ);
  void* mapped = nullptr;
  if (!staging || FAILED(staging->Map(0, nullptr, &mapped)) ||
      FAILED(allocator_->Reset()) || FAILED(list_->Reset(allocator_.Get(), nullptr))) {
    return {};
  }
  auto* const bytes = static_cast<std::uint8_t*>(mapped);
  for (const Level& level : levels) {
    const auto row_bytes =
        std::min(level.from.row_pitch, static_cast<std::size_t>(level.row_bytes));
    const auto rows = std::min(static_cast<std::size_t>(level.rows),
                               static_cast<std::size_t>(level.from.rows));
    for (std::size_t y = 0; y < rows; ++y) {
      std::memcpy(bytes + level.layout.Offset + y * level.layout.Footprint.RowPitch,
                  static_cast<const std::uint8_t*>(level.from.data) + y * level.from.row_pitch,
                  row_bytes);
    }
    D3D12_TEXTURE_COPY_LOCATION to{};
    to.pResource = level.to;
    to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    to.SubresourceIndex = level.index;
    D3D12_TEXTURE_COPY_LOCATION from{};
    from.pResource = staging.Get();
    from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    from.PlacedFootprint = level.layout;
    list_->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
  }
  for (std::size_t i = 0; i < buffers.size(); ++i) {
    if (!buffers[i].empty()) {
      std::memcpy(bytes + places[i], buffers[i].data(), buffers[i].size());
      list_->CopyBufferRegion(loaded[pictures.size() + i].Get(), 0, staging.Get(), places[i],
                              buffers[i].size());
    }
  }
  staging->Unmap(0, nullptr);
  if (FAILED(list_->Close())) {
    return {};
  }
  ID3D12CommandList* lists[] = {list_.Get()};
  queue_->ExecuteCommandLists(1, lists);
  // Without an event this waits right here.
  if (FAILED(queue_->Signal(fence_.Get(), ++loads_)) ||
      FAILED(fence_->SetEventOnCompletion(loads_, nullptr))) {
    return {};
  }
  return loaded;
}

}  // namespace gsg::render
