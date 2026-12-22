#pragma once

// Battle scene as plain data for a GPU renderer (fix log item 23).
//
// The battle screen normally rasterizes its 3D view on the CPU. In GPU mode
// it records the same scene instead: the static ground and props once per
// map (GpuStaticScene), and each frame's moving meshes and ground overlays as
// a list of draws (GpuFrame). The host hands both to a GPU renderer, which
// draws the 3D view with real shadows and composites the HUD over it.
//
// Header only and free of platform types, so the DX12 renderer can include
// it without linking the battle library.

#include <cstdint>
#include <vector>

namespace gsg::tactical {

/// One corner of a triangle (vertices come in triangle-list order).
struct GpuVertex {
  float pos[3];
  float normal[3];
  float color[3];   ///< linear base colour before material detail
  float origin[3];  ///< object origin, so detail on moving parts stays put
  float face[3];    ///< unit geometric normal of the triangle (culling)
  std::uint32_t material;  ///< gfx::Mat value (the HLSL port uses the same numbers)
  std::uint32_t flags;     ///< bit 0: drawn from both sides
};
static_assert(sizeof(GpuVertex) == 68, "GpuVertex layout is shared with HLSL");

inline constexpr std::uint32_t k_gpu_two_sided = 1u;

enum class GpuPass : std::uint8_t {
  Lit,              ///< lit like the static scene
  LitOutlined,      ///< lit, lifted by `lift`, with a dark outline of `outline`
  Overlay,          ///< unlit, alpha blended (`alpha`), depth tested with `depth_bias`
  OverlayAdditive,  ///< unlit, added (`alpha`), depth tested with `depth_bias`
  GroundShadow,     ///< flat blob shadow of a mesh (the CPU path's unit shadows)
};

struct GpuDraw {
  GpuPass pass = GpuPass::Lit;
  std::uint32_t first = 0;  ///< first vertex in GpuFrame::vertices
  std::uint32_t count = 0;  ///< vertex count (multiple of 3)
  float alpha = 1.f;
  float depth_bias = 0.f;
  float lift = 1.f;
  float outline = 0.f;
};

/// Orthographic isometric view, same meaning as the CPU camera.
struct GpuView {
  float yaw = 0.f;
  float pitch = 0.f;
  float zoom = 1.f;  ///< pixels per world unit
  float target[3] = {0, 0, 0};
  int width = 0;
  int height = 0;
};

struct GpuLight {
  float to_sun[3] = {0, 1, 0};
  float sun[3] = {1, 1, 1};
  float sky[3] = {0, 0, 0};
  float bounce[3] = {0, 0, 0};
};

struct GpuStaticScene {
  /// Changes whenever the static geometry is rebuilt.
  std::uint64_t version = 0;
  /// Ground first, then props.
  std::vector<GpuVertex> vertices;
  /// First prop vertex: props (and moving meshes) cast shadows, ground does not.
  std::uint32_t caster_first = 0;
  float lo[3] = {0, 0, 0};  ///< scene bounds (shadow map coverage)
  float hi[3] = {0, 0, 0};
  /// Ground ambient occlusion, row-major, `ao_width * ao_height`, sampled at
  /// ((x - ao_origin.x) * ao_texels_per_unit, (z - ao_origin.z) * ...).
  int ao_width = 0;
  int ao_height = 0;
  float ao_texels_per_unit = 1.f;
  float ao_origin[3] = {0, 0, 0};
  std::vector<float> ao;
  GpuLight light;
  float background[3] = {0, 0, 0};  ///< linear colour behind the scene
};

struct GpuFrame {
  std::uint64_t static_version = 0;
  GpuView view;
  std::vector<GpuVertex> vertices;
  std::vector<GpuDraw> draws;
};

}  // namespace gsg::tactical
