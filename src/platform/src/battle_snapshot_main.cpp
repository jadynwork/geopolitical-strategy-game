// gsg_battle_snapshot: render the battle view both ways, on the CPU and with
// the DX12 battle renderer (fix log item 23), and save BMP files side by side
// for review. Uses the WARP software adapter by default so it runs on CI
// machines without a GPU.
//
//   gsg_battle_snapshot <out_dir> [--hardware]
//
// Each scene writes <name>_cpu.bmp and <name>_gpu.bmp from the same battle
// state (squad member selected, cover tile hovered, tracers in flight).

#include "gsg/draw/image.hpp"
#include "gsg/render/battle_gpu.hpp"
#include "gsg/tactical/engagement.hpp"
#include "gsg/tactical/screen.hpp"
#include "gsg/text/raster.hpp"

#include <dxgi1_6.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")

using Microsoft::WRL::ComPtr;

namespace {

constexpr int k_width = 1600;
constexpr int k_height = 900;

struct Scene {
  const char* name;
  std::uint64_t seed;
  gsg::tactical::Terrain terrain;
};

constexpr Scene k_scenes[] = {
    {"b1_urban", 7, gsg::tactical::Terrain::Urban},
    {"b2_desert", 11, gsg::tactical::Terrain::Desert},
    {"b3_forest", 5, gsg::tactical::Terrain::Forest},
    {"b4_arctic", 3, gsg::tactical::Terrain::Arctic},
    {"b5_industrial", 9, gsg::tactical::Terrain::Industrial},
};

void check(HRESULT hr, const char* what) {
  if (FAILED(hr)) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), " (HRESULT 0x%08lX)",
                  static_cast<unsigned long>(static_cast<ULONG>(hr)));
    throw std::runtime_error(std::string(what) + buf);
  }
}

void write_bmp(const std::filesystem::path& path, const std::uint8_t* rgba, int w, int h,
               std::size_t pitch) {
  const int row = (w * 3 + 3) & ~3;
  const std::uint32_t size = 54u + static_cast<std::uint32_t>(row * h);
  std::vector<std::uint8_t> out(size, 0);
  auto put32 = [&](std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out[at + i] = static_cast<std::uint8_t>(v >> (8 * i));
  };
  out[0] = 'B';
  out[1] = 'M';
  put32(2, size);
  put32(10, 54);
  put32(14, 40);
  put32(18, static_cast<std::uint32_t>(w));
  put32(22, static_cast<std::uint32_t>(h));
  out[26] = 1;
  out[28] = 24;
  for (int y = 0; y < h; ++y) {
    const std::uint8_t* src = rgba + static_cast<std::size_t>(h - 1 - y) * pitch;
    std::uint8_t* dst = out.data() + 54 + static_cast<std::size_t>(y) * row;
    for (int x = 0; x < w; ++x) {
      dst[x * 3 + 0] = src[x * 4 + 2];
      dst[x * 3 + 1] = src[x * 4 + 1];
      dst[x * 3 + 2] = src[x * 4 + 0];
    }
  }
  std::ofstream(path, std::ios::binary)
      .write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
}

struct Gpu {
  ComPtr<ID3D12Device> device;
  ComPtr<ID3D12CommandQueue> queue;
  ComPtr<ID3D12CommandAllocator> alloc;
  ComPtr<ID3D12GraphicsCommandList> list;
  ComPtr<ID3D12Fence> fence;
  UINT64 fence_value = 0;
  HANDLE event = nullptr;

  void open() {
    check(alloc->Reset(), "allocator reset");
    check(list->Reset(alloc.Get(), nullptr), "list reset");
  }
  void submit_and_wait() {
    check(list->Close(), "list close");
    ID3D12CommandList* lists[] = {list.Get()};
    queue->ExecuteCommandLists(1, lists);
    ++fence_value;
    check(queue->Signal(fence.Get(), fence_value), "signal");
    if (fence->GetCompletedValue() < fence_value) {
      check(fence->SetEventOnCompletion(fence_value, event), "fence event");
      WaitForSingleObject(event, INFINITE);
    }
    check(device->GetDeviceRemovedReason(), "device removed");
  }
};

Gpu make_gpu(bool hardware) {
  Gpu g;
  ComPtr<IDXGIFactory4> factory;
  check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "DXGI factory");
  ComPtr<IDXGIAdapter> adapter;
  if (!hardware) {
    check(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)), "WARP adapter");
  }
  check(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&g.device)),
        "D3D12 device");
  D3D12_COMMAND_QUEUE_DESC q{};
  q.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
  check(g.device->CreateCommandQueue(&q, IID_PPV_ARGS(&g.queue)), "queue");
  check(g.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&g.alloc)),
        "allocator");
  check(g.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g.alloc.Get(), nullptr,
                                    IID_PPV_ARGS(&g.list)),
        "command list");
  check(g.list->Close(), "initial close");
  check(g.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g.fence)), "fence");
  g.event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  return g;
}

// Same staging as tools/battle_shot.cpp: select a squad member, hover the
// best cover tile, freeze a few bursts of tracers.
void stage(gsg::tactical::BattleScreen& screen, gsg::draw::Image& img) {
  screen.render(img);
  screen.debug_select(2);
  screen.debug_hover_cover_tile();
  screen.debug_ambient(8);
}

}  // namespace

int main(int argc, char** argv) {
  try {
    const std::filesystem::path out_dir = argc > 1 ? argv[1] : "snapshots";
    bool hardware = false;
    for (int i = 2; i < argc; ++i) {
      if (std::string(argv[i]) == "--hardware") hardware = true;
    }
    std::filesystem::create_directories(out_dir);
    const auto t0 = std::chrono::steady_clock::now();
    auto secs = [&] {
      return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    };

    (void)gsg::text::load_font_file(GSG_UI_FONT_PATH);
    (void)gsg::tactical::load_battle_fonts(GSG_MONO_FONT_PATH, GSG_MONO_BOLD_FONT_PATH);

    Gpu g = make_gpu(hardware);
    gsg::render::BattleGpu battle_gpu;
    if (!battle_gpu.try_init(g.device.Get())) {
      std::cerr << "BattleGpu init failed: " << battle_gpu.last_error() << "\n";
      return 3;
    }
    std::cerr << "[" << secs() << " s] battle pipelines built\n";

    // Offscreen target + readback.
    D3D12_RESOURCE_DESC rt{};
    rt.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rt.Width = k_width;
    rt.Height = k_height;
    rt.DepthOrArraySize = 1;
    rt.MipLevels = 1;
    rt.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    rt.SampleDesc.Count = 1;
    rt.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_HEAP_PROPERTIES def{};
    def.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_CLEAR_VALUE clear{};
    clear.Format = rt.Format;
    ComPtr<ID3D12Resource> target;
    check(g.device->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &rt,
                                            D3D12_RESOURCE_STATE_RENDER_TARGET, &clear,
                                            IID_PPV_ARGS(&target)),
          "render target");
    ComPtr<ID3D12DescriptorHeap> rtv_heap;
    D3D12_DESCRIPTOR_HEAP_DESC rh{};
    rh.NumDescriptors = 1;
    rh.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    check(g.device->CreateDescriptorHeap(&rh, IID_PPV_ARGS(&rtv_heap)), "rtv heap");
    const auto rtv = rtv_heap->GetCPUDescriptorHandleForHeapStart();
    g.device->CreateRenderTargetView(target.Get(), nullptr, rtv);
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
    UINT64 total = 0;
    g.device->GetCopyableFootprints(&rt, 0, 1, 0, &fp, nullptr, nullptr, &total);
    D3D12_HEAP_PROPERTIES rb{};
    rb.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC buf{};
    buf.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    buf.Width = total;
    buf.Height = 1;
    buf.DepthOrArraySize = 1;
    buf.MipLevels = 1;
    buf.SampleDesc.Count = 1;
    buf.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;
    check(g.device->CreateCommittedResource(&rb, D3D12_HEAP_FLAG_NONE, &buf,
                                            D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                            IID_PPV_ARGS(&readback)),
          "readback");

    gsg::tactical::BattleScreenOptions opt;
    opt.player_label = "MALI [MLI]";
    opt.army_strength = 0;
    for (const Scene& sc : k_scenes) {
      auto setup = gsg::tactical::make_sample_setup(sc.seed);
      setup.terrain = sc.terrain;
      gsg::tactical::BattleScreen screen(setup, opt);
      gsg::draw::Image img(k_width, k_height);
      stage(screen, img);

      // CPU reference.
      auto t = std::chrono::steady_clock::now();
      screen.render(img);
      const double cpu_ms =
          std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
      write_bmp(out_dir / (std::string(sc.name) + "_cpu.bmp"), img.bytes().data(), k_width,
                k_height, static_cast<std::size_t>(k_width) * 4);

      // DX12: the HUD on a transparent image, the 3D view recorded.
      screen.set_gpu_mode(true);
      screen.render(img);
      const auto& scene = screen.gpu_static_scene();
      const auto& frame = screen.gpu_frame();
      g.open();
      if (!battle_gpu.set_scene(g.device.Get(), g.list.Get(), scene)) {
        std::cerr << "set_scene failed: " << battle_gpu.last_error() << "\n";
        return 4;
      }
      g.submit_and_wait();
      battle_gpu.release_staging();

      t = std::chrono::steady_clock::now();
      g.open();
      battle_gpu.record(g.device.Get(), g.list.Get(), rtv, k_width, k_height, frame,
                        img.bytes().data(), 0);
      D3D12_RESOURCE_BARRIER b{};
      b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      b.Transition.pResource = target.Get();
      b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
      b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
      b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
      g.list->ResourceBarrier(1, &b);
      D3D12_TEXTURE_COPY_LOCATION dst{};
      dst.pResource = readback.Get();
      dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      dst.PlacedFootprint = fp;
      D3D12_TEXTURE_COPY_LOCATION src{};
      src.pResource = target.Get();
      src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      g.list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
      std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
      g.list->ResourceBarrier(1, &b);
      g.submit_and_wait();
      const double gpu_ms =
          std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();

      std::uint8_t* mapped = nullptr;
      check(readback->Map(0, nullptr, reinterpret_cast<void**>(&mapped)), "map readback");
      write_bmp(out_dir / (std::string(sc.name) + "_gpu.bmp"), mapped, k_width, k_height,
                fp.Footprint.RowPitch);
      readback->Unmap(0, nullptr);
      std::cerr << "[" << secs() << " s] " << sc.name << ": " << scene.vertices.size() / 3
                << " static triangles, " << frame.vertices.size() / 3 << " moving, "
                << frame.draws.size() << " draws; CPU " << cpu_ms << " ms, DX12 ("
                << (hardware ? "hardware" : "WARP") << ") " << gpu_ms << " ms\n";
    }
    return 0;
  } catch (const std::exception& e) {
    std::cerr << "gsg_battle_snapshot: " << e.what() << "\n";
    return 1;
  }
}
