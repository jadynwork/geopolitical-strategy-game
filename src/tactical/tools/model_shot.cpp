// Dev tool: contact sheet of the battle models, to check them up close.
//   gsg_tactical_model_shot out.ppm soldiers|far|poses|militia|vehicles [zoom] [yaw]
#include "gsg/draw/ppm.hpp"
#include "../src/models.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace gsg::tactical;
using namespace gsg::tactical::gfx;

int main(int argc, char** argv) {
  const char* out = argc > 1 ? argv[1] : "models.ppm";
  const std::string what = argc > 2 ? argv[2] : "soldiers";
  const float zoom = argc > 3 ? static_cast<float>(std::atof(argv[3])) : 260.f;
  const float yaw = argc > 4 ? static_cast<float>(std::atof(argv[4])) : 0.9f;
  const UnitRole roles[] = {UnitRole::Lead, UnitRole::Heavy, UnitRole::Medic, UnitRole::Marksman,
                            UnitRole::Assault, UnitRole::Rifleman, UnitRole::AntiTank};

  RenderTarget rt;
  rt.resize(1600, 900);
  rt.clear(rgb(92, 92, 74));
  Camera cam;
  cam.width = 1600;
  cam.height = 900;
  cam.yaw = yaw;
  cam.pitch = 0.5f;
  cam.zoom = zoom;
  cam.target = {0.f, 0.4f, 0.f};

  Mesh all;
  Mesh floor;
  floor.face({-20, 0, -20}, {20, 0, -20}, {20, 0, 20}, {-20, 0, 20}, {0, 1, 0}, rgb(116, 108, 80), Mat::Grass);
  std::size_t most = 0;
  // Things are laid out along the camera's own right and depth axes.
  auto place = [&](const Mesh& m, float col, float row, float face) {
    Xf xf;
    const V3 r = cam.right();
    const V3 f = cam.forward();
    const V3 back = normalize(V3{f.x, 0.f, f.z});
    xf.pos = r * col + back * row;
    xf.yaw = face;
    all.append(m, xf);
    most = std::max(most, m.tris.size());
  };
  if (what == "vehicles") {
    const VehicleKind kinds[] = {VehicleKind::Bmp, VehicleKind::Btr, VehicleKind::Tank, VehicleKind::Pickup};
    for (int row = 0; row < 2; ++row) {
      for (int i = 0; i < 4; ++i) {
        VehicleLook look;
        look.kind = kinds[i];
        look.camo = row == 0 ? Camo::Woodland : Camo::Desert;
        look.insurgent = true;
        look.destroyed = row == 1 && argc > 5;
        look.turret = row == 0 ? 0.f : 0.6f;
        look.seed = static_cast<std::uint32_t>(row);
        Mesh m;
        build_vehicle(m, look);
        place(m, (static_cast<float>(i) - 1.5f) * 390.f / zoom, row == 0 ? 1.4f : -1.2f, row == 0 ? 0.5f : 2.4f);
      }
    }
  } else {
    for (int row = 0; row < 2; ++row) {
      for (int i = 0; i < 7; ++i) {
        SoldierLook look;
        look.role = roles[i];
        look.seed = static_cast<std::uint32_t>(i * 13 + 5 + row);
        look.militia = what == "militia";
        look.close_up = what != "far";
        look.camo = row == 0 ? Camo::Woodland : Camo::Desert;
        SoldierPose pose;
        pose.crouch = row == 0 ? 0.f : 1.f;
        if (what == "poses") {
          look.role = UnitRole::Rifleman;
          pose.crouch = 0.f;
          if (row == 0) {
            pose.run = 1.f;
            pose.walk = static_cast<float>(i) * 0.9f;
          } else {
            pose.aim = i == 0 ? 0.f : 1.f;
            pose.dead = static_cast<float>(i) / 6.f;
          }
        }
        Mesh m;
        build_soldier(m, look, pose);
        place(m, (static_cast<float>(i) - 3.f) * 215.f / zoom, row == 0 ? 0.75f : -0.6f,
              i % 2 == 0 ? 0.3f : 2.6f);
      }
    }
  }
  Light light;
  ShadowMap shadow;
  shadow.build({&all, &floor}, light, {-6.f, 0.f, -6.f}, {6.f, 1.5f, 6.f}, 2048);
  ShadeContext ctx{&light, &shadow, nullptr};
  render(rt, cam, {&floor, &all}, ctx, 0);
  gsg::draw::Image img(1600, 900);
  resolve(rt, img);
  if (!gsg::draw::write_ppm(img, out)) {
    return 1;
  }
  std::printf("largest model %zu triangles\n", most);
  return 0;
}
