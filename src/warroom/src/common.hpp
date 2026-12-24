#pragma once

// Helpers shared by the war room's map (warroom.cpp) and its panels
// (panels.cpp). Private to this library.

#include "gsg/tacmap/overlay.hpp"
#include "gsg/tacmap/uprising.hpp"
#include "gsg/sim/company_quality.hpp"
#include "gsg/sim/equipment.hpp"
#include "gsg/warroom/warroom.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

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
constexpr int k_send_relief = 600;
constexpr int k_generation_tab = 320;  // + generation
constexpr int k_favor = 520;
constexpr int k_refill = 521;
constexpr int k_refit_action = 522;
constexpr int k_gear_base = 1000;    // + kind * k_gear_stride + choice
constexpr int k_gear_stride = 16;

constexpr int k_fleet_home = 700;
constexpr int k_fleet_split = 701;
constexpr int k_fleet_join = 702;
constexpr int k_build_ship = 720;    // + ShipClass

/// Marker ids of fleets on the map: this bit and the fleet's id.
constexpr int k_fleet_marker = 0x40000000;

constexpr int k_design_kind = 1200;       // + UnitKind
constexpr int k_design_generation = 1210; // + generation
constexpr int k_design_trait = 1220;      // + trait * 2, + 1 for plus
constexpr int k_design_action = 1230;
constexpr int k_design_chip = 1240;       // + place in the list

/// The equipment on offer for a unit type on the company card.
[[nodiscard]] inline std::vector<const EquipmentSpec*> gear_choices(const WorldState& w, const Company& c,
                                                                    UnitKind kind) {
  auto out = equipment_choices(w, c.owner, kind);
  if (out.size() > k_gear_stride) out.erase(out.begin(), out.end() - k_gear_stride);
  return out;
}

/// The country's designs of a unit type still in use, oldest first.
[[nodiscard]] inline std::vector<const VehicleDesign*> designs_of(const WorldState& w, std::string_view country,
                                                                  UnitKind kind) {
  std::vector<const VehicleDesign*> out;
  for (const auto& d : w.forces().designs()) {
    const auto* s = d.owner == country && !d.retired ? find_equipment(d.id) : nullptr;
    if (s && s->unit == kind) out.push_back(&d);
  }
  return out;
}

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

/// The battle waiting for the player's orders: the one `company` is in if it
/// has one, else the first.
[[nodiscard]] inline const Engagement* player_engagement(const WorldState& w, std::uint32_t company = 0) {
  const Engagement* first = nullptr;
  for (const auto& e : w.forces().engagements()) {
    if (!e.awaiting_player) continue;
    if (company != 0 && (e.attacker == company || e.defender == company)) return &e;
    if (first == nullptr) first = &e;
  }
  return first;
}

/// A town of a region in revolt, on the map.
struct TownOnMap {
  std::string region;
  std::string place;
  tacmap::TownMarker marker;
};
/// Towns of the player's regions in revolt, projected onto the map and kept
/// apart from each other and from the `stands` of companies (uprising.cpp).
[[nodiscard]] std::vector<TownOnMap> uprising_towns(const WorldState& world, const MapProjector& proj,
                                                    const std::vector<tacmap::Pt>& stands, bool names);
/// "Bayelsa old quarter" in Bayelsa reads "Old quarter".
[[nodiscard]] std::string place_in_region(std::string_view place, std::string_view region_name);
/// News lines about the player's civil wars in the last month, newest first.
[[nodiscard]] std::vector<tacmap::NewsRow> uprising_news(const WorldState& world, std::size_t most);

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

/// The line with points every degree or two along the great circle, so it
/// follows the globe and shows where the horizon cuts it.
[[nodiscard]] std::vector<std::pair<double, double>> along_globe(
    const std::vector<std::pair<double, double>>& line);

/// Whose company or fleet it is, seen from the player.
[[nodiscard]] tacmap::Side side_of(const WorldState& world, std::string_view owner);

// Ships (fleets.cpp).
/// What a fleet is doing ("Carrying 2 companies to Andros, 3 days").
[[nodiscard]] std::string fleet_status(const WorldState& world, const Fleet& f);
/// Why a company can't be sent somewhere, with the room it needs.
[[nodiscard]] std::string move_error(const WorldState& world, const Company& c, ForcesError e);
/// What a company sent to `region` does ("... goes by sea to Andros, 6 days").
[[nodiscard]] std::string moving_text(const WorldState& world, const Company& c, const std::string& region);
/// The prompt at the cursor for a company with no way by land.
[[nodiscard]] std::string sea_hint(const WorldState& world, const Company& c, const std::string& region);
/// Adds the fleets to show to the scene, with their courses, and battles at
/// sea of the last days.
void add_fleets(tacmap::OverlayScene& scene, const WorldState& world, const MapProjector& proj,
                std::uint32_t selected, int hovered_marker, float w, float h);
/// News lines about the player's ships, newest first.
[[nodiscard]] std::vector<tacmap::NewsRow> naval_news(const WorldState& world, std::size_t most);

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
