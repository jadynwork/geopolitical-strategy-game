#pragma once

// The playable battle screen: the battlefield, both sides' strength, the squad,
// the order bar and the result card. Platform-agnostic: the host feeds input
// and presents the image. Text is in the UI face (gsg::text::load_font_file).

#include "gsg/draw/image.hpp"
#include "gsg/tactical/engagement.hpp"
#include "gsg/tactical/gpu_frame.hpp"

#include <memory>
#include <string>

namespace gsg::tactical {

struct BattleInput {
  int mouse_x = 0;
  int mouse_y = 0;
  bool click = false;       ///< left click released without dragging
  bool dragging = false;    ///< left button held and moved (pans the map)
  float drag_dx = 0.f;
  float drag_dy = 0.f;
  float wheel = 0.f;        ///< + zoom in
  /// Keys pressed this frame: letters (upper case), digits, '\t' (next unit),
  /// '\r' (end turn), 27 (escape).
  std::string keys;
};

class BattleScreen {
public:
  explicit BattleScreen(const EngagementSetup& setup);
  ~BattleScreen();
  BattleScreen(const BattleScreen&) = delete;
  BattleScreen& operator=(const BattleScreen&) = delete;

  /// Apply input and advance animations by `dt` seconds.
  void update(const BattleInput& input, double dt);
  /// Draw the whole screen into `out` (its size is the view size).
  void render(gsg::draw::Image& out);
  /// True while something animates (the host should keep presenting frames).
  [[nodiscard]] bool animating() const;
  /// The player closed the result panel: hand `result()` back to strategy.
  [[nodiscard]] bool done() const;
  [[nodiscard]] EngagementResult result() const;

  /// Test hooks: select a squad member and hover a spot as if the mouse
  /// were over it (used for screenshots).
  void debug_select(int roster_slot);
  void debug_hover(float x, float y);
  void debug_center_on_squad();
  /// Hover the best cover the selected unit can reach and still act.
  void debug_hover_cover();

  /// GPU mode (fix log item 23). render() then draws only the HUD, on a
  /// transparent image with premultiplied alpha, and records the 3D view for
  /// a GPU renderer: the static scene once per map, the moving parts and
  /// ground overlays each frame. Off by default (the CPU draws everything).
  void set_gpu_mode(bool on);
  [[nodiscard]] bool gpu_mode() const;
  [[nodiscard]] const GpuStaticScene& gpu_static_scene();
  /// The frame recorded by the last render().
  [[nodiscard]] const GpuFrame& gpu_frame() const;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace gsg::tactical
