#pragma once

#include <array>
#include <cstdint>
#include <optional>

namespace gsg::text {

/// Built-in monospaced bitmap font for printable ASCII (0x20–0x7E).
/// Defined in-repo; not FreeType, DirectWrite, or a third-party glyph table.
inline constexpr int k_glyph_width = 5;
inline constexpr int k_glyph_height = 7;
inline constexpr int k_glyph_advance = 6;  ///< width + 1px gap
inline constexpr int k_line_height = 8;

struct Glyph {
  /// Seven rows; bits 4..0 are columns left→right (bit 4 = leftmost).
  std::array<std::uint8_t, k_glyph_height> rows{};
};

/// Returns a glyph for printable ASCII; empty optional otherwise.
[[nodiscard]] std::optional<Glyph> lookup_glyph(char c) noexcept;

/// Same as lookup, but maps unsupported bytes to an empty box glyph.
[[nodiscard]] Glyph glyph_or_missing(char c) noexcept;

}  // namespace gsg::text
