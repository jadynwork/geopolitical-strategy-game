#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gsg::terrain {

/// DXGI format ids used by the terrain packs (values match DXGI_FORMAT).
enum class TexFormat : std::uint32_t {
  Unknown = 0,
  Rgba8 = 28,  ///< DXGI_FORMAT_R8G8B8A8_UNORM
  R16 = 56,    ///< DXGI_FORMAT_R16_UNORM
  Bc1 = 71,    ///< DXGI_FORMAT_BC1_UNORM
  Bc4 = 80,    ///< DXGI_FORMAT_BC4_UNORM
  Bc5 = 83,    ///< DXGI_FORMAT_BC5_UNORM
};

/// One mip level inside `Texture::bytes`.
struct MipLevel {
  int width = 0;
  int height = 0;
  std::size_t offset = 0;     ///< Byte offset into `bytes`
  std::size_t size = 0;       ///< Bytes in this level
  std::size_t row_pitch = 0;  ///< Bytes per row (per block row when compressed)
  int rows = 0;               ///< Rows (block rows when compressed)
};

/// A DDS file loaded whole (DX10 header only; written by data/terrain/tools).
struct Texture {
  TexFormat format = TexFormat::Unknown;
  int width = 0;
  int height = 0;
  std::vector<MipLevel> mips;
  std::vector<std::uint8_t> bytes;

  [[nodiscard]] bool empty() const noexcept { return mips.empty(); }
  [[nodiscard]] const std::uint8_t* level_data(std::size_t level) const noexcept {
    return bytes.data() + mips[level].offset;
  }
};

/// Bytes per 4x4 block for BC formats, 0 otherwise.
[[nodiscard]] std::size_t block_bytes(TexFormat f) noexcept;
/// Bytes per pixel for uncompressed formats, 0 otherwise.
[[nodiscard]] std::size_t pixel_bytes(TexFormat f) noexcept;

/// Load a DDS file. Returns false and fills `error` on failure.
[[nodiscard]] bool load_dds(const std::string& path, Texture& out,
                            std::string& error);

/// Parse an in-memory DDS image.
[[nodiscard]] bool parse_dds(std::vector<std::uint8_t> file, Texture& out,
                             std::string& error);

/// Decode one channel of mip 0 to 8-bit: BC4 (channel 0) or BC5 (0 = red,
/// 1 = green). Output is width*height bytes, row-major.
[[nodiscard]] bool decode_bc_channel(const Texture& tex, int channel,
                                     std::vector<std::uint8_t>& out);

/// Decode BC1 mip `level` to RGB8 (width*height*3 bytes).
[[nodiscard]] bool decode_bc1_rgb(const Texture& tex, std::size_t level,
                                  std::vector<std::uint8_t>& out);

/// Decode a window of BC1 mip `level` to RGB8 (w*h*3 bytes). x wraps around
/// the texture (longitude), y is clamped.
[[nodiscard]] bool decode_bc1_region(const Texture& tex, std::size_t level,
                                     int x0, int y0, int w, int h,
                                     std::vector<std::uint8_t>& out);

}  // namespace gsg::terrain
