#pragma once

// Helpers shared by the war room's map (warroom.cpp) and its panels
// (panels.cpp). Private to this library.

#include "gsg/warroom/warroom.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>

namespace gsg::warroom {

// Button ids.
constexpr int k_cmd_base = 100;      // + Command
constexpr int k_basket_minus = 200;  // + kind * 2
constexpr int k_basket_plus = 201;   // + kind * 2
constexpr int k_raise_action = 300;
constexpr int k_close_raise = 301;
constexpr int k_site_base = 400;     // + ResourceKind
constexpr int k_close_res = 450;
constexpr int k_build_depot = 460;
constexpr int k_fight = 500;
constexpr int k_auto = 501;

[[nodiscard]] inline const RegionState* find_region(const WorldState& w, std::string_view id) {
  for (const auto& r : w.regions()) {
    if (r.id == id) return &r;
  }
  return nullptr;
}

[[nodiscard]] inline std::string region_name(const WorldState& w, std::string_view id) {
  const auto* r = find_region(w, id);
  return r ? r->name : std::string(id);
}

[[nodiscard]] inline tacmap::Glyph glyph_for(CompanyRole role) {
  switch (role) {
  case CompanyRole::Mechanized: return tacmap::Glyph::Mechanized;
  case CompanyRole::Armored: return tacmap::Glyph::Armored;
  case CompanyRole::Recon: return tacmap::Glyph::Recon;
  case CompanyRole::Artillery: return tacmap::Glyph::Artillery;
  case CompanyRole::AntiTank: return tacmap::Glyph::AntiTank;
  case CompanyRole::Infantry: break;
  }
  return tacmap::Glyph::Infantry;
}

[[nodiscard]] inline std::string money_text(double musd) {
  char buf[48];
  const double a = std::fabs(musd);
  if (a >= 999950.0) {
    std::snprintf(buf, sizeof(buf), "$%.1fT", musd / 1e6);
  } else if (a >= 999.5) {
    std::snprintf(buf, sizeof(buf), "$%.1fB", musd / 1000.0);
  } else if (a >= 10.0) {
    std::snprintf(buf, sizeof(buf), "$%.0fM", musd);
  } else {
    std::snprintf(buf, sizeof(buf), "$%.1fM", musd);
  }
  return buf;
}

[[nodiscard]] inline const Engagement* player_engagement(const WorldState& w) {
  for (const auto& e : w.forces().engagements()) {
    if (e.awaiting_player) return &e;
  }
  return nullptr;
}

/// "3 days", "1 day".
[[nodiscard]] inline std::string days_text(double days) {
  const int n = std::max(1, static_cast<int>(std::ceil(days)));
  return std::to_string(n) + (n == 1 ? " day" : " days");
}

/// What a company is doing, in a few words ("Moving to Kidal, 3 days").
[[nodiscard]] std::string company_status(const WorldState& world, const Company& c);

/// The parts of a line of (latitude, longitude) that are on screen, added to
/// `out`. It is cut where it goes behind the globe or out of sight, and points
/// on the same pixel are dropped.
void add_visible(const std::vector<std::pair<double, double>>& points, const MapProjector& proj,
                 float w, float h, std::vector<std::vector<tacmap::Pt>>& out);

/// Reads who holds the straits and, when needed, the player's lanes.
void refresh_sea_lanes(SeaLaneView& view, const WorldState& world);
/// The sea lanes the player's trade takes, wider where more of it passes, and
/// the straits, colored by who holds them: red where closed to the player.
void paint_sea_lanes(draw::Image& image, const WorldState& world, const MapProjector& proj,
                     const SeaLaneView& view);
/// Names closed straits, and describes the one under the pointer.
void paint_strait_notes(draw::Image& image, const WorldState& world, const MapProjector& proj,
                        const SeaLaneView& view, int pointer_x, int pointer_y);

/// Every open crisis as a red line along the border between the two countries,
/// strongest and with who threatens whom where the player is involved.
void paint_crisis_borders(draw::Image& image, const WorldState& world, const MapProjector& proj);

} // namespace gsg::warroom
