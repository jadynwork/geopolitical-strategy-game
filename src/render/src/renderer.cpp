#include "gsg/render/renderer.hpp"

#include <cstdio>
#include <stdexcept>
#include <string>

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

}  // namespace gsg::render
