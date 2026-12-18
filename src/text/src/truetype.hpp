#pragma once

#include <cstdint>
#include <string_view>

namespace gsg::text::detail {

/// Pixel size used for the TrueType face. Layout values come from its metrics.
inline constexpr float k_tt_pixel_size = 13.0f;

struct TrueTypeMetrics {
  int ascent = 0;     ///< Baseline to top of the line box, pixels
  int descent = 0;    ///< Baseline to bottom of the line box (positive), pixels
  int cap_height = 0; ///< Capital letter height, pixels
  int avg_advance = 0;
};

/// Two font faces: the UI text face and the icon face, each loaded from its
/// own file. They never share state.
enum class FaceSlot : int { Text = 0, Icon = 1, Mono = 2, MonoBold = 3 };

/// Slot the text functions below read (Text unless a ScopedFace is active).
[[nodiscard]] FaceSlot active_text_slot() noexcept;
void set_active_text_slot(FaceSlot slot) noexcept;

[[nodiscard]] bool tt_load(const char* path, FaceSlot slot = FaceSlot::Text) noexcept;
[[nodiscard]] bool tt_loaded(FaceSlot slot = FaceSlot::Text) noexcept;
[[nodiscard]] TrueTypeMetrics tt_metrics() noexcept;
/// Advance width of the text in pixels (fractional, unrounded).
[[nodiscard]] float tt_advance_width(std::string_view text) noexcept;

/// Coverage for one code point: `out` receives an alpha bitmap of size w*h,
/// with (x0, y0) the offset from the pen position to its top-left corner,
/// relative to the baseline. Returns false if the code point has no ink.
struct TtGlyph {
  int x0 = 0;
  int y0 = 0;
  int w = 0;
  int h = 0;
  std::uint8_t* pixels = nullptr;  ///< owned by the caller via tt_free_glyph
  float advance = 0.f;
};
[[nodiscard]] bool tt_render_codepoint(char32_t cp, TtGlyph& out) noexcept;
/// Text face at an arbitrary pixel height (ascent + descent = the line box).
[[nodiscard]] TrueTypeMetrics tt_metrics_at(float pixel_height) noexcept;
[[nodiscard]] float tt_advance_width_at(std::string_view text, float pixel_height) noexcept;
[[nodiscard]] bool tt_render_text_codepoint(char32_t cp, float pixel_height, TtGlyph& out) noexcept;
/// Icon glyph drawn `pixel_height` pixels from the top of the em box to its
/// bottom edge. Offsets are relative to the icon baseline (see tt_icon_ascent).
[[nodiscard]] bool tt_render_icon(char32_t cp, float pixel_height, TtGlyph& out) noexcept;
/// Distance from the top of the icon em box to its baseline, in pixels.
[[nodiscard]] int tt_icon_ascent(float pixel_height) noexcept;
void tt_free_glyph(TtGlyph& glyph) noexcept;

}  // namespace gsg::text::detail
