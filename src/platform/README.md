# Platform + blank DirectX 12 window

Win32 windowing (`gsg::platform`) and a first DirectX 12 clear (`gsg::render`),
with a small Windows executable `gsg_blank`. No UI, text, globe, or combat.

## What Jadyn should see on a Windows PC

1. Build with MSVC (see below).
2. Run `gsg_blank.exe`.
3. A window titled **Geopolitical Strategy Game** opens at 1280×720.
4. The client shows the **CPU shaded globe** (with faint wireframe + yellow
   test polyline), uploaded each frame as a DX12 texture copy — not a GPU
   globe shader.
5. **Drag** with the left mouse button to orbit; **mouse wheel** to zoom.
6. **Click** (without dragging) picks a point: a red marker appears and a
   corner status panel shows latitude/longitude (or clears on a miss).
7. Resize keeps the globe filling the client; **X** / Alt+F4 exits cleanly.

If no hardware DX12 adapter is present, the device falls back to WARP.

## Standalone build (this folder)

Does **not** require editing the root `CMakeLists.txt`. From an **x64 Native
Tools** / Developer PowerShell for VS 2026:

```powershell
cmake -S src/platform -B build/platform -G "Visual Studio 18 2026" -A x64
cmake --build build/platform --config Release --parallel
.\build\platform\Release\gsg_blank.exe
```

(Debug builds enable the D3D12 debug layer when the SDK supports it.)

## Root CMake integration later

When wiring into the repo root (do **not** do this in this PR if another agent
owns the root file), add after the existing `src/sim` block:

```cmake
option(GSG_BUILD_DX12_BLANK "Build Win32 + DirectX 12 blank window" ON)
if(WIN32 AND GSG_BUILD_DX12_BLANK)
  add_subdirectory(src/render)
  add_subdirectory(src/platform)
endif()
```

Order matters: `src/render` before `src/platform` when both are root
subdirectories (the platform executable links `gsg::render`). The standalone
`src/platform` project already `add_subdirectory`s `../render` itself.

### Libraries to link (already set in these CMake files)

| Target | Links |
|--------|--------|
| `gsg_platform` | `user32`, `gdi32` |
| `gsg_render` | `d3d12`, `dxgi`, `dxguid` |
| `gsg_blank` | `gsg::platform`, `gsg::render` (and thus the above) |

Headers use `UNICODE` / `_UNICODE`, `NOMINMAX`, and `WIN32_LEAN_AND_MEAN`.

## Layout

| Path | Role |
|------|------|
| `include/gsg/platform/window.hpp` | Win32 window API |
| `src/window.cpp` | Create / pump / resize / close |
| `src/blank_main.cpp` | `wWinMain` message + render loop |
| `../render/include/gsg/render/renderer.hpp` | DX12 clear API |
| `../render/src/renderer.cpp` | Device, swap chain, RTVs, present |

## Out of scope here

UI toolkit, text renderer, world globe, simulation tick on the render thread,
and tactical battles.
