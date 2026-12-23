#include "gsg/render/land_patch_loader.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>

namespace gsg::render {
namespace {

using Microsoft::WRL::ComPtr;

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

}  // namespace

LandPatchLoader::LandPatchLoader(ID3D12Device* device) : device_(device) {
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

GlobeGpuLandPatch LandPatchLoader::load(std::span<const std::uint8_t> picture, int size,
                                        std::span<const GlobeGpuColorVertex> vertices,
                                        std::span<const std::uint32_t> indices) {
  if (!ready_ || size <= 0 ||
      picture.size() < static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4) {
    return {};
  }
  D3D12_RESOURCE_DESC picture_desc{};
  picture_desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  picture_desc.Width = static_cast<UINT64>(size);
  picture_desc.Height = static_cast<UINT>(size);
  picture_desc.DepthOrArraySize = 1;
  picture_desc.MipLevels = 1;
  picture_desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  picture_desc.SampleDesc.Count = 1;
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
  UINT rows = 0;
  UINT64 row_bytes = 0;
  UINT64 picture_bytes = 0;
  device_->GetCopyableFootprints(&picture_desc, 0, 1, 0, &layout, &rows, &row_bytes,
                                 &picture_bytes);
  const auto vertex_bytes = static_cast<UINT>(vertices.size_bytes());
  const auto index_bytes = static_cast<UINT>(indices.size_bytes());
  const bool has_lines = !vertices.empty() && !indices.empty();

  // Left in the common state: the copy queue and then the drawing take what
  // they need from there without a barrier.
  GlobeGpuLandPatch patch;
  patch.picture = make(device_.Get(), D3D12_HEAP_TYPE_DEFAULT, picture_desc,
                       D3D12_RESOURCE_STATE_COMMON);
  const auto staging =
      make(device_.Get(), D3D12_HEAP_TYPE_UPLOAD,
           buffer_of(picture_bytes + (has_lines ? UINT64{vertex_bytes} + index_bytes : 0)),
           D3D12_RESOURCE_STATE_GENERIC_READ);
  if (!patch.picture || !staging) {
    return {};
  }
  if (has_lines) {
    patch.vertices = make(device_.Get(), D3D12_HEAP_TYPE_DEFAULT, buffer_of(vertex_bytes),
                          D3D12_RESOURCE_STATE_COMMON);
    patch.indices = make(device_.Get(), D3D12_HEAP_TYPE_DEFAULT, buffer_of(index_bytes),
                         D3D12_RESOURCE_STATE_COMMON);
    if (!patch.vertices || !patch.indices) {
      return {};
    }
  }

  void* mapped = nullptr;
  if (FAILED(staging->Map(0, nullptr, &mapped))) {
    return {};
  }
  auto* const bytes = static_cast<std::uint8_t*>(mapped);
  const std::size_t pitch = static_cast<std::size_t>(size) * 4;
  for (std::size_t y = 0; y < static_cast<std::size_t>(size); ++y) {
    std::memcpy(bytes + layout.Offset + y * layout.Footprint.RowPitch, picture.data() + y * pitch,
                pitch);
  }
  if (has_lines) {
    std::memcpy(bytes + picture_bytes, vertices.data(), vertex_bytes);
    std::memcpy(bytes + picture_bytes + vertex_bytes, indices.data(), index_bytes);
  }
  staging->Unmap(0, nullptr);

  if (FAILED(allocator_->Reset()) || FAILED(list_->Reset(allocator_.Get(), nullptr))) {
    return {};
  }
  D3D12_TEXTURE_COPY_LOCATION to{};
  to.pResource = patch.picture.Get();
  to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  D3D12_TEXTURE_COPY_LOCATION from{};
  from.pResource = staging.Get();
  from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
  from.PlacedFootprint = layout;
  list_->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
  if (has_lines) {
    list_->CopyBufferRegion(patch.vertices.Get(), 0, staging.Get(), picture_bytes, vertex_bytes);
    list_->CopyBufferRegion(patch.indices.Get(), 0, staging.Get(), picture_bytes + vertex_bytes,
                            index_bytes);
    patch.vertex_view = {patch.vertices->GetGPUVirtualAddress(), vertex_bytes,
                         static_cast<UINT>(sizeof(GlobeGpuColorVertex))};
    patch.index_view = {patch.indices->GetGPUVirtualAddress(), index_bytes, DXGI_FORMAT_R32_UINT};
    patch.index_count = static_cast<UINT>(indices.size());
  }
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
  return patch;
}

}  // namespace gsg::render
