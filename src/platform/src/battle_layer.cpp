// The tactical battle layer: while a battle is open it owns input and the
// whole frame (fix log item 27, split out of blank_main.cpp).
#include "game_app.hpp"

using namespace gsg::game;

namespace gsg::app {

float GameApp::war_time() const {
  return std::chrono::duration<float>(std::chrono::steady_clock::now() -
                                      app_start)
      .count();
}

void GameApp::enable_battle_gpu(gsg::tactical::BattleScreen& b) {
  if (!battle_gpu_tried) {
    battle_gpu_tried = true;
    const char* force_cpu = std::getenv("GSG_BATTLE_CPU");
    if (force_cpu != nullptr && force_cpu[0] == '1') {
      battle_gpu_ok = false;
      std::cerr << "Battle view: CPU renderer (GSG_BATTLE_CPU=1)\n";
    } else {
      battle_gpu_ok = renderer.try_init_battle_gpu();
      if (!battle_gpu_ok) {
        std::cerr << "Battle view: CPU renderer, DX12 pipeline failed: "
                  << renderer.battle_gpu_error() << '\n';
      }
    }
  }
  b.set_gpu_mode(battle_gpu_ok);
}

void GameApp::update_battle(const KeyFrame& keys, const PointerFrame& pointer, double dt) {
  gsg::tactical::BattleInput bin;
  bin.mouse_x = pointer.x;
  bin.mouse_y = pointer.y;
  bin.click = pointer.click;
  bin.dragging = pointer.dragging;
  bin.drag_dx = pointer.dragging ? pointer.dx : 0.f;
  bin.drag_dy = pointer.dragging ? pointer.dy : 0.f;
  bin.wheel = pointer.wheel_delta;
  bin.keys = keys.pressed;
  battle->update(bin, dt);
  if (battle->done()) {
    last_battle_result = battle->result();
    const auto& r = *last_battle_result;
    std::cerr << "Battle " << r.engagement_id << " over after " << r.turns
              << " turns: attacker " << r.attacker_killed << " KIA / "
              << r.attacker_wounded << " WIA, defender " << r.defender_killed
              << " KIA / " << r.defender_wounded << " WIA, territory "
              << r.territory_secured01 << '\n';
    battle.reset();
    // A company engagement: the result goes back to the strategic map.
    if (battle_engagement != 0 &&
        r.engagement_id == std::to_string(battle_engagement)) {
      (void)gsg::resolve_engagement(sim.world(), battle_engagement,
                                    to_outcome(r));
    }
    battle_engagement = 0;
    dirty = true;
    borders_need_refresh = true;
    last_tick = clock::now();
    return;
  }
  if (!window.is_minimized()) {
    battle->render(framebuffer);
    bool presented = false;
    if (battle->gpu_mode()) {
      try {
        renderer.present_battle(battle->gpu_static_scene(), battle->gpu_frame(),
                                framebuffer.bytes().data(), framebuffer.width(),
                                framebuffer.height());
        presented = true;
      } catch (const std::exception& e) {
        std::cerr << "Battle view: DX12 failed (" << e.what()
                  << "), back to the CPU renderer\n";
        battle_gpu_ok = false;
        battle->set_gpu_mode(false);
        battle->render(framebuffer);
      }
    }
    if (!presented) {
      renderer.present_rgba(framebuffer.bytes().data(), framebuffer.width(),
                            framebuffer.height());
    }
  }
  return;
}

}  // namespace gsg::app
