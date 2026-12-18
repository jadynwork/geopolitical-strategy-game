#pragma once

// Battlefield scene: static geometry (ground, buildings, props, outskirts),
// lighting, and a cached renderer that pans by copying from an oversized
// pre-rendered static layer and draws moving things on top each frame.

#include "gsg/tactical/battle.hpp"
#include "models.hpp"
#include "raster.hpp"

#include <cstdint>

namespace gsg::tactical::gfx {

/// Margin of world beyond the battle map that is drawn (town outskirts).
inline constexpr int k_outskirts = 8;

struct StaticScene {
  Mesh ground;
  Mesh props;
  Light light;
  ShadowMap shadow;
  AoField ao;
  V3 lo, hi;

  void build(const BattleMap& map, std::uint64_t seed);
};

class BattleRenderer {
public:
  void set_map(const BattleMap& map, std::uint64_t seed);
  /// Rebuild static geometry (cover destroyed by a grenade, etc.).
  void rebuild(const BattleMap& map);
  [[nodiscard]] const StaticScene& scene() const { return scene_; }

  /// The view camera. Change target/zoom/yaw freely; the cache follows.
  Camera camera;

  /// Prepare the frame target for a w x h view (copies the static layer).
  void begin_frame(int w, int h);
  /// Camera matching the current frame (integer-aligned to the cache).
  [[nodiscard]] const Camera& frame_camera() const { return frame_cam_; }
  [[nodiscard]] RenderTarget& frame() { return frame_; }

  void draw_lit(const Mesh& mesh);
  /// Draw units lit, then lift them a little and trace a thin dark outline
  /// around what was drawn, so figures read against busy ground.
  void draw_lit_outlined(const Mesh& mesh, float lift = 1.12f, float outline = 0.55f);
  void draw_shadow(const Mesh& mesh, float strength = 0.42f);
  void draw_overlay(const Mesh& mesh, float alpha, bool additive,
                    float bias = 0.03f);
  void resolve(gsg::draw::Image& out);

  /// Milliseconds the last static (re)render took.
  [[nodiscard]] double last_static_ms() const { return static_ms_; }

private:
  void render_static(int w, int h);

  StaticScene scene_;
  std::uint64_t seed_ = 1;
  RenderTarget cache_;
  Camera cache_cam_;
  bool cache_valid_ = false;
  int margin_ = 360;
  RenderTarget frame_;
  std::vector<float> outline_depth_;
  std::vector<std::uint8_t> outline_mask_;
  Camera frame_cam_;
  double static_ms_ = 0.0;
};

}  // namespace gsg::tactical::gfx
