# CPU text renderer (Phase 0.5)

Built-in **5×7 monospaced bitmap font** for printable ASCII (`0x20`–`0x7E`),
plus measurement and CPU rasterization into an 8-bit coverage buffer.

No FreeType or DirectWrite. The bitmap glyphs live in `src/font.cpp` as our own
bitmasks. The TrueType text face is Inter (OFL). The icon face is a subset of
Tabler Icons (MIT, `data/fonts/tabler-icons-subset.ttf`, licence in
`data/fonts/LICENSE-Tabler-Icons.txt`). Icons are named in `gsg/text/icons.hpp`.

## API

| Piece | Role |
|-------|------|
| `lookup_glyph` / `glyph_or_missing` | Glyph lookup |
| `measure` | Advance width × height for a single line |
| `rasterize` | Draw into `CoverageBuffer` with clipping + max-blend |
| `load_icon_font_file` / `measure_icon` / `rasterize_icon` | Icon face, separate from the text face |

Constants: `k_glyph_width = 5`, `k_glyph_height = 7`, `k_glyph_advance = 6`.

## Standalone build (Linux / g++)

```bash
cmake -S src/text -B build/text -DCMAKE_CXX_COMPILER=g++
cmake --build build/text
ctest --test-dir build/text --output-on-failure
```

## Later connection to DirectX 12

This layer stops at an CPU `CoverageBuffer` (`uint8_t` per pixel, row-major).

A future GPU path (not in this change) would typically:

1. Rasterize UI/debug strings here on the CPU (or cache glyphs into an atlas).
2. Upload the coverage bytes (or an atlas texture) to a DX12 texture via
   `gsg::render` — e.g. `DXGI_FORMAT_R8_UNORM`.
3. Sample that texture in a simple fullscreen/quad or screen-space text pass
   over the existing swap-chain clear.

Do **not** upload from this library yet; keep `gsg::text` OS- and GPU-agnostic
so Linux CI can test it without a Windows SDK.

## Root CMake later

```cmake
add_subdirectory(src/text)
# target_link_libraries(<ui_or_debug_target> PRIVATE gsg::text)
```

Out of scope here: UI widgets, globe labels wiring, root build edits, GPU upload.
