# CPU framebuffer + UI painter

RGBA8 image buffer with clear, clipped filled rectangles, text coverage blits,
and painting a small `gsg::ui` tree. Writes **PPM (P6)** with our own encoder —
no image libraries.

## Sample image

`samples/ui_demo.ppm` — panel + “Demo UI” label + hovered **Start** button.

Regenerate:

```bash
cmake -S src/draw -B build/draw -DCMAKE_CXX_COMPILER=g++
cmake --build build/draw
./build/draw/gsg_draw_sample src/draw/samples/ui_demo.ppm
```

## Standalone build / tests

```bash
cmake -S src/draw -B build/draw -DCMAKE_CXX_COMPILER=g++
cmake --build build/draw
ctest --test-dir build/draw --output-on-failure
```

## Later DirectX 12

Upload `Image::bytes()` (or a cropped UI atlas) as an `R8G8B8A8_UNORM`
texture via `gsg::render` and composite over the swap-chain clear. Not done
here — this layer stays GPU-free for Linux checks.

Out of scope: window input wiring, globe, economy, battles, root CMake edits.
