#pragma once

// The strategic military layer on the world map: shows companies, move
// orders and battles from the simulation through the tacmap overlay, and
// turns clicks into purchases, move orders and engagement choices.
// Platform-neutral: the window layer passes pointer events, the region under
// the cursor, and a projection from latitude/longitude to the screen.

#include "gsg/sim/forces.hpp"
#include "gsg/sim/naval.hpp"
#include "gsg/sim/sea.hpp"
#include "gsg/sim/supply.hpp"
#include "gsg/sim/vehicle_design.hpp"
#include "gsg/sim/world_state.hpp"
#include "gsg/tacmap/overlay.hpp"
#include "gsg/tacmap/panels.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg::warroom {

/// A finer place inside a region (an operational sector of a theater), so
/// companies spread over the ground at close zoom instead of stacking on the
/// region's centre.
struct MapSite {
  double lat = 0.0;
  double lon = 0.0;
  std::string name;                                   // "Sector B-4"
  std::string detail;                                 // "Industrial Outskirts" (may be empty)
  std::vector<std::pair<double, double>> ring;        // lat, lon (optional)
};

struct MapProjector {
  /// Latitude / longitude in degrees to a screen pixel. False when the point
  /// is behind the globe or off screen.
  std::function<bool(double lat, double lon, float& x, float& y)> project;
  /// Optional: screen-space outline of a region (for contested ground).
  std::function<std::vector<std::vector<tacmap::Pt>>(const std::string& region)> region_outline;
  /// Optional: the border two neighbouring regions share, as lines of
  /// (latitude, longitude). Crises are drawn along it.
  std::function<std::vector<std::vector<std::pair<double, double>>>(const std::string& a,
                                                                    const std::string& b)>
      shared_border;
  /// Optional: a site inside `region` for `key` (a company or engagement id).
  /// Return false to use the region centre.
  std::function<bool(const std::string& region, std::uint32_t key, MapSite& out)> site;
  /// Optional (region view): the sector containing a point, with its label
  /// point as the site. False outside every sector.
  std::function<bool(double lat, double lon, MapSite& out)> site_at;
  /// Optional: a screen pixel back to latitude / longitude (false off the
  /// map). With site_at it lets clicks move companies between sectors.
  std::function<bool(int x, int y, double& lat, double& lon)> unproject;
  /// Optional (region view): where a state's companies and fights gather
  /// when its centre (`lat`, `lon`, in and out) is out of view but the
  /// camera is over that state, so they stay on screen up close. Return
  /// false to keep the centre.
  std::function<bool(const std::string& region, double& lat, double& lon)> anchor;
  /// 0 = whole globe, 1 = closest zoom.
  float detail = 1.f;
  /// The region view is open (a country and its states fill the screen),
  /// even without sectors: companies get full flag badges at their state
  /// and contested states are drawn as a front.
  bool region_view = false;
};

/// The player's sea lanes. Who holds the straits is read every frame; the
/// lanes are worked out again on a new day or when a strait closes or opens.
struct SeaLaneView {
  SeaControl control;
  std::size_t me = 0; // the player's index, or the number of countries
  const void* map = nullptr;
  int day = -1;
  std::uint16_t closed = 0;
  std::string player;
  std::vector<double> lanes;    // share of the player's market on each lane
  std::vector<double> straits;  // and through each strait
  /// Each lane as a line fine enough to follow the globe.
  std::vector<std::vector<std::pair<double, double>>> lines;
};

enum class Command : std::uint8_t {
  Move = 0,
  Defend,
  Retreat,
  Reinforce,
  Waypoint,
  Raise,
  Resources,
  Company,
  Design,
  Ships,
  Count
};

/// What the last click did, for the caller (status line / sounds).
struct ClickResult {
  bool consumed = false;       // the map should not treat it as a selection
  std::string message;         // short status, empty = none
  /// A company marker was clicked on the globe: open the region view on
  /// this sim region.
  std::string open_region;
};

class WarRoom {
public:
  WarRoom();

  void reset();

  /// Pointer moved. `region` = sim region id under the cursor ("" if none).
  void on_pointer_move(int x, int y, const std::string& region);
  /// Left click. `region` = sim region under the cursor ("" if none).
  ClickResult on_click(WorldState& world, int x, int y, const std::string& region);
  /// Right click on the map: move the selected company there. In the region
  /// view, a click inside the company's own region moves it to that sector
  /// (pass the click's pixel).
  ClickResult on_right_click(WorldState& world, const std::string& region, int x = -1, int y = -1);
  /// Keys: M move, F defend, T retreat, E reinforce, W waypoint, C raise
  /// company, G resources, K company card, N vehicle designer, L ships,
  /// Escape (27) cancels. With a fleet selected M sends it and T calls it
  /// home. Returns true if used.
  bool on_key(WorldState& world, char key);

  /// Draws the map overlay and panels for the player's country.
  void paint(draw::Image& image, const WorldState& world, const MapProjector& projector,
             float time_s);
  /// The same in two layers, so the game HUD can sit between them: map
  /// markers under the HUD, cards and the command bar over it.
  void paint_map(draw::Image& image, const WorldState& world, const MapProjector& projector,
                 float time_s);
  void paint_panels(draw::Image& image, const WorldState& world);

  /// True while a player engagement waits for Fight / Auto-resolve: the
  /// game should pause.
  [[nodiscard]] bool wants_pause(const WorldState& world) const;

  /// The player chose "Fight manually" for this engagement. The caller runs
  /// the tactical battle and then calls gsg::resolve_engagement. Cleared by
  /// reading it.
  [[nodiscard]] std::optional<std::uint32_t> take_manual_battle();
  /// Whether "Fight manually" can be offered (the tactical layer is present).
  void set_manual_available(bool on) noexcept { manual_available_ = on; }

  [[nodiscard]] std::uint32_t selected_company() const noexcept { return selected_; }
  /// Region view, after a paint: the sector an engagement's contact was
  /// drawn on. False if it was not drawn.
  [[nodiscard]] bool engagement_site(std::uint32_t engagement, MapSite& out) const;
  /// Sector move of a company to (lat, lon) inside its region, starting
  /// where the last paint drew it.
  ForcesError move_to_site(WorldState& world, std::uint32_t company, double lat, double lon);
  void select_company(std::uint32_t id) noexcept {
    selected_ = id;
    selected_fleet_ = 0;
  }
  /// A fleet picked on the map; picking one lets go of the company.
  [[nodiscard]] std::uint32_t selected_fleet() const noexcept { return selected_fleet_; }
  void select_fleet(std::uint32_t id) noexcept {
    selected_fleet_ = id;
    selected_ = 0;
  }
  /// Region the player picked for buying / building (their own region).
  void set_focus_region(const std::string& region) { focus_region_ = region; }
  [[nodiscard]] const std::string& focus_region() const noexcept { return focus_region_; }
  [[nodiscard]] const std::string& status() const noexcept { return status_; }

  /// Card visibility (the buy and resource panels).
  [[nodiscard]] bool raise_open() const noexcept { return raise_open_; }
  /// Price point the raise card buys at: a generation (equipment.hpp).
  [[nodiscard]] int raise_generation() const noexcept { return raise_generation_; }
  /// Units in the raise card's basket (previews and tests).
  void set_basket(const UnitCounts& units) noexcept { basket_ = units; }
  [[nodiscard]] bool resources_open() const noexcept { return resources_open_; }
  [[nodiscard]] bool company_open() const noexcept { return company_open_; }
  [[nodiscard]] bool design_open() const noexcept { return design_open_; }
  [[nodiscard]] bool ships_open() const noexcept { return ships_open_; }
  /// What the designer card shows (previews and tests).
  [[nodiscard]] const DesignChoice& design_choice() const noexcept { return design_; }
  void set_design_choice(const DesignChoice& choice) { design_ = choice; }
  /// Equipment picked on the company card but not paid for ("" = none).
  [[nodiscard]] std::string pending_equipment() const {
    return refit_for_ != 0 && refit_for_ == selected_ ? refit_id_ : std::string{};
  }

  /// Fraction of the screen the right-hand engagement card uses (so the
  /// caller can keep other HUD panels out of it). 0 when hidden.
  [[nodiscard]] tacmap::RectF engagement_rect() const noexcept { return engagement_rect_; }

private:
  struct Hit {
    int id;
    tacmap::RectF rect;
  };
  void run_command(WorldState& world, Command c);
  [[nodiscard]] std::string buy_region(const WorldState& world) const;
  void paint_battle(draw::Image& image, const WorldState& world, const Engagement& e);
  void paint_commands(draw::Image& image, const WorldState& world);
  void paint_raise(draw::Image& image, const WorldState& world);
  void paint_resources(draw::Image& image, const WorldState& world);
  void paint_company(draw::Image& image, const WorldState& world, const Company& co);
  void run_company_button(WorldState& world, int id);
  void paint_design(draw::Image& image, const WorldState& world);
  void run_design_button(WorldState& world, int id);
  // Ships (fleets.cpp): the card to build them, orders for the selected
  // fleet, and the port they are built in.
  void paint_ships(draw::Image& image, const WorldState& world);
  void run_fleet_button(WorldState& world, int id);
  void sail_selected(WorldState& world, const std::string& region);
  [[nodiscard]] std::string yard_region(const WorldState& world) const;
  /// Closes every card but the one for `c`, and flips that one.
  void toggle_card(Command c);
  [[nodiscard]] GearChoice raise_gear(const WorldState& world) const;
  void paint_reports(draw::Image& image, const WorldState& world);
  // Civil war (uprising.cpp): the revolt in the region the player picked, or
  // where the selected company stands; its card; and its Send button.
  [[nodiscard]] const Uprising* shown_uprising(const WorldState& world) const;
  void paint_uprising(draw::Image& image, const WorldState& world, const Uprising& u);
  void send_relief(WorldState& world);
  // Region view: move the selected company to the sector under (x, y) when
  // it lies in the company's own region. False when not a sector move.
  bool sector_move(WorldState& world, int x, int y, const std::string& region);

  std::uint32_t selected_ = 0;
  std::uint32_t selected_fleet_ = 0;  // never both
  /// The prompt at the cursor for a company's move: finding the way by sea is
  /// too slow for every frame.
  struct MoveHint {
    std::uint32_t company = 0;
    std::uint64_t day = 0;
    std::string from;
    std::string to;
    std::string text;
  };
  MoveHint move_hint_;
  int pointer_x_ = 0;
  int pointer_y_ = 0;
  std::string hovered_region_;
  std::string focus_region_;
  std::optional<Command> armed_;   // waiting for a map click (move / waypoint)
  bool raise_open_ = false;
  bool resources_open_ = false;
  bool reinforce_mode_ = false;
  bool company_open_ = false;
  /// Generation the raise card buys (equipment.hpp).
  int raise_generation_ = 2;
  bool design_open_ = false;
  bool ships_open_ = false;
  DesignChoice design_{};
  /// A design picked from the list on the designer card ("" = a new one).
  std::string design_id_;
  /// Equipment picked on the company card and not paid for yet.
  std::uint32_t refit_for_ = 0;
  UnitKind refit_kind_{UnitKind::Rifle};
  std::string refit_id_;
  UnitCounts basket_{};
  bool manual_available_ = false;
  std::optional<std::uint32_t> manual_request_;
  // Auto-resolve estimate for the open engagement card. Running the
  // tactical rules takes milliseconds, so it is computed once per
  // engagement, not every frame.
  std::uint32_t estimate_engagement_ = 0;
  std::uint64_t estimate_seed_ = 0;  // with the id, survives a loaded save
  EngagementOutcome estimate_{};
  /// Sets the status line and shows it anew, even when it says the same as
  /// before, so a second press does not look ignored.
  void say(std::string text) {
    status_ = std::move(text);
    shown_status_.clear();
  }
  /// Says how an order to go to `region` went. The line goes away early once
  /// the company is there, turns back or is lost, so it never says what is no
  /// longer so.
  void say_move(const WorldState& world, const Company& company, const std::string& region, ForcesError error);
  void drop_stale_move(const WorldState& world);
  std::string status_;
  /// The last order `say_move` told of: the company, where to, and the words.
  std::uint32_t told_company_ = 0;
  std::string told_region_;
  std::string told_text_;
  // The status line fades after a few seconds.
  std::string shown_status_;
  float shown_since_s_ = 0.f;
  float last_time_s_ = 0.f;

  // Hit areas from the last paint.
  std::vector<tacmap::MarkerHit> marker_hits_;
  std::vector<Hit> button_hits_;   // ids: see warroom.cpp
  /// The player's supply trace (fix log item 17), cached per day.
  SupplyMap supply_;
  std::uint64_t supply_day_{~std::uint64_t{0}};
  std::size_t supply_depots_{0};
  SeaLaneView sea_lanes_;
  int hovered_id_ = 0;
  bool panels_ready_ = false;
  tacmap::RectF engagement_rect_{};
  bool region_view_ = false;      // last paint_map was in the region view
  // Region view: the sector key each engagement was placed at (chosen once,
  // on screen and clear of the panels).
  std::unordered_map<std::uint32_t, std::uint32_t> engagement_keys_;
  // Last frame's projector hooks for clicks (sector moves), and where each
  // company was drawn (lat, lon) so a first sector move starts from there.
  std::function<bool(double, double, MapSite&)> last_site_at_;
  std::function<bool(int, int, double&, double&)> last_unproject_;
  std::unordered_map<std::uint32_t, std::pair<double, double>> shown_at_;
  std::unordered_map<std::uint32_t, MapSite> engagement_sites_;
  std::vector<tacmap::RectF> panel_rects_;
};

} // namespace gsg::warroom
