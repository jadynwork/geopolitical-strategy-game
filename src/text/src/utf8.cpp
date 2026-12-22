#include "gsg/text/utf8.hpp"

#include <cctype>
#include <string>

namespace gsg::text {
namespace {

[[nodiscard]] bool is_continuation(unsigned char b) noexcept {
  return (b & 0xC0u) == 0x80u;
}

}  // namespace

char32_t next_codepoint(std::string_view text, std::size_t& pos) noexcept {
  const auto lead = static_cast<unsigned char>(text[pos]);
  if (lead < 0x80u) {
    ++pos;
    return static_cast<char32_t>(lead);
  }

  int extra = 0;
  char32_t cp = 0;
  char32_t min_value = 0;
  if ((lead & 0xE0u) == 0xC0u) {
    extra = 1;
    cp = lead & 0x1Fu;
    min_value = 0x80;
  } else if ((lead & 0xF0u) == 0xE0u) {
    extra = 2;
    cp = lead & 0x0Fu;
    min_value = 0x800;
  } else if ((lead & 0xF8u) == 0xF0u) {
    extra = 3;
    cp = lead & 0x07u;
    min_value = 0x10000;
  } else {
    ++pos;  // Stray continuation byte or invalid lead (0xF8..0xFF).
    return k_replacement_char;
  }

  if (text.size() - pos <= static_cast<std::size_t>(extra)) {
    ++pos;  // Truncated sequence at end of input.
    return k_replacement_char;
  }
  for (int i = 1; i <= extra; ++i) {
    const auto b = static_cast<unsigned char>(text[pos + static_cast<std::size_t>(i)]);
    if (!is_continuation(b)) {
      ++pos;  // Truncated sequence; resync on the next byte.
      return k_replacement_char;
    }
    cp = (cp << 6) | (b & 0x3Fu);
  }
  if (cp < min_value || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
    ++pos;  // Overlong form, out of range, or UTF-16 surrogate.
    return k_replacement_char;
  }
  pos += static_cast<std::size_t>(extra) + 1;
  return cp;
}

std::size_t codepoint_count(std::string_view text) noexcept {
  std::size_t count = 0;
  std::size_t pos = 0;
  while (pos < text.size()) {
    (void)next_codepoint(text, pos);
    ++count;
  }
  return count;
}

std::size_t prefix_bytes(std::string_view text,
                         std::size_t max_codepoints) noexcept {
  std::size_t pos = 0;
  for (std::size_t n = 0; n < max_codepoints && pos < text.size(); ++n) {
    (void)next_codepoint(text, pos);
  }
  return pos;
}

std::string to_upper(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  std::size_t pos = 0;
  while (pos < text.size()) {
    const std::size_t start = pos;
    char32_t cp = next_codepoint(text, pos);
    if (cp == k_replacement_char) {
      out.append(text.substr(start, pos - start));
      continue;
    }
    if (cp < 0x80) {
      out.push_back(static_cast<char>(std::toupper(static_cast<int>(cp))));
      continue;
    }
    if (cp >= 0xE0 && cp <= 0xFE && cp != 0xF7) {
      cp -= 0x20;  // à..þ -> À..Þ
    } else if (cp == 0xFF) {
      cp = 0x178;  // ÿ -> Ÿ
    } else if ((cp >= 0x100 && cp <= 0x137) || (cp >= 0x14A && cp <= 0x177)) {
      cp &= ~char32_t{1};  // pairs: upper even, lower odd
    } else if ((cp >= 0x139 && cp <= 0x148) || (cp >= 0x179 && cp <= 0x17E)) {
      if ((cp & 1u) == 0) {
        cp -= 1;  // pairs: upper odd, lower even
      }
    }
    if (cp < 0x800) {
      out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      out.append(text.substr(start, pos - start));
    }
  }
  return out;
}

}  // namespace gsg::text
