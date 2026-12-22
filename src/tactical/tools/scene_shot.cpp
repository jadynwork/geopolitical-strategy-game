// Dev tool: render the battlefield with units to a PPM (no HUD).
#include "gsg/draw/ppm.hpp"
#include "gsg/tactical/battle.hpp"
#include "../src/scene.hpp"
#include <chrono>
#include <cmath>
#include <cstdio>
using namespace gsg::tactical;
using namespace gsg::tactical::gfx;
int main(int argc, char** argv) {
  const char* out = argc > 1 ? argv[1] : "scene.ppm";
  auto setup = make_sample_setup(7);
  Battle b{setup};
  BattleRenderer r;
  auto t0 = std::chrono::steady_clock::now();
  r.set_map(b.map(), setup.seed);
  auto t1 = std::chrono::steady_clock::now();
  r.camera.yaw = argc > 2 ? std::atof(argv[2]) : -0.62f;
  r.camera.pitch = argc > 3 ? std::atof(argv[3]) : 0.68f;
  r.camera.zoom = argc > 4 ? std::atof(argv[4]) : 64.f;
  r.camera.target = {11.f, 0.f, 19.f};
  const int W = 1600, H = 900;
  r.begin_frame(W, H);
  auto t2 = std::chrono::steady_clock::now();
  Mesh units;
  for (auto& u : b.units()) {
    Mesh m;
    if (u.is_vehicle()) {
      VehicleLook look;
      look.kind = u.side == Side::Enemy || u.group == "ALLIED TECHNICAL" ? VehicleKind::Pickup : VehicleKind::Btr;
      look.insurgent = u.side == Side::Enemy;
      build_vehicle(m, look);
    } else {
      SoldierLook look;
      look.militia = u.militia;
      look.role = u.role;
      look.seed = static_cast<std::uint32_t>(u.id * 13 + 5);
      SoldierPose pose;
      pose.crouch = b.best_cover_at(u.pos) != Cover::None ? 1.f : 0.f;
      build_soldier(m, look, pose);
    }
    Xf xf; xf.pos = {u.pos.x, 0.f, u.pos.y};
    xf.yaw = u.side == Side::Enemy ? 2.4f : -0.8f;
    units.append(m, xf);
  }
  r.draw_shadow(units);
  r.draw_lit(units);
  auto t3 = std::chrono::steady_clock::now();
  gsg::draw::Image img(W, H);
  r.resolve(img);
  if (!gsg::draw::write_ppm(img, out)) {
    return 1;
  }
  std::printf("build %.0f ms static %.0f ms dyn %.0f ms tris %zu+%zu\n",
    std::chrono::duration<double,std::milli>(t1-t0).count(), r.last_static_ms(),
    std::chrono::duration<double,std::milli>(t3-t2).count(), r.scene().ground.tris.size(), r.scene().props.tris.size());
}
