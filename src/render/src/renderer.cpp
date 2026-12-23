#include "gsg/render/renderer.hpp"

#include <d3dcompiler.h>

#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>

namespace gsg::render {
namespace {

void throw_if_failed(HRESULT hr, const char* what) {
  if (FAILED(hr)) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%08lX",
                  static_cast<unsigned long>(static_cast<ULONG>(hr)));
    throw std::runtime_error(std::string(what) + " (HRESULT 0x" + buf + ")");
  }
}

}  // namespace

Renderer::Renderer(HWND hwnd, int width, int height)
    : width_(width), height_(height), hwnd_(hwnd) {
  if (!hwnd) {
    throw std::invalid_argument("Renderer requires a valid HWND");
  }
  if (width <= 0 || height <= 0) {
    throw std::invalid_argument("Renderer width/height must be positive");
  }

#if defined(_DEBUG)
  {
    ComPtr<ID3D12Debug> debug;
    if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) {
      debug->EnableDebugLayer();
    }
  }
#endif

  create_device();
  create_command_objects();
  create_swap_chain(hwnd, width, height);
  create_rtv_heap();
  create_frame_resources();

  fence_event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  if (!fence_event_) {
    throw std::runtime_error("CreateEventW failed for DX12 fence");
  }
}

Renderer::~Renderer() {
  if (command_queue_ && fence_) {
    try {
      wait_for_gpu();
    } catch (...) {
      // Best-effort teardown; avoid throwing from destructor.
    }
  }
  release_frame_resources();
  if (fence_event_) {
    CloseHandle(fence_event_);
    fence_event_ = nullptr;
  }
}

void Renderer::create_device() {
  ComPtr<IDXGIFactory4> factory;
  UINT factory_flags = 0;
#if defined(_DEBUG)
  factory_flags |= DXGI_CREATE_FACTORY_DEBUG;
#endif
  HRESULT factory_hr =
      CreateDXGIFactory2(factory_flags, IID_PPV_ARGS(&factory));
  if (FAILED(factory_hr) && factory_flags != 0) {
    factory_hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&factory));
  }
  throw_if_failed(factory_hr, "CreateDXGIFactory2 failed");

  ComPtr<IDXGIAdapter1> adapter;
  ComPtr<IDXGIAdapter1> chosen;
  for (UINT i = 0;
       factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
    DXGI_ADAPTER_DESC1 desc{};
    adapter->GetDesc1(&desc);
    if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
      adapter.Reset();
      continue;
    }
    if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0,
                                    _uuidof(ID3D12Device), nullptr))) {
      chosen = adapter;
      break;
    }
    adapter.Reset();
  }

  if (!chosen) {
    // Fall back to WARP so a blank window still works without a DX12 GPU.
    ComPtr<IDXGIAdapter> warp;
    throw_if_failed(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)),
                    "EnumWarpAdapter failed");
    throw_if_failed(D3D12CreateDevice(warp.Get(), D3D_FEATURE_LEVEL_11_0,
                                      IID_PPV_ARGS(&device_)),
                    "D3D12CreateDevice (WARP) failed");
  } else {
    throw_if_failed(D3D12CreateDevice(chosen.Get(), D3D_FEATURE_LEVEL_11_0,
                                      IID_PPV_ARGS(&device_)),
                    "D3D12CreateDevice failed");
  }
}

void Renderer::create_command_objects() {
  D3D12_COMMAND_QUEUE_DESC queue_desc{};
  queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
  queue_desc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
  throw_if_failed(
      device_->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&command_queue_)),
      "CreateCommandQueue failed");

  for (UINT i = 0; i < k_frame_count; ++i) {
    throw_if_failed(device_->CreateCommandAllocator(
                        D3D12_COMMAND_LIST_TYPE_DIRECT,
                        IID_PPV_ARGS(&command_allocators_[i])),
                    "CreateCommandAllocator failed");
  }

  throw_if_failed(
      device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                 command_allocators_[0].Get(), nullptr,
                                 IID_PPV_ARGS(&command_list_)),
      "CreateCommandList failed");
  throw_if_failed(command_list_->Close(), "CommandList Close failed");

  throw_if_failed(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE,
                                       IID_PPV_ARGS(&fence_)),
                  "CreateFence failed");
  fence_value_ = 1;
  for (UINT i = 0; i < k_frame_count; ++i) {
    fence_values_[i] = 0;
  }
}

void Renderer::create_swap_chain(HWND hwnd, int width, int height) {
  ComPtr<IDXGIFactory4> factory;
  throw_if_failed(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)),
                  "CreateDXGIFactory2 (swap chain) failed");

  DXGI_SWAP_CHAIN_DESC1 desc{};
  desc.Width = static_cast<UINT>(width);
  desc.Height = static_cast<UINT>(height);
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  desc.BufferCount = k_frame_count;
  desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
  desc.Flags = 0;

  ComPtr<IDXGISwapChain1> swap_chain1;
  throw_if_failed(
      factory->CreateSwapChainForHwnd(command_queue_.Get(), hwnd, &desc,
                                      nullptr, nullptr, &swap_chain1),
      "CreateSwapChainForHwnd failed");

  throw_if_failed(factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER),
                  "MakeWindowAssociation failed");

  throw_if_failed(swap_chain1.As(&swap_chain_),
                  "QueryInterface IDXGISwapChain3 failed");
  frame_index_ = swap_chain_->GetCurrentBackBufferIndex();
}

void Renderer::create_rtv_heap() {
  D3D12_DESCRIPTOR_HEAP_DESC heap_desc{};
  heap_desc.NumDescriptors = k_frame_count;
  heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
  heap_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
  throw_if_failed(
      device_->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(&rtv_heap_)),
      "CreateDescriptorHeap (RTV) failed");
  rtv_descriptor_size_ =
      device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
}

void Renderer::create_frame_resources() {
  D3D12_CPU_DESCRIPTOR_HANDLE rtv_handle =
      rtv_heap_->GetCPUDescriptorHandleForHeapStart();

  for (UINT i = 0; i < k_frame_count; ++i) {
    throw_if_failed(swap_chain_->GetBuffer(i, IID_PPV_ARGS(&render_targets_[i])),
                    "SwapChain GetBuffer failed");
    device_->CreateRenderTargetView(render_targets_[i].Get(), nullptr,
                                    rtv_handle);
    rtv_handle.ptr += rtv_descriptor_size_;
  }
}

void Renderer::release_frame_resources() {
  for (UINT i = 0; i < k_frame_count; ++i) {
    render_targets_[i].Reset();
  }
}

void Renderer::wait_for_gpu() {
  const UINT64 fence_to_wait = fence_value_;
  throw_if_failed(command_queue_->Signal(fence_.Get(), fence_to_wait),
                  "CommandQueue Signal failed");
  ++fence_value_;

  if (fence_->GetCompletedValue() < fence_to_wait) {
    throw_if_failed(
        fence_->SetEventOnCompletion(fence_to_wait, fence_event_),
        "Fence SetEventOnCompletion failed");
    WaitForSingleObjectEx(fence_event_, INFINITE, FALSE);
  }

  fence_values_[frame_index_] = fence_to_wait;
}

void Renderer::move_to_next_frame() {
  const UINT64 current_fence = fence_value_;
  throw_if_failed(command_queue_->Signal(fence_.Get(), current_fence),
                  "CommandQueue Signal (frame) failed");
  ++fence_value_;

  frame_index_ = swap_chain_->GetCurrentBackBufferIndex();

  if (fence_->GetCompletedValue() < fence_values_[frame_index_]) {
    throw_if_failed(fence_->SetEventOnCompletion(fence_values_[frame_index_],
                                                 fence_event_),
                    "Fence SetEventOnCompletion (frame) failed");
    WaitForSingleObjectEx(fence_event_, INFINITE, FALSE);
  }
  fence_values_[frame_index_] = current_fence;
}

void Renderer::resize(int width, int height) {
  if (width <= 0 || height <= 0) {
    return;  // Minimized / zero-size client area — skip.
  }
  if (width == width_ && height == height_) {
    return;
  }

  wait_for_gpu();
  release_frame_resources();

  throw_if_failed(
      swap_chain_->ResizeBuffers(k_frame_count, static_cast<UINT>(width),
                                 static_cast<UINT>(height),
                                 DXGI_FORMAT_R8G8B8A8_UNORM, 0),
      "SwapChain ResizeBuffers failed");

  width_ = width;
  height_ = height;
  frame_index_ = swap_chain_->GetCurrentBackBufferIndex();
  create_frame_resources();
  // Force recreate upload path on next present.
  staging_width_ = 0;
  staging_height_ = 0;
  upload_buffer_.Reset();
  staging_texture_.Reset();
  upload_buffer_size_ = 0;
  ui_texture_.Reset();
  ui_upload_.Reset();
  ui_tex_w_ = 0;
  ui_tex_h_ = 0;
  bg_texture_.Reset();
  bg_upload_.Reset();
  bg_tex_w_ = 0;
  bg_tex_h_ = 0;
  bg_ready_ = false;
  if (globe_gpu_.ready()) {
    globe_gpu_.resize(device_.Get(), width_, height_);
  }
}

void Renderer::ensure_upload_resources(int width, int height) {
  if (staging_texture_ && upload_buffer_ && staging_width_ == width &&
      staging_height_ == height) {
    return;
  }

  wait_for_gpu();
  staging_texture_.Reset();
  upload_buffer_.Reset();

  D3D12_RESOURCE_DESC tex_desc{};
  tex_desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  tex_desc.Width = static_cast<UINT64>(width);
  tex_desc.Height = static_cast<UINT>(height);
  tex_desc.DepthOrArraySize = 1;
  tex_desc.MipLevels = 1;
  tex_desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  tex_desc.SampleDesc.Count = 1;
  tex_desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
  tex_desc.Flags = D3D12_RESOURCE_FLAG_NONE;

  D3D12_HEAP_PROPERTIES default_heap{};
  default_heap.Type = D3D12_HEAP_TYPE_DEFAULT;
  throw_if_failed(
      device_->CreateCommittedResource(
          &default_heap, D3D12_HEAP_FLAG_NONE, &tex_desc,
          D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
          IID_PPV_ARGS(&staging_texture_)),
      "CreateCommittedResource (staging texture) failed");

  UINT64 required = 0;
  device_->GetCopyableFootprints(&tex_desc, 0, 1, 0, nullptr, nullptr, nullptr,
                                 &required);

  D3D12_RESOURCE_DESC upload_desc{};
  upload_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  upload_desc.Width = required;
  upload_desc.Height = 1;
  upload_desc.DepthOrArraySize = 1;
  upload_desc.MipLevels = 1;
  upload_desc.SampleDesc.Count = 1;
  upload_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

  D3D12_HEAP_PROPERTIES upload_heap{};
  upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;
  throw_if_failed(
      device_->CreateCommittedResource(
          &upload_heap, D3D12_HEAP_FLAG_NONE, &upload_desc,
          D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
          IID_PPV_ARGS(&upload_buffer_)),
      "CreateCommittedResource (upload buffer) failed");

  staging_width_ = width;
  staging_height_ = height;
  upload_buffer_size_ = required;
}

void Renderer::render_frame(const ClearColor& color) {
  if (width_ <= 0 || height_ <= 0) {
    return;
  }

  throw_if_failed(command_allocators_[frame_index_]->Reset(),
                  "CommandAllocator Reset failed");
  throw_if_failed(
      command_list_->Reset(command_allocators_[frame_index_].Get(), nullptr),
      "CommandList Reset failed");

  D3D12_RESOURCE_BARRIER to_rt{};
  to_rt.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  to_rt.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
  to_rt.Transition.pResource = render_targets_[frame_index_].Get();
  to_rt.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
  to_rt.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
  to_rt.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  command_list_->ResourceBarrier(1, &to_rt);

  D3D12_CPU_DESCRIPTOR_HANDLE rtv =
      rtv_heap_->GetCPUDescriptorHandleForHeapStart();
  rtv.ptr += static_cast<SIZE_T>(frame_index_) * rtv_descriptor_size_;

  const float clear[4] = {color.r, color.g, color.b, color.a};
  command_list_->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
  command_list_->ClearRenderTargetView(rtv, clear, 0, nullptr);

  D3D12_RESOURCE_BARRIER to_present = to_rt;
  to_present.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
  to_present.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
  command_list_->ResourceBarrier(1, &to_present);

  throw_if_failed(command_list_->Close(), "CommandList Close (frame) failed");

  ID3D12CommandList* lists[] = {command_list_.Get()};
  command_queue_->ExecuteCommandLists(1, lists);

  throw_if_failed(swap_chain_->Present(1, 0), "SwapChain Present failed");
  move_to_next_frame();
}

void Renderer::present_rgba(const std::uint8_t* rgba, int width, int height,
                            std::size_t row_pitch_bytes) {
  if (!rgba || width <= 0 || height <= 0 || width_ <= 0 || height_ <= 0) {
    return;
  }
  if (width != width_ || height != height_) {
    throw std::invalid_argument(
        "present_rgba size must match the swap-chain client size");
  }

  const std::size_t src_pitch =
      row_pitch_bytes != 0 ? row_pitch_bytes
                           : static_cast<std::size_t>(width) * 4u;

  ensure_upload_resources(width, height);

  D3D12_RESOURCE_DESC tex_desc = staging_texture_->GetDesc();
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
  UINT num_rows = 0;
  UINT64 row_size = 0;
  UINT64 total = 0;
  device_->GetCopyableFootprints(&tex_desc, 0, 1, 0, &footprint, &num_rows,
                                 &row_size, &total);

  void* mapped = nullptr;
  throw_if_failed(upload_buffer_->Map(0, nullptr, &mapped),
                  "Upload buffer Map failed");
  auto* dst_base = static_cast<std::uint8_t*>(mapped);
  for (UINT row = 0; row < num_rows; ++row) {
    const std::uint8_t* src_row =
        rgba + static_cast<std::size_t>(row) * src_pitch;
    std::uint8_t* dst_row =
        dst_base + footprint.Offset +
        static_cast<std::size_t>(row) * footprint.Footprint.RowPitch;
    const std::size_t copy_bytes =
        static_cast<std::size_t>(width) * 4u;
    std::memcpy(dst_row, src_row, copy_bytes);
  }
  upload_buffer_->Unmap(0, nullptr);

  throw_if_failed(command_allocators_[frame_index_]->Reset(),
                  "CommandAllocator Reset failed");
  throw_if_failed(
      command_list_->Reset(command_allocators_[frame_index_].Get(), nullptr),
      "CommandList Reset failed");

  // Upload buffer → staging texture (staging starts / stays COPY_DEST).
  D3D12_TEXTURE_COPY_LOCATION dst_loc{};
  dst_loc.pResource = staging_texture_.Get();
  dst_loc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  dst_loc.SubresourceIndex = 0;

  D3D12_TEXTURE_COPY_LOCATION src_loc{};
  src_loc.pResource = upload_buffer_.Get();
  src_loc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
  src_loc.PlacedFootprint = footprint;

  command_list_->CopyTextureRegion(&dst_loc, 0, 0, 0, &src_loc, nullptr);

  D3D12_RESOURCE_BARRIER barriers[2]{};
  barriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barriers[0].Transition.pResource = staging_texture_.Get();
  barriers[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
  barriers[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
  barriers[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;

  barriers[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barriers[1].Transition.pResource = render_targets_[frame_index_].Get();
  barriers[1].Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
  barriers[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
  barriers[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  command_list_->ResourceBarrier(2, barriers);

  command_list_->CopyResource(render_targets_[frame_index_].Get(),
                              staging_texture_.Get());

  D3D12_RESOURCE_BARRIER after[2]{};
  after[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  after[0].Transition.pResource = staging_texture_.Get();
  after[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
  after[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
  after[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;

  after[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  after[1].Transition.pResource = render_targets_[frame_index_].Get();
  after[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
  after[1].Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
  after[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  command_list_->ResourceBarrier(2, after);

  throw_if_failed(command_list_->Close(), "CommandList Close (present) failed");

  ID3D12CommandList* lists[] = {command_list_.Get()};
  command_queue_->ExecuteCommandLists(1, lists);

  throw_if_failed(swap_chain_->Present(1, 0), "SwapChain Present failed");
  move_to_next_frame();
}

void Renderer::begin_upload_list() {
  wait_for_gpu();
  throw_if_failed(command_allocators_[frame_index_]->Reset(),
                  "CommandAllocator Reset (upload) failed");
  throw_if_failed(
      command_list_->Reset(command_allocators_[frame_index_].Get(), nullptr),
      "CommandList Reset (upload) failed");
}

void Renderer::end_upload_list() {
  throw_if_failed(command_list_->Close(), "CommandList Close (upload) failed");
  ID3D12CommandList* lists[] = {command_list_.Get()};
  command_queue_->ExecuteCommandLists(1, lists);
  wait_for_gpu();
  // The copies have finished, so the UPLOAD staging buffers are no longer read.
  globe_gpu_.release_staging();
}

bool Renderer::try_init_globe_gpu() {
  if (globe_gpu_init_attempted_) {
    return globe_gpu_.ready() && ui_pipeline_ready_;
  }
  globe_gpu_init_attempted_ = true;
  if (!globe_gpu_.try_init(device_.Get())) {
    return false;
  }
  globe_gpu_.resize(device_.Get(), width_, height_);
  ensure_ui_overlay_pipeline();
  if (!ui_pipeline_ready_) {
    // Keep CPU present_rgba if the UI overlay PSO cannot be built.
    return false;
  }
  return globe_gpu_.ready();
}

bool Renderer::globe_gpu_ready() const noexcept {
  return globe_gpu_.ready();
}

void Renderer::upload_globe_sphere(std::span<const GlobeGpuVertex> vertices,
                                   std::span<const std::uint32_t> indices) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_sphere(device_.Get(), command_list_.Get(), command_queue_.Get(),
                        vertices, indices);
  end_upload_list();
}

void Renderer::upload_globe_borders(std::span<const GlobeGpuVertex> vertices,
                                    std::span<const std::uint32_t> indices) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_border_lines(device_.Get(), command_list_.Get(),
                              command_queue_.Get(), vertices, indices);
  end_upload_list();
}

void Renderer::upload_globe_adm1(std::span<const GlobeGpuVertex> vertices,
                                 std::span<const std::uint32_t> indices) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_adm1_lines(device_.Get(), command_list_.Get(),
                            command_queue_.Get(), vertices, indices);
  end_upload_list();
}

void Renderer::upload_globe_country_hl(
    std::span<const GlobeGpuColorVertex> vertices,
    std::span<const std::uint32_t> indices) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_country_hl_lines(device_.Get(), command_list_.Get(),
                                  command_queue_.Get(), vertices, indices);
  end_upload_list();
}

void Renderer::upload_globe_region_hl(std::span<const GlobeGpuColorVertex> vertices,
                                      std::span<const std::uint32_t> indices) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_region_hl_lines(device_.Get(), command_list_.Get(),
                                 command_queue_.Get(), vertices, indices);
  end_upload_list();
}

void Renderer::upload_globe_country_fill(
    std::span<const GlobeGpuVertex> vertices,
    std::span<const std::uint32_t> indices) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_country_fill(device_.Get(), command_list_.Get(),
                              command_queue_.Get(), vertices, indices);
  end_upload_list();
}

void Renderer::upload_globe_region_fill(
    std::span<const GlobeGpuVertex> vertices,
    std::span<const std::uint32_t> indices) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_region_fill(device_.Get(), command_list_.Get(),
                             command_queue_.Get(), vertices, indices);
  end_upload_list();
}

void Renderer::clear_globe_country_hl() { globe_gpu_.clear_country_hl(); }
void Renderer::clear_globe_region_hl() { globe_gpu_.clear_region_hl(); }
void Renderer::clear_globe_country_fill() { globe_gpu_.clear_country_fill(); }
void Renderer::clear_globe_region_fill() { globe_gpu_.clear_region_fill(); }

void Renderer::upload_globe_player_hl(
    std::span<const GlobeGpuColorVertex> vertices,
    std::span<const std::uint32_t> indices) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_player_hl_lines(device_.Get(), command_list_.Get(),
                                 command_queue_.Get(), vertices, indices);
  end_upload_list();
}

void Renderer::upload_globe_player_fill(
    std::span<const GlobeGpuVertex> vertices,
    std::span<const std::uint32_t> indices) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_player_fill(device_.Get(), command_list_.Get(),
                             command_queue_.Get(), vertices, indices);
  end_upload_list();
}

bool Renderer::upload_globe_texture(GlobeTextureSlot slot, DXGI_FORMAT format,
                                    int width, int height,
                                    std::span<const GlobeGpuTextureMip> mips) {
  if (!globe_gpu_.ready()) {
    return false;
  }
  begin_upload_list();
  const bool ok = globe_gpu_.set_texture(device_.Get(), command_list_.Get(),
                                         slot, format, width, height, mips);
  end_upload_list();
  return ok;
}

void Renderer::upload_globe_patch_grid(int cells) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_patch_grid(device_.Get(), command_list_.Get(),
                            command_queue_.Get(), cells);
  end_upload_list();
}

void Renderer::upload_globe_sector_lines(
    std::span<const GlobeGpuColorVertex> vertices,
    std::span<const std::uint32_t> indices) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_sector_lines(device_.Get(), command_list_.Get(),
                              command_queue_.Get(), vertices, indices);
  end_upload_list();
}

void Renderer::clear_globe_sector_lines() { globe_gpu_.clear_sector_lines(); }

void Renderer::upload_globe_admin_lines(
    std::span<const GlobeGpuColorVertex> vertices,
    std::span<const std::uint32_t> indices) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_admin_lines(device_.Get(), command_list_.Get(),
                             command_queue_.Get(), vertices, indices);
  end_upload_list();
}

void Renderer::clear_globe_admin_lines() { globe_gpu_.clear_admin_lines(); }

void Renderer::upload_globe_props(std::span<const GlobeGpuPropInstance> props,
                                  std::uint32_t building_count) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_props(device_.Get(), command_list_.Get(), command_queue_.Get(), props,
                       building_count);
  end_upload_list();
}

void Renderer::clear_globe_props() { globe_gpu_.clear_props(); }

void Renderer::upload_globe_state_lines(std::span<const GlobeGpuColorVertex> vertices,
                                        std::span<const std::uint32_t> indices) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_state_lines(device_.Get(), command_list_.Get(), command_queue_.Get(),
                             vertices, indices);
  end_upload_list();
}

void Renderer::clear_globe_player_hl() { globe_gpu_.clear_player_hl(); }
void Renderer::clear_globe_player_fill() { globe_gpu_.clear_player_fill(); }

void Renderer::upload_space_stars(
    std::span<const GlobeGpuColorVertex> points) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_space_stars(device_.Get(), command_list_.Get(),
                             command_queue_.Get(), points);
  end_upload_list();
}

void Renderer::upload_space_orbits(
    std::span<const GlobeGpuColorVertex> vertices,
    std::span<const std::uint32_t> indices) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_space_orbits(device_.Get(), command_list_.Get(),
                              command_queue_.Get(), vertices, indices);
  end_upload_list();
}

void Renderer::clear_space_orbits() { globe_gpu_.clear_space_orbits(); }

void Renderer::upload_space_sun(std::span<const GlobeGpuColorVertex> vertices,
                                std::span<const std::uint32_t> indices) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_space_sun(device_.Get(), command_list_.Get(),
                           command_queue_.Get(), vertices, indices);
  end_upload_list();
}

void Renderer::upload_space_sun_glow(
    std::span<const GlobeGpuColorVertex> vertices,
    std::span<const std::uint32_t> indices) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_space_sun_glow(device_.Get(), command_list_.Get(),
                                command_queue_.Get(), vertices, indices);
  end_upload_list();
}

void Renderer::upload_space_bodies(
    std::span<const GlobeGpuColorVertex> vertices,
    std::span<const std::uint32_t> indices) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_space_bodies(device_.Get(), command_list_.Get(),
                              command_queue_.Get(), vertices, indices);
  end_upload_list();
}

void Renderer::upload_space_rings(
    std::span<const GlobeGpuColorVertex> vertices,
    std::span<const std::uint32_t> indices) {
  if (!globe_gpu_.ready()) {
    return;
  }
  begin_upload_list();
  globe_gpu_.set_space_rings(device_.Get(), command_list_.Get(),
                             command_queue_.Get(), vertices, indices);
  end_upload_list();
}

void Renderer::upload_globe_background(const std::uint8_t* rgba, int width,
                                       int height) {
  if (!rgba || width <= 0 || height <= 0 || width != width_ ||
      height != height_) {
    bg_ready_ = false;
    return;
  }

  wait_for_gpu();
  if (!bg_texture_ || bg_tex_w_ != width || bg_tex_h_ != height) {
    bg_texture_.Reset();
    bg_upload_.Reset();
    bg_tex_w_ = width;
    bg_tex_h_ = height;

    D3D12_RESOURCE_DESC tex{};
    tex.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    tex.Width = static_cast<UINT64>(width);
    tex.Height = static_cast<UINT>(height);
    tex.DepthOrArraySize = 1;
    tex.MipLevels = 1;
    tex.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    tex.SampleDesc.Count = 1;
    tex.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;

    D3D12_HEAP_PROPERTIES def{};
    def.Type = D3D12_HEAP_TYPE_DEFAULT;
    throw_if_failed(device_->CreateCommittedResource(
                        &def, D3D12_HEAP_FLAG_NONE, &tex,
                        D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                        IID_PPV_ARGS(&bg_texture_)),
                    "Create background texture failed");

    UINT64 required = 0;
    device_->GetCopyableFootprints(&tex, 0, 1, 0, nullptr, nullptr, nullptr,
                                   &required);
    D3D12_RESOURCE_DESC up{};
    up.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    up.Width = required;
    up.Height = 1;
    up.DepthOrArraySize = 1;
    up.MipLevels = 1;
    up.SampleDesc.Count = 1;
    up.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES up_heap{};
    up_heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    throw_if_failed(device_->CreateCommittedResource(
                        &up_heap, D3D12_HEAP_FLAG_NONE, &up,
                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                        IID_PPV_ARGS(&bg_upload_)),
                    "Create background upload failed");
  }

  D3D12_RESOURCE_DESC tex_desc = bg_texture_->GetDesc();
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
  UINT num_rows = 0;
  UINT64 row_size = 0;
  UINT64 total = 0;
  device_->GetCopyableFootprints(&tex_desc, 0, 1, 0, &footprint, &num_rows,
                                 &row_size, &total);

  void* mapped = nullptr;
  throw_if_failed(bg_upload_->Map(0, nullptr, &mapped), "BG Map failed");
  auto* dst = static_cast<std::uint8_t*>(mapped);
  const std::size_t src_pitch = static_cast<std::size_t>(width) * 4u;
  for (UINT row = 0; row < num_rows; ++row) {
    std::memcpy(dst + footprint.Offset +
                    static_cast<std::size_t>(row) * footprint.Footprint.RowPitch,
                rgba + static_cast<std::size_t>(row) * src_pitch, src_pitch);
  }
  bg_upload_->Unmap(0, nullptr);

  begin_upload_list();
  D3D12_TEXTURE_COPY_LOCATION dst_loc{};
  dst_loc.pResource = bg_texture_.Get();
  dst_loc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  D3D12_TEXTURE_COPY_LOCATION src_loc{};
  src_loc.pResource = bg_upload_.Get();
  src_loc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
  src_loc.PlacedFootprint = footprint;

  // First create leaves the texture in COPY_DEST; later uploads start from
  // COPY_SOURCE (left that way after the previous upload / present blit).
  if (bg_ready_) {
    D3D12_RESOURCE_BARRIER to_dest{};
    to_dest.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    to_dest.Transition.pResource = bg_texture_.Get();
    to_dest.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
    to_dest.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
    to_dest.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    command_list_->ResourceBarrier(1, &to_dest);
  }
  command_list_->CopyTextureRegion(&dst_loc, 0, 0, 0, &src_loc, nullptr);
  D3D12_RESOURCE_BARRIER to_src{};
  to_src.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  to_src.Transition.pResource = bg_texture_.Get();
  to_src.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
  to_src.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
  to_src.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  command_list_->ResourceBarrier(1, &to_src);
  end_upload_list();
  bg_ready_ = true;
}

void Renderer::ensure_ui_overlay_pipeline() {
  if (ui_pipeline_ready_ || !device_) {
    return;
  }

  constexpr const char* k_ui_hlsl = R"HLSL(
Texture2D uiTex : register(t0);
SamplerState uiSamp : register(s0);
struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VSOut VSMain(uint id : SV_VertexID) {
  VSOut o;
  float2 uv = float2((id << 1) & 2, id & 2);
  o.uv = uv;
  o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
  return o;
}
float4 PSMain(VSOut i) : SV_TARGET {
  return uiTex.Sample(uiSamp, i.uv);
}
)HLSL";

  ComPtr<ID3DBlob> vs;
  ComPtr<ID3DBlob> ps;
  ComPtr<ID3DBlob> err;
  if (FAILED(D3DCompile(k_ui_hlsl, std::strlen(k_ui_hlsl), "ui.hlsl", nullptr,
                        nullptr, "VSMain", "vs_5_0", 0, 0, &vs, &err)) ||
      FAILED(D3DCompile(k_ui_hlsl, std::strlen(k_ui_hlsl), "ui.hlsl", nullptr,
                        nullptr, "PSMain", "ps_5_0", 0, 0, &ps, &err))) {
    return;
  }

  D3D12_DESCRIPTOR_RANGE range{};
  range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
  range.NumDescriptors = 1;
  range.BaseShaderRegister = 0;
  range.RegisterSpace = 0;
  range.OffsetInDescriptorsFromTableStart = 0;

  D3D12_ROOT_PARAMETER param{};
  param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
  param.DescriptorTable.NumDescriptorRanges = 1;
  param.DescriptorTable.pDescriptorRanges = &range;
  param.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

  D3D12_STATIC_SAMPLER_DESC samp{};
  samp.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
  samp.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  samp.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  samp.ShaderRegister = 0;
  samp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

  D3D12_ROOT_SIGNATURE_DESC rs{};
  rs.NumParameters = 1;
  rs.pParameters = &param;
  rs.NumStaticSamplers = 1;
  rs.pStaticSamplers = &samp;
  rs.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

  ComPtr<ID3DBlob> sig;
  if (FAILED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1,
                                         &sig, &err))) {
    return;
  }
  if (FAILED(device_->CreateRootSignature(0, sig->GetBufferPointer(),
                                          sig->GetBufferSize(),
                                          IID_PPV_ARGS(&ui_root_)))) {
    return;
  }

  D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
  pso.pRootSignature = ui_root_.Get();
  pso.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
  pso.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
  pso.BlendState.RenderTarget[0].BlendEnable = TRUE;
  pso.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
  pso.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
  pso.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
  pso.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
  pso.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
  pso.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
  pso.BlendState.RenderTarget[0].RenderTargetWriteMask =
      D3D12_COLOR_WRITE_ENABLE_ALL;
  pso.SampleMask = UINT_MAX;
  pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
  pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
  pso.DepthStencilState.DepthEnable = FALSE;
  pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  pso.NumRenderTargets = 1;
  pso.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
  pso.SampleDesc.Count = 1;
  if (FAILED(device_->CreateGraphicsPipelineState(&pso,
                                                  IID_PPV_ARGS(&ui_pso_)))) {
    return;
  }

  D3D12_DESCRIPTOR_HEAP_DESC heap{};
  heap.NumDescriptors = 1;
  heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
  heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
  if (FAILED(device_->CreateDescriptorHeap(&heap,
                                           IID_PPV_ARGS(&ui_srv_heap_)))) {
    return;
  }

  ui_pipeline_ready_ = true;
}

void Renderer::present_globe(const GlobeGpuConstants& constants, bool draw_adm1,
                             const std::uint8_t* ui_rgba, int ui_width,
                             int ui_height) {
  if (!globe_gpu_.ready() || width_ <= 0 || height_ <= 0) {
    return;
  }

  globe_gpu_.resize(device_.Get(), width_, height_);
  ensure_ui_overlay_pipeline();

  const bool draw_ui = ui_rgba && ui_width == width_ && ui_height == height_ &&
                       ui_pipeline_ready_;
  if (draw_ui && (!ui_texture_ || ui_tex_w_ != width_ || ui_tex_h_ != height_)) {
    wait_for_gpu();
    ui_texture_.Reset();
    ui_upload_.Reset();
    ui_tex_w_ = width_;
    ui_tex_h_ = height_;

    D3D12_RESOURCE_DESC tex{};
    tex.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    tex.Width = static_cast<UINT64>(width_);
    tex.Height = static_cast<UINT>(height_);
    tex.DepthOrArraySize = 1;
    tex.MipLevels = 1;
    tex.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    tex.SampleDesc.Count = 1;
    tex.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;

    D3D12_HEAP_PROPERTIES def{};
    def.Type = D3D12_HEAP_TYPE_DEFAULT;
    throw_if_failed(device_->CreateCommittedResource(
                        &def, D3D12_HEAP_FLAG_NONE, &tex,
                        D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                        IID_PPV_ARGS(&ui_texture_)),
                    "Create UI texture failed");

    UINT64 required = 0;
    device_->GetCopyableFootprints(&tex, 0, 1, 0, nullptr, nullptr, nullptr,
                                   &required);
    D3D12_RESOURCE_DESC up{};
    up.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    up.Width = required;
    up.Height = 1;
    up.DepthOrArraySize = 1;
    up.MipLevels = 1;
    up.SampleDesc.Count = 1;
    up.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES up_heap{};
    up_heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    throw_if_failed(device_->CreateCommittedResource(
                        &up_heap, D3D12_HEAP_FLAG_NONE, &up,
                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                        IID_PPV_ARGS(&ui_upload_)),
                    "Create UI upload failed");

    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;
    device_->CreateShaderResourceView(
        ui_texture_.Get(), &srv,
        ui_srv_heap_->GetCPUDescriptorHandleForHeapStart());
  }

  throw_if_failed(command_allocators_[frame_index_]->Reset(),
                  "CommandAllocator Reset (globe) failed");
  throw_if_failed(
      command_list_->Reset(command_allocators_[frame_index_].Get(), nullptr),
      "CommandList Reset (globe) failed");

  // World-space backdrop is drawn by GlobeGpu with the camera view-proj.
  // Do not blit a screen-space underlay — that made the universe stagnant.
  {
    D3D12_RESOURCE_BARRIER to_rt{};
    to_rt.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    to_rt.Transition.pResource = render_targets_[frame_index_].Get();
    to_rt.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    to_rt.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    to_rt.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    command_list_->ResourceBarrier(1, &to_rt);
  }

  D3D12_CPU_DESCRIPTOR_HANDLE rtv =
      rtv_heap_->GetCPUDescriptorHandleForHeapStart();
  rtv.ptr += static_cast<SIZE_T>(frame_index_) * rtv_descriptor_size_;

  globe_gpu_.record(command_list_.Get(), rtv, width_, height_, constants,
                    draw_adm1, /*clear_color=*/true);

  if (draw_ui) {
    D3D12_RESOURCE_DESC tex_desc = ui_texture_->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT num_rows = 0;
    UINT64 row_size = 0;
    UINT64 total = 0;
    device_->GetCopyableFootprints(&tex_desc, 0, 1, 0, &footprint, &num_rows,
                                   &row_size, &total);

    void* mapped = nullptr;
    throw_if_failed(ui_upload_->Map(0, nullptr, &mapped), "UI Map failed");
    auto* dst = static_cast<std::uint8_t*>(mapped);
    const std::size_t src_pitch = static_cast<std::size_t>(width_) * 4u;
    for (UINT row = 0; row < num_rows; ++row) {
      std::memcpy(dst + footprint.Offset +
                      static_cast<std::size_t>(row) *
                          footprint.Footprint.RowPitch,
                  ui_rgba + static_cast<std::size_t>(row) * src_pitch,
                  src_pitch);
    }
    ui_upload_->Unmap(0, nullptr);

    D3D12_TEXTURE_COPY_LOCATION dst_loc{};
    dst_loc.pResource = ui_texture_.Get();
    dst_loc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION src_loc{};
    src_loc.pResource = ui_upload_.Get();
    src_loc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src_loc.PlacedFootprint = footprint;
    command_list_->CopyTextureRegion(&dst_loc, 0, 0, 0, &src_loc, nullptr);

    D3D12_RESOURCE_BARRIER to_srv{};
    to_srv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    to_srv.Transition.pResource = ui_texture_.Get();
    to_srv.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    to_srv.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    to_srv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    command_list_->ResourceBarrier(1, &to_srv);

    command_list_->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    command_list_->SetGraphicsRootSignature(ui_root_.Get());
    command_list_->SetPipelineState(ui_pso_.Get());
    ID3D12DescriptorHeap* heaps[] = {ui_srv_heap_.Get()};
    command_list_->SetDescriptorHeaps(1, heaps);
    command_list_->SetGraphicsRootDescriptorTable(
        0, ui_srv_heap_->GetGPUDescriptorHandleForHeapStart());
    command_list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    D3D12_VIEWPORT vp{};
    vp.Width = static_cast<float>(width_);
    vp.Height = static_cast<float>(height_);
    vp.MaxDepth = 1.f;
    command_list_->RSSetViewports(1, &vp);
    D3D12_RECT sc{0, 0, width_, height_};
    command_list_->RSSetScissorRects(1, &sc);
    command_list_->DrawInstanced(3, 1, 0, 0);

    D3D12_RESOURCE_BARRIER back{};
    back.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    back.Transition.pResource = ui_texture_.Get();
    back.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    back.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
    back.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    command_list_->ResourceBarrier(1, &back);
  }

  D3D12_RESOURCE_BARRIER to_present{};
  to_present.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  to_present.Transition.pResource = render_targets_[frame_index_].Get();
  to_present.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
  to_present.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
  to_present.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  command_list_->ResourceBarrier(1, &to_present);

  throw_if_failed(command_list_->Close(), "CommandList Close (globe) failed");
  ID3D12CommandList* lists[] = {command_list_.Get()};
  command_queue_->ExecuteCommandLists(1, lists);
  throw_if_failed(swap_chain_->Present(1, 0), "SwapChain Present failed");
  move_to_next_frame();
}

bool Renderer::try_init_battle_gpu() {
  if (!battle_gpu_init_attempted_) {
    battle_gpu_init_attempted_ = true;
    (void)battle_gpu_.try_init(device_.Get());
  }
  return battle_gpu_.ready();
}

void Renderer::present_battle(const gsg::tactical::GpuStaticScene& scene,
                              const gsg::tactical::GpuFrame& frame,
                              const std::uint8_t* ui_rgba, int ui_width,
                              int ui_height) {
  if (!battle_gpu_.ready() || width_ <= 0 || height_ <= 0) {
    return;
  }
  if (battle_gpu_.scene_version() != scene.version) {
    begin_upload_list();
    const bool ok = battle_gpu_.set_scene(device_.Get(), command_list_.Get(), scene);
    end_upload_list();
    battle_gpu_.release_staging();
    if (!ok) {
      throw std::runtime_error("battle scene upload failed: " + battle_gpu_.last_error());
    }
  }

  throw_if_failed(command_allocators_[frame_index_]->Reset(),
                  "CommandAllocator Reset (battle) failed");
  throw_if_failed(
      command_list_->Reset(command_allocators_[frame_index_].Get(), nullptr),
      "CommandList Reset (battle) failed");
  D3D12_RESOURCE_BARRIER b{};
  b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  b.Transition.pResource = render_targets_[frame_index_].Get();
  b.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
  b.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
  b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  command_list_->ResourceBarrier(1, &b);

  D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv_heap_->GetCPUDescriptorHandleForHeapStart();
  rtv.ptr += static_cast<SIZE_T>(frame_index_) * rtv_descriptor_size_;
  const bool ui_ok = ui_rgba && ui_width == width_ && ui_height == height_;
  battle_gpu_.record(device_.Get(), command_list_.Get(), rtv, width_, height_, frame,
                     ui_ok ? ui_rgba : nullptr, static_cast<int>(frame_index_));

  std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
  command_list_->ResourceBarrier(1, &b);
  throw_if_failed(command_list_->Close(), "CommandList Close (battle) failed");
  ID3D12CommandList* lists[] = {command_list_.Get()};
  command_queue_->ExecuteCommandLists(1, lists);
  throw_if_failed(swap_chain_->Present(1, 0), "SwapChain Present failed");
  move_to_next_frame();
}

}  // namespace gsg::render

