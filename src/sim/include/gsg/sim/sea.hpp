#pragma once

/// Sea lanes and straits (D-064; data/world/roster/sea_lanes.csv).
///
/// Trade between two countries takes the shortest way, by sea or overland
/// (k_land_cost times dearer per km). Eight straits sit on the busiest lanes.
///
///   Holding one    The strongest army among the countries on its shores, or a
///                  stronger ally of one of them that projects power.
///   Closing it     The holder closes it to every country it is at war with.
///                  Their trade takes the next best way round and loses
///                  k_detour_loss per share the way got longer, or all of it
///                  when there is no other way.
///   Keeping it open   A country whose route guardian (world_state.hpp) can
///                  bring a stronger army there still passes.
///
/// The lost trade joins the trade blocked by war, hostility and sanctions in
/// the supply chains (industry.hpp), where it is re-routed and replaced over
/// time in the same way. Worlds without the lane data have no straits.

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg {

class WorldState;
struct CountryState;
struct RegionMap;

/// PLACEHOLDERS awaiting calibration.
struct SeaParams {
  /// How much dearer a kilometre overland is than one by sea.
  static constexpr double k_land_cost = 5.0;
  /// Share of the trade lost per share a closed strait lengthens the way.
  static inline double k_detour_loss = 1.0;
};

inline constexpr std::size_t k_max_straits = 16;

struct SeaPoint {
  std::string id;
  double lat{0.0};
  double lon{0.0};
};

struct Strait {
  std::string name;
  std::uint32_t point{0};
  /// Regions on its shores.
  std::vector<std::string> shores;
};

struct SeaLane {
  std::uint32_t a{0};
  std::uint32_t b{0};
  /// The line on the map, both ends included: (latitude, longitude).
  std::vector<std::pair<double, double>> line;
  double km{0.0};
};

/// The lanes, and the way between any two countries worked out once.
class SeaMap {
public:
  std::vector<SeaPoint> points;
  std::vector<Strait> straits;
  std::vector<SeaLane> lanes;

  static constexpr std::uint32_t k_none = 0xFFFFFFFFu;

  /// k_none for a country without sea access data (a breakaway).
  [[nodiscard]] std::uint32_t country(std::string_view id) const noexcept;
  /// How much longer the way between two countries gets without a strait, as
  /// a share: 0 when it does not lie on the way, negative when there is no
  /// other way.
  [[nodiscard]] double detour(std::size_t strait, std::uint32_t a, std::uint32_t b) const noexcept;
  /// The lanes on the way from one country to each other one (by country on
  /// the map); empty where it is overland. `shut` has a bit for each strait
  /// that has to be sailed around.
  [[nodiscard]] std::vector<std::vector<std::uint32_t>> lanes_from(std::uint32_t from,
                                                                   std::uint16_t shut = 0) const;

private:
  friend std::shared_ptr<const SeaMap> parse_sea_map(std::string_view csv, const RegionMap& map);

  struct Hop {
    std::uint32_t to;
    std::uint32_t lane;
  };
  /// Shortest sea distance from a country to every point, keeping out of the
  /// straits in `shut`. `via` gets the lane that led to each point.
  void sail(std::uint32_t from, std::uint16_t shut, std::vector<double>& km,
            std::vector<std::uint32_t>* via) const;
  void work_out_routes(const RegionMap& map);

  std::unordered_map<std::string, std::uint32_t> country_of_;
  std::vector<std::vector<std::uint32_t>> access_;
  std::vector<std::vector<Hop>> hops_;
  std::vector<double> overland_;           // country x country, km as if by sea
  std::vector<std::vector<float>> detour_; // per strait, country x country
};

/// Parses sea_lanes.csv. Throws std::runtime_error on a malformed row.
[[nodiscard]] std::shared_ptr<const SeaMap> parse_sea_map(std::string_view csv,
                                                          const RegionMap& map);

/// Who holds the straits today, and to whom they are closed.
struct SeaControl {
  const SeaMap* map{nullptr};
  /// Holder per strait, by country index; WorldState::countries().size() when
  /// nobody does.
  std::vector<std::size_t> holder;
  /// Country on the map per country index, or SeaMap::k_none.
  std::vector<std::uint32_t> on_map;
  /// Straits closed to each country, one bit each.
  std::vector<std::uint16_t> closed;
  bool any_closed{false};

  /// Share of trade between two countries lost to closed straits.
  [[nodiscard]] double loss(std::size_t a, std::size_t b) const noexcept;
};
[[nodiscard]] SeaControl sea_control(const WorldState& world);

/// How much a country's trade depends on each strait: the share of the world
/// market (by GDP) it reaches through it.
[[nodiscard]] std::vector<double> strait_traffic(const WorldState& world, const SeaControl& control,
                                                 std::size_t country);
/// The same for each lane, on the way around the straits closed to the country.
[[nodiscard]] std::vector<double> lane_traffic(const WorldState& world, const SeaControl& control,
                                               std::size_t country);

} // namespace gsg
