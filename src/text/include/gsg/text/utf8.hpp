#pragma once

#include <cstddef>
#include <string_view>

namespace gsg::text {

/// Replacement character returned for ill-formed UTF-8.
inline constexpr char32_t k_replacement_char = U'\uFFFD';

/// Decodes one code point starting at byte `pos` and advances `pos` past it.
/// Ill-formed input (stray continuation bytes, truncated or overlong
/// sequences, surrogates, values above U+10FFFF) yields k_replacement_char
/// and advances by one byte, so every byte is consumed exactly once.
/// Precondition: pos < text.size().
[[nodiscard]] char32_t next_codepoint(std::string_view text,
                                      std::size_t& pos) noexcept;

/// Number of code points (one glyph cell each) in `text`.
[[nodiscard]] std::size_t codepoint_count(std::string_view text) noexcept;

/// Byte length of the longest prefix of `text` holding at most
/// `max_codepoints` code points. Never splits a multi-byte sequence.
[[nodiscard]] std::size_t prefix_bytes(std::string_view text,
                                       std::size_t max_codepoints) noexcept;

}  // namespace gsg::text
