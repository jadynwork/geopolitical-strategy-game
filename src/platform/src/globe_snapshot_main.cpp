// gsg_globe_snapshot: render the DX12 globe (real HLSL, real data) offscreen
// and save BMP files. Uses the WARP software adapter by default so it runs on
// CI machines without a GPU, which makes map changes reviewable as images.
//
//   gsg_globe_snapshot <out_dir> [--hardware] [--no-borders] [--player ISO]
//
// The "region view" frames also stage a war-room scene (Mali companies in
// Gao, a Niger company in contact, a selected company with a move order) and
// draw the company overlay, engagement card and command bar over the map,
// exactly as the game window composites them.

#include "map_render.hpp"
#include "state_overlays.hpp"
#include "region_view.hpp"

#include "gsg/borders/borders.hpp"
#include "gsg/borders/lookup.hpp"
#include "gsg/data/loader.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/warroom/demo.hpp"
#include "gsg/warroom/warroom.hpp"
#include "gsg/draw/image.hpp"
#include "gsg/globe/border_overlay.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/highlight.hpp"
#include "gsg/globe/map_view.hpp"
#include "gsg/globe/mesh.hpp"
#include "gsg/globe/shared_border.hpp"
#include "gsg/globe/solar.hpp"
#include "gsg/render/globe_gpu.hpp"
#include "gsg/terrain/synth.hpp"
#include "gsg/terrain/terrain.hpp"
#include "gsg/text/raster.hpp"

#include <dxgi1_6.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")

using Microsoft::WRL::ComPtr;

namespace {

struct View {
  const char* name;
  double lat;
  double lon;
  float altitude;
  bool region = false;  ///< Open the region view (states and provinces)
  bool companies = false;  // stage the war room over this view
  bool damage = false;     // sample war damage and tired companies (overlay check)
  bool crisis = false;     // Russia threatens Finland (the player)
};

// Globe views, then the region view across biomes.
constexpr View k_views[] = {
    {"01_globe_africa", 8.0, 10.0, 1.8f},
    {"02_globe_asia", 30.0, 85.0, 1.8f},
    {"03_continent_europe", 47.0, 12.0, 0.35f},
    {"04_himalaya_relief", 29.5, 85.0, 0.08f},
    {"05_country_mali", 16.0, -1.5, 0.12f},
    {"06_globe_zoom_limit", 16.2, -0.04, 0.03f},
    // Region view at state scale: every state or province is a region.
    {"07_region_usa_states", 38.5, -96.0, 0.2f, true},
    {"08_region_texas_states", 31.5, -98.5, 0.07f, true},
    {"09_region_ukraine_oblasts", 49.0, 33.0, 0.12f, true},
    // The same with companies: badges per state, routes state to state.
    {"08c_region_texas_companies", 31.5, -98.5, 0.07f, true, true},
    {"09c_region_ukraine_companies", 49.0, 33.0, 0.12f, true, true},
    {"29_region_ukraine_war_damage", 49.0, 33.0, 0.12f, true, false, true},
    // A crisis border, on the globe and in the region view.
    {"33_globe_crisis_border", 60.0, 27.0, 0.45f, false, false, false, true},
    {"34_region_crisis_border", 62.5, 29.5, 0.12f, true, false, false, true},
    // Small islands and coasts at mid zoom, outside any theater.
    {"30_coast_greek_islands", 37.2, 25.2, 0.05f, true},
    {"31_coast_caribbean", 18.3, -64.8, 0.03f, true},
    {"32_coast_denmark", 55.5, 11.0, 0.04f, true},
    {"10_region_gao", 16.27, -0.04, 0.f, true},
    {"11_region_gao_close", 16.27, -0.04, 0.0018f, true},
    {"12_region_kupyansk", 49.71, 37.62, 0.f, true},
    {"13_region_kupyansk_close", 49.71, 37.62, 0.0018f, true},
    {"14_region_kandahar", 31.6, 65.7, 0.f, true},
    {"15_region_alps", 46.5, 8.0, 0.f, true},
    {"16_region_amazon", -3.1, -60.0, 0.f, true},
    {"17_region_siberia", 66.5, 76.6, 0.f, true},
    {"18_region_marseille_coast", 43.28, 5.25, 0.f, true},
    {"19_region_nepal", 28.2, 84.0, 0.f, true},
    {"20_region_iowa", 42.0, -93.6, 0.f, true},
    {"21_region_gao_companies", 16.27, -0.04, 0.f, true, true},
    {"22_region_gao_companies_close", 16.27, -0.04, 0.0028f, true, true},
    // Companies across biomes: the scene is staged in whatever region the
    // view opens, with the owner as player and a neighbour as the enemy.
    {"23_region_kupyansk_companies", 49.71, 37.62, 0.f, true, true},
    {"24_region_kandahar_companies", 31.6, 65.7, 0.f, true, true},
    {"25_region_alps_companies", 46.5, 8.0, 0.f, true, true},
    {"26_region_amazon_companies", -3.1, -60.0, 0.f, true, true},
    {"27_region_iowa_companies", 42.0, -93.6, 0.f, true, true},
    {"28_region_nepal_companies", 28.2, 84.0, 0.f, true, true},
};

// geoBoundaries ADM1 id -> sim region id (roster/observed/region_members.csv).
std::unordered_map<std::string, std::string> load_adm1_to_sim(const std::string& path) {
  std::unordered_map<std::string, std::string> out;
  std::ifstream in(path);
  std::string line;
  std::getline(in, line);
  while (std::getline(in, line)) {
    const auto c1 = line.find(',');
    const auto c2 = line.find(',', c1 + 1);
    const auto c3 = line.find(',', c2 + 1);
    if (c1 == std::string::npos || c2 == std::string::npos || c3 == std::string::npos) continue;
    out[line.substr(c2 + 1, c3 - c2 - 1)] = line.substr(c1 + 1, c2 - c1 - 1);
  }
  return out;
}

constexpr int k_width = 1600;
constexpr int k_height = 900;

void check(HRESULT hr, const char* what) {
  if (FAILED(hr)) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), " (HRESULT 0x%08lX)",
                  static_cast<unsigned long>(static_cast<ULONG>(hr)));
    throw std::runtime_error(std::string(what) + buf);
  }
}

void write_bmp(const std::filesystem::path& path, const std::uint8_t* rgba,
               int w, int h, std::size_t pitch) {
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
  std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(out.data()),
                                               static_cast<std::streamsize>(out.size()));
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
  check(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0,
                          IID_PPV_ARGS(&g.device)),
        "D3D12 device");
  D3D12_COMMAND_QUEUE_DESC q{};
  q.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
  check(g.device->CreateCommandQueue(&q, IID_PPV_ARGS(&g.queue)), "queue");
  check(g.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                         IID_PPV_ARGS(&g.alloc)),
        "allocator");
  check(g.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                    g.alloc.Get(), nullptr,
                                    IID_PPV_ARGS(&g.list)),
        "command list");
  check(g.list->Close(), "initial close");
  check(g.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g.fence)),
        "fence");
  g.event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  return g;
}

gsg::globe::LatLonRing ring_to_latlon(const gsg::borders::Ring& ring) {
  gsg::globe::LatLonRing out;
  for (const auto& p : ring.points) {
    out.points.push_back({static_cast<float>(p.lat), static_cast<float>(p.lon)});
  }
  return out;
}

void border_lines(const gsg::globe::BorderGeometry& geom,
                  std::vector<gsg::render::GlobeGpuVertex>& verts,
                  std::vector<std::uint32_t>& indices) {
  // Same construction as the game window (globe_scene.cpp).
  constexpr float k_max_chord = 0.02f;
  for (const auto& ring : geom.rings) {
    for (std::size_t i = 0; i + 1 < ring.size(); ++i) {
      const auto a = gsg::globe::normalize(ring[i]);
      const auto b = gsg::globe::normalize(ring[i + 1]);
      const int steps = std::max(
          1, static_cast<int>(std::ceil(gsg::globe::length(b - a) / k_max_chord)));
      auto prev = a;
      for (int s = 1; s <= steps; ++s) {
        const float t = static_cast<float>(s) / steps;
        const auto cur = gsg::globe::normalize(a * (1.f - t) + b * t);
        const auto i0 = static_cast<std::uint32_t>(verts.size());
        verts.push_back({prev.x, prev.y, prev.z, cur.x, cur.y, cur.z});
        verts.push_back({cur.x, cur.y, cur.z, prev.x, prev.y, prev.z});
        indices.push_back(i0);
        indices.push_back(i0 + 1);
        prev = cur;
      }
    }
  }
}

void hl_to_gpu(const gsg::globe::HighlightMesh& mesh,
               std::vector<gsg::render::GlobeGpuVertex>& verts,
               std::vector<std::uint32_t>& indices) {
  verts.clear();
  for (const auto& p : mesh.positions) {
    verts.push_back({p.x, p.y, p.z, p.x, p.y, p.z});
  }
  indices = mesh.indices;
}

}  // namespace

int main(int argc, char** argv) {
  try {
    std::filesystem::path out_dir = argc > 1 ? argv[1] : "snapshots";
    bool hardware = false;
    bool borders = true;
    std::string player = "MLI";
    for (int i = 2; i < argc; ++i) {
      const std::string a = argv[i];
      if (a == "--hardware") hardware = true;
      if (a == "--no-borders") borders = false;
      if (a == "--player" && i + 1 < argc) player = argv[++i];
    }
    std::filesystem::create_directories(out_dir);
    const auto t0 = std::chrono::steady_clock::now();
    auto log = [&](const std::string& s) {
      std::cerr << "[" << std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()
                << " s] " << s << "\n";
    };

    (void)gsg::text::load_font_file(GSG_UI_FONT_PATH);
    (void)gsg::text::load_face_file(gsg::text::Face::Mono, GSG_MONO_FONT_PATH);
    (void)gsg::text::load_face_file(gsg::text::Face::MonoBold, GSG_MONO_BOLD_FONT_PATH);
    gsg::terrain::TerrainSet terrain;
    std::string err;
    if (!terrain.load(GSG_TERRAIN_DIR, err)) {
      std::cerr << "terrain: " << err << "\n";
      return 2;
    }
    log("terrain loaded, theaters: " + std::to_string(terrain.theaters().size()));
    gsg::terrain::FeatureSet features;
    if (!features.load(std::string(GSG_TERRAIN_DIR) + "/world/features.bin", err)) {
      std::cerr << "features: " << err << "\n";
    }
    gsg::app::scatter_real_theater_props(terrain, &features);
    // Border data once: admin areas for coasts, outlines, war room.
    const auto border_data = gsg::borders::load_manifest(GSG_BORDERS_MANIFEST);
    gsg::terrain::AdminSet admin;
    gsg::app::build_admin_set(border_data, admin);
    log("admin areas: " + std::to_string(admin.size()));
    gsg::app::TheaterStream stream(terrain, &features);
    stream.set_admin(&admin);
    gsg::app::LandPatchStream land(terrain);
    land.set_admin(&admin);

    Gpu g = make_gpu(hardware);
    gsg::render::GlobeGpu globe;
    if (!globe.try_init(g.device.Get())) {
      std::cerr << "GlobeGpu init failed: " << globe.last_error() << "\n";
      return 3;
    }
    globe.resize(g.device.Get(), k_width, k_height);
    log("pipelines built");

    // Render target + readback.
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
                                            D3D12_RESOURCE_STATE_RENDER_TARGET,
                                            &clear, IID_PPV_ARGS(&target)),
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

    // Static uploads: sphere, patch grid, world textures, borders, player.
    g.open();
    {
      const auto mesh = gsg::globe::make_uv_sphere(gsg::app::k_terrain_sphere_lat,
                                                   gsg::app::k_terrain_sphere_lon, 1.f);
      std::vector<gsg::render::GlobeGpuVertex> v;
      for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const auto& p = mesh.positions[i];
        const auto& n = mesh.normals[i];
        v.push_back({p.x, p.y, p.z, n.x, n.y, n.z});
      }
      globe.set_sphere(g.device.Get(), g.list.Get(), g.queue.Get(), v, mesh.indices);
      globe.set_patch_grid(g.device.Get(), g.list.Get(), g.queue.Get(),
                           gsg::app::k_terrain_patch_cells);
      const auto& wc = terrain.world_color();
      const auto& wt = terrain.world_terrain();
      const auto wcm = gsg::app::texture_mips(wc);
      const auto wtm = gsg::app::texture_mips(wt);
      if (!globe.set_texture(g.device.Get(), g.list.Get(),
                             gsg::render::GlobeTextureSlot::WorldColor,
                             gsg::app::dxgi_format(wc.format), wc.width, wc.height, wcm) ||
          !globe.set_texture(g.device.Get(), g.list.Get(),
                             gsg::render::GlobeTextureSlot::WorldTerrain,
                             gsg::app::dxgi_format(wt.format), wt.width, wt.height, wtm)) {
        std::cerr << "world texture upload failed: " << globe.last_error() << "\n";
        return 4;
      }
    }
    g.submit_and_wait();
    globe.release_staging();
    log("world uploaded");

    if (borders) {
      const auto& dataset = border_data;
      std::vector<gsg::globe::LatLonRing> rings;
      for (const auto& c : dataset.countries) {
        for (const auto& r : c.rings) rings.push_back(ring_to_latlon(r));
      }
      const auto geom = gsg::globe::build_border_geometry(rings, 1.f);
      std::vector<gsg::render::GlobeGpuVertex> v;
      std::vector<std::uint32_t> idx;
      border_lines(geom, v, idx);
      std::vector<gsg::globe::LatLonRing> player_rings;
      if (const auto* c = gsg::borders::find_country(dataset, player)) {
        for (const auto& r : c->rings) player_rings.push_back(ring_to_latlon(r));
      }
      const auto hl = gsg::globe::build_selection_highlight(
          player_rings, gsg::globe::country_highlight_style());
      g.open();
      globe.set_border_lines(g.device.Get(), g.list.Get(), g.queue.Get(), v, idx);
      if (!hl.fill.indices.empty()) {
        hl_to_gpu(hl.fill, v, idx);
        globe.set_player_fill(g.device.Get(), g.list.Get(), g.queue.Get(), v, idx);
      }
      if (!hl.edges.empty()) {
        std::vector<gsg::render::GlobeGpuColorVertex> lines;
        gsg::app::build_thick_lines(hl.edges, lines, idx);
        globe.set_player_hl_lines(g.device.Get(), g.list.Get(), g.queue.Get(), lines, idx);
      }
      g.submit_and_wait();
      globe.release_staging();
      log("borders + player highlight uploaded");
    }

    // War-room scenes for the region-view frames: world data loaded once,
    // a fresh simulation staged per view.
    const std::string world_dir = GSG_DEFAULT_WORLD_DIR;
    const auto loaded_world =
        gsg::data::load_world(world_dir + "/countries.gsd", world_dir + "/regions.gsd");
    const auto region_map = gsg::load_region_map(world_dir + "/region_geo.csv");
    const auto& war_dataset = border_data;
    const gsg::borders::BorderIndex war_index(war_dataset);
    const auto to_sim = load_adm1_to_sim(world_dir + "/observed/region_members.csv");
    auto region_at = [&](double lat, double lon) -> std::string {
      const auto place = war_index.query(lat, lon);
      if (!place.has_region) return {};
      if (const auto it = to_sim.find(place.region_id); it != to_sim.end()) return it->second;
      return place.region_id;
    };
    // State names and state lines for the region view.
    std::vector<gsg::app::StateLabel> state_labels;
    if (loaded_world.ok() && region_map) {
      for (const auto& r : loaded_world.world->regions) {
        if (const auto* geo = region_map->find(r.id)) {
          state_labels.push_back({r.id, r.name, geo->lat, geo->lon, geo->area_km2});
        }
      }
    }
    log(std::to_string(state_labels.size()) + " state labels");
    auto stage = [&](double lat, double lon, std::unique_ptr<gsg::Simulation>& sim,
                     std::string& war_reg, gsg::warroom::DemoScene& demo) {
      sim.reset();
      demo = {};
      war_reg = region_at(lat, lon);
      if (!loaded_world.ok() || war_reg.empty()) return;
      sim = std::make_unique<gsg::Simulation>();
      sim->load_world_data(*loaded_world.world);
      auto& world = sim->world();
      world.forces().set_map(region_map);
      world.forces().set_auto_resolve_player(false);
      gsg::seed_starting_forces(world);
      std::string owner;
      for (const auto& r : world.regions()) {
        if (r.id == war_reg) owner = r.country;
      }
      // Enemy: the owner of a neighbouring region in another country.
      std::string enemy;
      if (const auto* geo = region_map->find(war_reg)) {
        for (const auto n : geo->neighbors) {
          for (const auto& r : world.regions()) {
            if (r.id == region_map->regions[n].id && r.country != owner) enemy = r.country;
          }
          if (!enemy.empty()) break;
        }
      }
      if (enemy.empty()) enemy = owner == "RUS" ? "UKR" : "RUS";
      demo = gsg::warroom::stage_demo_scene(*sim, owner, enemy, war_reg);
      log("war room staged in " + war_reg + " (" + owner + " vs " + enemy + ")" +
          (demo.ok ? "" : (": " + demo.error)));
    };
    std::unique_ptr<gsg::Simulation> sim;
    std::string war_region;
    gsg::warroom::DemoScene demo;

    // State outlines by sim region, for sample damage and crisis borders.
    gsg::globe::SharedBorders::Outlines outlines;
    for (const auto& country : border_data.countries) {
      for (const auto& r : country.regions) {
        const auto it = to_sim.find(r.id);
        auto& dest = outlines[it == to_sim.end() ? r.id : it->second];
        for (const auto& ring : r.rings) dest.push_back(ring_to_latlon(ring));
      }
    }
    gsg::globe::SharedBorders shared_borders(outlines);

    std::string uploaded;
    for (const View& view : k_views) {
      gsg::globe::OrbitCamera camera;
      const auto dir = gsg::globe::lat_lon_to_unit(view.lat, view.lon);
      camera.pitch_radians = std::asin(std::clamp(dir.y, -1.f, 1.f));
      camera.yaw_radians = std::atan2(dir.x, dir.z);
      camera.distance = 1.f + view.altitude;
      gsg::app::RegionView region;
      if (view.region && view.altitude <= 0.f) {
        // Close view of the theater under the point, framed like the
        // old fixed region view: a little south of the plate centre so the
        // tilted camera sees the whole plate.
        double clat = view.lat;
        double clon = view.lon;
        double span = 0.288;
        bool placed = false;
        for (const auto& t : terrain.theaters()) {
          if (t.contains(view.lat, view.lon)) {
            clat = t.center.lat;
            clon = t.center.lon;
            span = (t.north - t.south) * 2.0 / 3.0;
            placed = true;
            break;
          }
        }
        if (!placed) {
          const auto cell = gsg::terrain::theater_cell(view.lat, view.lon);
          clat = cell.center.lat;
          clon = cell.center.lon;
          span = (cell.north - cell.south) * 2.0 / 3.0;
        }
        gsg::app::focus_camera(camera, clat - span * 0.1, clon);
        camera.distance = camera.surface_radius + 0.0045f;
      }
      gsg::app::prepare_map_camera(camera, &terrain);
      region.update(camera);

      const auto* theater = region.active() ? stream.update(camera, true) : nullptr;
      region.set_theater(theater);
      if (theater && theater->id != uploaded) {
        g.open();
        const auto cm = gsg::app::texture_mips(theater->color);
        const auto hm = gsg::app::texture_mips(theater->height);
        (void)globe.set_texture(g.device.Get(), g.list.Get(),
                                gsg::render::GlobeTextureSlot::TheaterColor,
                                gsg::app::dxgi_format(theater->color.format),
                                theater->color.width, theater->color.height, cm);
        (void)globe.set_texture(g.device.Get(), g.list.Get(),
                                gsg::render::GlobeTextureSlot::TheaterHeight,
                                gsg::app::dxgi_format(theater->height.format),
                                theater->height.width, theater->height.height, hm);
        std::uint32_t buildings = 0;
        const auto props = gsg::app::prop_instances(*theater, buildings);
        globe.set_props(g.device.Get(), g.list.Get(), g.queue.Get(), props, buildings);
        log("props: " + std::to_string(buildings) + " buildings, " +
            std::to_string(props.size() - buildings) + " trees" +
            (globe.last_error().empty() ? std::string() : " (" + globe.last_error() + ")"));
        g.submit_and_wait();
        globe.release_staging();
        uploaded = theater->id;
        log(std::string("theater uploaded: ") + theater->id);
      }

      gsg::render::GlobeGpuConstants c{};
      const float aspect = static_cast<float>(k_width) / k_height;
      const auto vp = camera.view_projection_matrix(aspect);
      std::memcpy(c.view_proj, vp.m, sizeof(c.view_proj));
      const auto eye = camera.eye_position();
      c.eye[0] = eye.x;
      c.eye[1] = eye.y;
      c.eye[2] = eye.z;
      c.radius_sq = 1.f;
      const auto light = gsg::globe::solar_earth_light_direction();
      c.light_dir[0] = light.x;
      c.light_dir[1] = light.y;
      c.light_dir[2] = light.z;
      gsg::app::apply_map_constants(c, camera, &terrain, theater);
      if (const auto* lp = land.update(camera, true)) {
        g.open();
        (void)globe.set_texture(g.device.Get(), g.list.Get(),
                                gsg::render::GlobeTextureSlot::LandPatch,
                                DXGI_FORMAT_R8G8B8A8_UNORM, lp->size, lp->size,
                                gsg::app::land_patch_mips(*lp));
        std::vector<gsg::render::GlobeGpuColorVertex> sv;
        std::vector<std::uint32_t> si;
        gsg::app::build_state_lines(*lp, sv, si);
        globe.set_state_lines(g.device.Get(), g.list.Get(), g.queue.Get(), sv, si);
        g.submit_and_wait();
        globe.release_staging();
        log("land patch uploaded");
      }
      land.apply(c, camera);
      c.state_lines_alpha = region.active() && c.land_on ? 1.f : 0.f;
      c.region_mode = region.active();

      g.open();
      g.list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
      globe.record(g.list.Get(), rtv, k_width, k_height, c, false, true);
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
      src.SubresourceIndex = 0;
      g.list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
      std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
      g.list->ResourceBarrier(1, &b);
      g.submit_and_wait();

      std::uint8_t* mapped = nullptr;
      check(readback->Map(0, nullptr, reinterpret_cast<void**>(&mapped)), "map readback");
      // Composite the HUD (state names, title) like the game does.
      gsg::draw::Image hud(k_width, k_height);
      for (int y = 0; y < k_height; ++y) {
        std::memcpy(hud.bytes().data() + static_cast<std::size_t>(y) * k_width * 4,
                    mapped + static_cast<std::size_t>(y) * fp.Footprint.RowPitch,
                    static_cast<std::size_t>(k_width) * 4);
      }
      readback->Unmap(0, nullptr);
      if (view.damage) {
        // Made-up damage on every state in sight, worse toward the east.
        std::vector<gsg::app::StateOverlay> marks;
        for (const auto& s : state_labels) {
          if (std::abs(s.lat - view.lat) > 5.0 || std::abs(s.lon - view.lon) > 8.0) continue;
          const double damage = std::clamp((s.lon - 31.0) / 9.0, 0.0, 0.9);
          const auto it = outlines.find(s.id);
          marks.push_back({s.lat, s.lon, s.area_km2, damage, marks.size() % 4 == 0 ? 2 : 0,
                           it == outlines.end() ? nullptr : &it->second});
        }
        gsg::app::draw_state_overlays(hud, camera, marks, c.sector_alpha);
      }
      if (region.active()) {
        gsg::app::draw_state_labels(hud, camera, terrain, state_labels, {}, c.sector_alpha);
        const auto place = war_index.query(region.center_lat(), region.center_lon());
        if (place.found) {
          region.set_place(place.region_name.empty() ? place.country_name
                                                     : place.region_name + ", " + place.country_name);
        }
      }
      region.draw_overlay(hud);
      if (view.crisis && loaded_world.ok()) {
        gsg::Simulation calm;
        calm.load_world_data(*loaded_world.world);
        auto& world = calm.world();
        world.forces().set_map(region_map);
        world.set_player_country("FIN");
        world.forces().crises().push_back({1, "RUS", "FIN", gsg::WarReason::BorderHostility, 0,
                                           gsg::ForcesParams::k_crisis_days, 1.0});
        gsg::warroom::MapProjector mp;
        mp.project = [&](double la, double lo, float& x, float& y) {
          return gsg::globe::project_lat_lon(camera, k_width, k_height, la, lo, x, y,
                                             [&terrain](double a, double b, float ex) {
                                               return terrain.displacement_units(a, b, ex);
                                             });
        };
        mp.detail = gsg::globe::map_detail(camera);
        mp.region_view = region.active();
        const bool coarse = gsg::globe::map_altitude(camera) > gsg::globe::k_coarse_border_altitude;
        mp.shared_border = [&, coarse](const std::string& a, const std::string& b) {
          return gsg::globe::to_lat_lon_pairs(shared_borders.between(a, b, coarse));
        };
        gsg::warroom::WarRoom room;
        room.paint_map(hud, world, mp, 0.3f);
      }
      if (view.companies) {
        stage(view.lat, view.lon, sim, war_region, demo);
      }
      if (view.companies && sim && demo.ok) {
        const gsg::globe::SurfaceHeightFn height_fn = [&terrain](double la, double lo, float ex) {
          return terrain.displacement_units(la, lo, ex);
        };
        gsg::warroom::MapProjector mp;
        mp.project = [&](double la, double lo, float& x, float& y) {
          return gsg::globe::project_lat_lon(camera, k_width, k_height, la, lo, x, y, height_fn);
        };
        mp.detail = gsg::globe::map_detail(camera);
        // Companies stand on their states, as in the game's region view.
        mp.region_view = region.active();
        // Contested state outline (a front), from the border data.
        mp.region_outline = [&](const std::string& id) {
          std::vector<std::vector<gsg::tacmap::Pt>> rings;
          for (const auto& country : war_dataset.countries) {
            for (const auto& r : country.regions) {
              const auto it = to_sim.find(r.id);
              if ((it == to_sim.end() ? r.id : it->second) != id) continue;
              for (const auto& ring : r.rings) {
                const std::size_t n = ring.points.size();
                const std::size_t step = std::max<std::size_t>(1, n / 240);
                std::vector<gsg::tacmap::Pt> pts;
                bool ok = n >= 3;
                for (std::size_t i = 0; i < n && ok; i += step) {
                  // Off-screen points still count (a big state runs past
                  // the edges); only points past the horizon drop the ring.
                  float x = std::numeric_limits<float>::quiet_NaN();
                  float y = x;
                  (void)gsg::globe::project_lat_lon(camera, k_width, k_height, ring.points[i].lat,
                                                    ring.points[i].lon, x, y, height_fn);
                  ok = std::isfinite(x) && std::isfinite(y) && std::fabs(x) < 4.f * k_width &&
                       std::fabs(y) < 4.f * k_height;
                  pts.push_back({x, y});
                }
                if (ok && pts.size() >= 3) rings.push_back(std::move(pts));
              }
            }
          }
          return rings;
        };
        // As in the game: up close, a state's companies gather near the
        // middle of the view when its centre is off screen.
        if (region.active()) {
          const double flat = region.center_lat();
          const double flon = region.center_lon();
          const std::string fregion = region_at(flat, flon);
          const double cell =
              std::max(0.02, static_cast<double>(gsg::globe::map_altitude(camera)) * 57.2958 * 0.5);
          mp.anchor = [&, flat, flon, fregion, cell](const std::string& id, double& la, double& lo) {
            float x = 0.f;
            float y = 0.f;
            if (gsg::globe::project_lat_lon(camera, k_width, k_height, la, lo, x, y, height_fn) &&
                x > 0.1f * k_width && x < 0.9f * k_width && y > 0.15f * k_height &&
                y < 0.9f * k_height) {
              return false;
            }
            if (id.empty() || id != fregion) return false;
            la = (std::floor(flat / cell) + 0.5) * cell;
            lo = (std::floor(flon / cell) + 0.5) * cell;
            return true;
          };
        }
        gsg::warroom::WarRoom room;
        room.set_manual_available(true);
        room.select_company(demo.selected);
        // First pass lays out the panels so badges keep clear of them.
        gsg::draw::Image scratch = hud;
        room.paint(scratch, sim->world(), mp, 0.3f);
        room.paint(hud, sim->world(), mp, 0.3f);
      }
      const auto path = out_dir / (std::string(view.name) + ".bmp");
      write_bmp(path, hud.bytes().data(), k_width, k_height,
                static_cast<std::size_t>(k_width) * 4);
      char info[200];
      std::snprintf(info, sizeof(info), "%s: detail %.2f tilt %.1f deg alt %.4f",
                    path.string().c_str(), gsg::globe::map_detail(camera),
                    camera.tilt_radians * 57.2958f, gsg::globe::map_altitude(camera));
      log(info);
    }
    return 0;
  } catch (const std::exception& e) {
    std::cerr << "snapshot failed: " << e.what() << "\n";
    return 1;
  }
}
