// GPU mode of the battle screen (fix log item 23): the 3D view is recorded
// for a GPU renderer instead of rasterized, and the HUD is left on a
// transparent, premultiplied image.
#include "gsg/draw/image.hpp"
#include "gsg/tactical/engagement.hpp"
#include "gsg/tactical/gpu_frame.hpp"
#include "gsg/tactical/screen.hpp"

#include <cstdio>
#include <cstdlib>

using namespace gsg::tactical;

namespace {
int g_failures = 0;
#define CHECK(cond)                                                         \
  do {                                                                      \
    if (!(cond)) {                                                          \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, \
                   #cond);                                                  \
      ++g_failures;                                                         \
    }                                                                       \
  } while (0)

void test_cpu_image_is_opaque() {
  BattleScreen screen(make_sample_setup(7));
  gsg::draw::Image img(640, 360);
  screen.render(img);
  CHECK(!screen.gpu_mode());
  int transparent = 0;
  const auto& b = img.bytes();
  for (std::size_t i = 3; i < b.size(); i += 4) {
    transparent += b[i] != 255 ? 1 : 0;
  }
  CHECK(transparent == 0);
}

void test_gpu_record() {
  BattleScreen screen(make_sample_setup(7));
  gsg::draw::Image img(640, 360);
  screen.render(img);
  screen.debug_select(2);
  screen.debug_hover_cover_tile();
  screen.set_gpu_mode(true);
  CHECK(screen.gpu_mode());
  screen.render(img);

  const GpuStaticScene& scene = screen.gpu_static_scene();
  CHECK(scene.version != 0);
  CHECK(!scene.vertices.empty());
  CHECK(scene.vertices.size() % 3 == 0);
  CHECK(scene.caster_first > 0 && scene.caster_first < scene.vertices.size());
  CHECK(scene.ao_width > 0 && scene.ao_height > 0);
  CHECK(scene.ao.size() == static_cast<std::size_t>(scene.ao_width) * scene.ao_height);
  CHECK(scene.hi[0] > scene.lo[0] && scene.hi[2] > scene.lo[2]);
  CHECK(scene.light.to_sun[1] > 0.f);
  // Face normals are unit length.
  for (std::size_t i = 0; i < scene.vertices.size(); i += 997) {
    const float* f = scene.vertices[i].face;
    const float l2 = f[0] * f[0] + f[1] * f[1] + f[2] * f[2];
    CHECK(l2 > 0.98f && l2 < 1.02f);
  }
  // Same version until the map changes.
  const auto v = scene.version;
  CHECK(screen.gpu_static_scene().version == v);

  const GpuFrame& frame = screen.gpu_frame();
  CHECK(frame.static_version == v);
  CHECK(frame.view.width == 640 && frame.view.height == 360);
  CHECK(frame.view.zoom > 0.f);
  bool units = false;
  bool overlays = false;
  for (const GpuDraw& d : frame.draws) {
    CHECK(d.count > 0 && d.count % 3 == 0);
    CHECK(d.first + d.count <= frame.vertices.size());
    units = units || d.pass == GpuPass::LitOutlined;
    overlays = overlays || d.pass == GpuPass::Overlay || d.pass == GpuPass::OverlayAdditive;
  }
  CHECK(units);
  CHECK(overlays);

  // The HUD sits on a transparent image: some pixels clear (the 3D view
  // shows through), some opaque (panels and text), and every pixel
  // premultiplied (no channel above its alpha).
  int clear = 0;
  int opaque = 0;
  int bad = 0;
  const auto& b = img.bytes();
  for (std::size_t i = 0; i < b.size(); i += 4) {
    const int a = b[i + 3];
    clear += a == 0 ? 1 : 0;
    opaque += a == 255 ? 1 : 0;
    bad += (b[i] > a + 1 || b[i + 1] > a + 1 || b[i + 2] > a + 1) ? 1 : 0;
  }
  const int n = 640 * 360;
  CHECK(clear > n / 3);
  CHECK(opaque > 0);
  CHECK(bad == 0);
  if (bad != 0) {
    std::fprintf(stderr, "  %d of %d pixels not premultiplied\n", bad, n);
  }

  // Back to the CPU: an opaque image again.
  screen.set_gpu_mode(false);
  screen.render(img);
  int transparent = 0;
  for (std::size_t i = 3; i < b.size(); i += 4) {
    transparent += b[i] != 255 ? 1 : 0;
  }
  CHECK(transparent == 0);
}
}  // namespace

int main() {
  test_cpu_image_is_opaque();
  test_gpu_record();
  if (g_failures != 0) {
    std::fprintf(stderr, "%d check(s) failed\n", g_failures);
    return EXIT_FAILURE;
  }
  std::printf("gpu record tests passed\n");
  return EXIT_SUCCESS;
}
