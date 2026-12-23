#pragma once

#include "gsg/text/raster.hpp"

#include <cstdint>

namespace gsg::text {

/// Icons from the Tabler Icons font (MIT; see data/fonts/LICENSE-Tabler-Icons.txt).
/// Each value is the font's code point. The file in data/fonts holds only these
/// glyphs, so add a glyph here only after re-subsetting that file.
enum class Icon : char32_t {
  Factory = 0xF082,        ///< building-factory-2: sectors
  Coins = 0xF65D,          ///< coins: revenue
  Users = 0xEBF2,          ///< users: society
  Shield = 0xEB24,         ///< shield: strength
  Cash = 0xEA55,           ///< cash: spending
  Flag = 0xEAA6,           ///< flag: posture
  Scale = 0xEBC2,          ///< scale: balance
  Flame = 0xEC2C,          ///< flame: energy
  GasStation = 0xEC7D,     ///< gas-station: fuel
  Package = 0xEAFF,        ///< package: materials and goods
  ArrowsExchange = 0xF1F4, ///< arrows-exchange: trade
  TrendingUp = 0xEB43,     ///< trending-up: good trend
  TrendingDown = 0xEB42,   ///< trending-down: bad trend
  AlertTriangle = 0xEA06,  ///< alert-triangle: warning
  Target = 0xEB35,         ///< target: goal or focus
  Tank = 0xED95,           ///< tank: armour
  Truck = 0xEBC4,          ///< truck: mechanized troops
  Squad = 0xFA21,          ///< users-group: infantry
  Binoculars = 0xFEFE,     ///< binoculars: recon
  Crosshair = 0xEC3E,      ///< crosshair: artillery
  Rocket = 0xEC45,         ///< rocket: anti-tank weapons
  School = 0xECF7,         ///< school: training
  Certificate = 0xED76,    ///< certificate: a licence
  Lock = 0xEAE2,           ///< lock: not open to you
  Bread = 0xEFA3,          ///< bread: food
  Store = 0xEA4E,          ///< building-store: the market
  Clock = 0xEA70,          ///< clock: time left
};

/// Load the icon face (Tabler subset). Returns false and keeps icons disabled
/// when the file cannot be read or parsed. Independent of load_font_file.
[[nodiscard]] bool load_icon_font_file(const char* path) noexcept;

/// True when the icon face is loaded.
[[nodiscard]] bool icon_font_enabled() noexcept;

/// Size of an icon drawn `size` pixels tall. The icon's em box is `size` high;
/// the glyph ink covers roughly 0.82 of it. Width is the advance. With no icon
/// face loaded, returns {size, size} so layout stays stable.
[[nodiscard]] TextMetrics measure_icon(Icon icon, int size) noexcept;

/// Max-blend an icon into `buffer`, with the top of its em box at `origin_y`
/// and its left edge at `origin_x`. Clipped like rasterize(). Draws nothing
/// when no icon face is loaded.
void rasterize_icon(Icon icon, int size, CoverageBuffer& buffer, int origin_x,
                    int origin_y, std::uint8_t coverage = 255) noexcept;

}  // namespace gsg::text
