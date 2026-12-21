#include "state_overlays.hpp"

#include "gsg/text/raster.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

namespace gsg::app {
namespace {

constexpr double k_earth_radius_km = 6371.0;
constexpr int k_text_px = 14;
constexpr int k_pad = 7;
constexpr int k_bar_h = 4;

struct Rect {
  int x, y, w, h;
};

[[nodiscard]] bool overlaps(const Rect& a, const Rect& b) noexcept {
  return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

void text_at(draw::Image& image, int x, int y, std::string_view s, draw::Rgba color) {
  const auto m = text::measure(s, k_text_px);
  if (m.width <= 0 || m.height <= 0) {
    return;
  }
  text::CoverageBuffer cov(m.width, m.height, 0);
  text::rasterize(s, cov, 0, 0, 255, k_text_px);
  image.blit_coverage(x, y, cov.width, cov.height, cov.pixels.data(), color);
}

}  // namespace

void draw_state_overlays(draw::Image& image, const globe::OrbitCamera& camera,
                         const std::vector<StateOverlay>& states, float sector_alpha,
                         const globe::SurfaceHeightFn& height) {
  const float fade = 1.f - 0.75f * std::clamp(sector_alpha, 0.f, 1.f);
  if (states.empty() || image.width() <= 0 || image.height() <= 0) {
    return;
  }
  for (const auto& s : states) {
    if (s.war_damage < k_overlay_min_damage || s.outline == nullptr) {
      continue;
    }
    const double damage = std::clamp(s.war_damage, 0.0, 1.0);
    const auto a = static_cast<std::uint8_t>(255.0 * fade * (0.12 + 0.38 * damage));
    globe::shade_rings(image, camera, *s.outline, draw::Rgba{204, 74, 36, a}, height);
  }

  // Plates, biggest states first; the title strip at the top stays clear.
  const double km_px = 0.83 * globe::map_altitude(camera) * k_earth_radius_km /
                       static_cast<double>(image.height());
  std::vector<const StateOverlay*> order;
  for (const auto& s : states) {
    order.push_back(&s);
  }
  std::stable_sort(order.begin(), order.end(), [](const StateOverlay* a, const StateOverlay* b) {
    return a->area_km2 > b->area_km2;
  });
  std::vector<Rect> taken{{image.width() / 2 - 460, 0, 920, 84}};
  const auto alpha = [fade](int a) { return static_cast<std::uint8_t>(fade * a); };
  for (const auto* s : order) {
    const double px_size = std::sqrt(std::max(s->area_km2, 1.0)) / km_px;
    float x = 0.f;
    float y = 0.f;
    if (px_size < 90.0 ||
        !globe::project_lat_lon(camera, image.width(), image.height(), s->lat, s->lon, x, y,
                                height)) {
      continue;
    }
    const bool damaged = s->war_damage >= k_overlay_min_damage;
    const std::string damage_text =
        damaged ? "War damage " +
                      std::to_string(std::max(1, static_cast<int>(std::lround(
                                                     100.0 * std::min(s->war_damage, 1.0))))) +
                      "%"
                : std::string{};
    const std::string rest_text =
        s->need_rest > 0 ? std::to_string(s->need_rest) +
                               (s->need_rest == 1 ? " company needs rest" : " companies need rest")
                         : std::string{};
    if (damage_text.empty() && rest_text.empty()) {
      continue;
    }
    const auto dm = text::measure(damage_text, k_text_px);
    const auto rm = text::measure(rest_text, k_text_px);
    Rect r{};
    r.w = std::max(damaged ? std::max(dm.width, 100) : 0, rest_text.empty() ? 0 : rm.width) +
          2 * k_pad;
    r.h = k_pad + (damaged ? dm.height + 3 + k_bar_h + 3 : 0) +
          (rest_text.empty() ? 0 : rm.height) + k_pad - 2;
    // Under the state's name, which is centred on the point.
    const int name_px = static_cast<int>(std::clamp(px_size / 9.0, 12.0, 22.0));
    r.x = static_cast<int>(x) - r.w / 2;
    r.y = static_cast<int>(y) + name_px + 2;
    if (std::any_of(taken.begin(), taken.end(), [&](const Rect& t) { return overlaps(r, t); })) {
      continue;
    }
    taken.push_back(r);
    image.fill_rect(r.x, r.y, r.w, r.h, draw::Rgba{12, 20, 26, alpha(205)});
    int ty = r.y + k_pad - 2;
    if (damaged) {
      text_at(image, r.x + k_pad, ty, damage_text, draw::Rgba{255, 176, 140, alpha(255)});
      ty += dm.height + 3;
      const int bar_w = r.w - 2 * k_pad;
      const int full = std::max(1, static_cast<int>(std::lround(
                                       bar_w * std::min(s->war_damage, 1.0))));
      image.fill_rect(r.x + k_pad, ty, bar_w, k_bar_h, draw::Rgba{62, 74, 80, alpha(255)});
      image.fill_rect(r.x + k_pad, ty, full, k_bar_h, draw::Rgba{228, 96, 52, alpha(255)});
      ty += k_bar_h + 3;
    }
    if (!rest_text.empty()) {
      text_at(image, r.x + k_pad, ty, rest_text, draw::Rgba{255, 214, 120, alpha(255)});
    }
  }
}

}  // namespace gsg::app
