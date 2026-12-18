#pragma once

// A staged war-room scene for screenshots and visual review: the player's
// companies gathered in one region, an enemy company walking into them (a
// pending engagement), and a selected company with a move order. Used by the
// CI snapshot tool and gsg_warroom_sample so both show the same moment.

#include "gsg/sim/simulation.hpp"
#include "gsg/warroom/warroom.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gsg::warroom {

struct DemoScene {
  bool ok = false;
  std::uint32_t selected = 0;     // company with the move order
  std::uint32_t engagement = 0;   // pending player engagement (0 = none)
  std::string error;
};

/// Stages the scene in `region` (a sim region of `player`). `enemy` is put at
/// war with the player. Needs the region map set and forces seeded.
DemoScene stage_demo_scene(Simulation& sim, const std::string& player, const std::string& enemy,
                           const std::string& region);

/// Deterministic pick of one of `count` sub-areas (e.g. theater sectors) for a
/// company or engagement key. Spreads consecutive keys apart.
[[nodiscard]] std::size_t pick_site(std::uint32_t key, std::size_t count) noexcept;

/// War-room site on one of a region view's sectors. `Sector` is any type
/// with name, subtitle, label.lat/lon and ring[i].lat/lon (gsg::terrain::
/// Sector). `allowed` lists the sector indices inside the company's region
/// (empty = none: use the region centre). Deterministic per key.
template <class Sector>
bool sector_site(const std::vector<Sector>& sectors, const std::vector<std::size_t>& allowed,
                 std::uint32_t key, MapSite& out) {
  if (allowed.empty()) return false;
  const auto& sct = sectors[allowed[pick_site(key, allowed.size())]];
  out.lat = sct.label.lat;
  out.lon = sct.label.lon;
  out.name = "Sector " + sct.name;
  out.detail = sct.subtitle;
  out.ring.clear();
  for (const auto& p : sct.ring) out.ring.emplace_back(p.lat, p.lon);
  return true;
}

} // namespace gsg::warroom
