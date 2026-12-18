#include "gsg/terrain/dds.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>

namespace gsg::terrain {
namespace {

std::uint32_t rd32(const std::uint8_t* p) noexcept {
  return static_cast<std::uint32_t>(p[0]) |
         (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) |
         (static_cast<std::uint32_t>(p[3]) << 24);
}

/// Decode one BC4 block (8 bytes) into 16 values.
void bc4_block(const std::uint8_t* b, std::uint8_t out[16]) noexcept {
  const int e0 = b[0];
  const int e1 = b[1];
  int pal[8];
  pal[0] = e0;
  pal[1] = e1;
  if (e0 > e1) {
    for (int i = 1; i < 7; ++i) {
      pal[i + 1] = ((7 - i) * e0 + i * e1 + 3) / 7;
    }
  } else {
    for (int i = 1; i < 5; ++i) {
      pal[i + 1] = ((5 - i) * e0 + i * e1 + 2) / 5;
    }
    pal[6] = 0;
    pal[7] = 255;
  }
  std::uint64_t bits = 0;
  for (int k = 0; k < 6; ++k) {
    bits |= static_cast<std::uint64_t>(b[2 + k]) << (8 * k);
  }
  for (int i = 0; i < 16; ++i) {
    out[i] = static_cast<std::uint8_t>(pal[(bits >> (3 * i)) & 7u]);
  }
}

void rgb565(std::uint32_t v, int c[3]) noexcept {
  c[0] = static_cast<int>(((v >> 11) & 31u) * 255u / 31u);
  c[1] = static_cast<int>(((v >> 5) & 63u) * 255u / 63u);
  c[2] = static_cast<int>((v & 31u) * 255u / 31u);
}

}  // namespace

std::size_t block_bytes(TexFormat f) noexcept {
  switch (f) {
    case TexFormat::Bc1:
    case TexFormat::Bc4:
      return 8;
    case TexFormat::Bc5:
      return 16;
    default:
      return 0;
  }
}

std::size_t pixel_bytes(TexFormat f) noexcept {
  switch (f) {
    case TexFormat::Rgba8:
      return 4;
    case TexFormat::R16:
      return 2;
    default:
      return 0;
  }
}

bool parse_dds(std::vector<std::uint8_t> file, Texture& out,
               std::string& error) {
  out = {};
  constexpr std::size_t k_header = 4 + 124 + 20;
  if (file.size() < k_header || std::memcmp(file.data(), "DDS ", 4) != 0) {
    error = "not a DDS file";
    return false;
  }
  const std::uint8_t* h = file.data() + 4;
  const int height = static_cast<int>(rd32(h + 8));
  const int width = static_cast<int>(rd32(h + 12));
  std::uint32_t mip_count = rd32(h + 24);
  const std::uint8_t* pf = h + 72;
  if (std::memcmp(pf + 8, "DX10", 4) != 0) {
    error = "DDS without DX10 header is not supported";
    return false;
  }
  const auto format = static_cast<TexFormat>(rd32(file.data() + 128));
  if (block_bytes(format) == 0 && pixel_bytes(format) == 0) {
    error = "unsupported DXGI format";
    return false;
  }
  if (width <= 0 || height <= 0 || width > 65536 || height > 65536) {
    error = "bad DDS size";
    return false;
  }
  if (mip_count == 0) {
    mip_count = 1;
  }
  std::size_t offset = k_header;
  int w = width;
  int hh = height;
  for (std::uint32_t i = 0; i < mip_count; ++i) {
    MipLevel m;
    m.width = w;
    m.height = hh;
    m.offset = offset;
    if (block_bytes(format) != 0) {
      const std::size_t bw = static_cast<std::size_t>(std::max(1, (w + 3) / 4));
      const std::size_t bh = static_cast<std::size_t>(std::max(1, (hh + 3) / 4));
      m.row_pitch = bw * block_bytes(format);
      m.rows = static_cast<int>(bh);
    } else {
      m.row_pitch = static_cast<std::size_t>(w) * pixel_bytes(format);
      m.rows = hh;
    }
    m.size = m.row_pitch * static_cast<std::size_t>(m.rows);
    if (offset + m.size > file.size()) {
      error = "DDS file is truncated";
      return false;
    }
    out.mips.push_back(m);
    offset += m.size;
    w = std::max(1, w / 2);
    hh = std::max(1, hh / 2);
  }
  out.format = format;
  out.width = width;
  out.height = height;
  out.bytes = std::move(file);
  return true;
}

bool load_dds(const std::string& path, Texture& out, std::string& error) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    error = "cannot open " + path;
    return false;
  }
  std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
  if (!parse_dds(std::move(bytes), out, error)) {
    error = path + ": " + error;
    return false;
  }
  return true;
}

bool decode_bc_channel(const Texture& tex, int channel,
                       std::vector<std::uint8_t>& out) {
  if (tex.empty()) {
    return false;
  }
  const bool bc4 = tex.format == TexFormat::Bc4;
  const bool bc5 = tex.format == TexFormat::Bc5;
  if (!(bc4 && channel == 0) && !(bc5 && (channel == 0 || channel == 1))) {
    return false;
  }
  const MipLevel& m = tex.mips[0];
  out.assign(static_cast<std::size_t>(m.width) * m.height, 0);
  const std::size_t stride = block_bytes(tex.format);
  const int bw = (m.width + 3) / 4;
  const std::uint8_t* base = tex.level_data(0);
  std::uint8_t vals[16];
  for (int by = 0; by < m.rows; ++by) {
    for (int bx = 0; bx < bw; ++bx) {
      const std::uint8_t* blk =
          base + (static_cast<std::size_t>(by) * bw + bx) * stride +
          static_cast<std::size_t>(channel) * 8;
      bc4_block(blk, vals);
      for (int y = 0; y < 4; ++y) {
        const int py = by * 4 + y;
        if (py >= m.height) {
          break;
        }
        for (int x = 0; x < 4; ++x) {
          const int px = bx * 4 + x;
          if (px < m.width) {
            out[static_cast<std::size_t>(py) * m.width + px] = vals[y * 4 + x];
          }
        }
      }
    }
  }
  return true;
}

namespace {

/// Palette of one BC1 block and its 2-bit indices.
void bc1_block(const std::uint8_t* b, int pal[4][3], std::uint32_t& idx) {
  const std::uint32_t q0 = b[0] | (b[1] << 8);
  const std::uint32_t q1 = b[2] | (b[3] << 8);
  rgb565(q0, pal[0]);
  rgb565(q1, pal[1]);
  for (int c = 0; c < 3; ++c) {
    if (q0 > q1) {
      pal[2][c] = (2 * pal[0][c] + pal[1][c]) / 3;
      pal[3][c] = (pal[0][c] + 2 * pal[1][c]) / 3;
    } else {
      pal[2][c] = (pal[0][c] + pal[1][c]) / 2;
      pal[3][c] = 0;
    }
  }
  idx = rd32(b + 4);
}

}  // namespace

bool decode_bc1_rgb(const Texture& tex, std::size_t level,
                    std::vector<std::uint8_t>& out) {
  if (tex.format != TexFormat::Bc1 || level >= tex.mips.size()) {
    return false;
  }
  const MipLevel& m = tex.mips[level];
  return decode_bc1_region(tex, level, 0, 0, m.width, m.height, out);
}

bool decode_bc1_region(const Texture& tex, std::size_t level, int x0, int y0,
                       int w, int h, std::vector<std::uint8_t>& out) {
  if (tex.format != TexFormat::Bc1 || level >= tex.mips.size() || w <= 0 || h <= 0) {
    return false;
  }
  const MipLevel& m = tex.mips[level];
  out.assign(static_cast<std::size_t>(w) * h * 3, 0);
  const int bw = (m.width + 3) / 4;
  const std::uint8_t* base = tex.level_data(level);
  int cached_bx = -1;
  int cached_by = -1;
  int pal[4][3] = {};
  std::uint32_t idx = 0;
  for (int y = 0; y < h; ++y) {
    const int py = std::clamp(y0 + y, 0, m.height - 1);
    for (int x = 0; x < w; ++x) {
      const int px = (((x0 + x) % m.width) + m.width) % m.width;
      const int bx = px / 4;
      const int by = py / 4;
      if (bx != cached_bx || by != cached_by) {
        bc1_block(base + (static_cast<std::size_t>(by) * bw + bx) * 8, pal, idx);
        cached_bx = bx;
        cached_by = by;
      }
      const int i = (px & 3) + 4 * (py & 3);
      const int* c = pal[(idx >> (2 * i)) & 3u];
      std::uint8_t* o = out.data() + (static_cast<std::size_t>(y) * w + x) * 3;
      o[0] = static_cast<std::uint8_t>(c[0]);
      o[1] = static_cast<std::uint8_t>(c[1]);
      o[2] = static_cast<std::uint8_t>(c[2]);
    }
  }
  return true;
}

}  // namespace gsg::terrain
