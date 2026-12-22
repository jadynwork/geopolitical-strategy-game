#pragma once

// The playable battle screen: isometric battlefield, squad roster, action
// bar, strategic feedback, and the result panel. Platform-agnostic: the host
// feeds input and presents the image.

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

struct BattleScreenOptions {
  /// Shown in the top bar, e.g. "AFGHANISTAN [AFG]".
  std::string player_label = "PLAYER";
  /// Game title text at the top-left.
  std::string build_label = "GEOPOLITICAL STRATEGY GAME // BUILD 1.1";
  /// The player's national army strength (sim points), for the "-x% Army
  /// Strength" line. 0 shows losses against the company instead.
  double army_strength = 0.0;
  /// National army strength the sim removes per soldier killed
  /// (ForcesParams::k_strength_per_soldier). 0 shows losses against the
  /// company instead.
  double strength_per_soldier = 0.0;
};

/// Load the monospaced faces the battle screen draws with: gsg::text's Mono
/// and MonoBold, shared with the rest of the game. The game loads those
/// itself; standalone tools call this. Without them the screen falls back to
/// the UI face.
bool load_battle_fonts(const char* regular_ttf, const char* bold_ttf);

class BattleScreen {
public:
  explicit BattleScreen(const EngagementSetup& setup,
                        BattleScreenOptions options = {});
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
  /// Spawn some cosmetic firefight tracers frozen mid-flight.
  void debug_ambient(int bursts);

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
