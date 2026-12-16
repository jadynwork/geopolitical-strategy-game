# Platform + DirectX 12 window (CPU globe + borders)

Win32 windowing (`gsg::platform`), DirectX 12 present (`gsg::render`), and
`gsg_blank`: the CPU shaded globe with **ADM0 country borders**, orbit, click
pick, and a status panel.

## What Jadyn should see on a Windows PC

1. Build with MSVC (see below). Requires `data/borders` packs in the repo.
2. Run `gsg_blank.exe`.
3. A window titled **Geopolitical Strategy Game** opens at 1280×720.
4. The client shows the **CPU shaded globe** with country outlines, uploaded
   each frame as a DX12 texture copy — not a GPU globe shader.
5. **Drag** with the left mouse button to orbit; **mouse wheel** to zoom.
   Borders refresh when the drag ends (projected overlays are cached).
6. Press **R** or **1** to toggle first-level **region (ADM1)** borders
   (lighter / thinner). Country borders stay on.
7. **Space** pauses/resumes simulation time (starts paused). **2** / **3** /
   **4** set speed to 1 / 7 / 30 days per second; **+** / **-** cycle presets.
   The status panel shows date, PAUSED/PLAY, and speed.
8. **Click** (without dragging) picks a point: a red marker appears, the
   selected **country outline** highlights in amber, and the status panel shows
   latitude/longitude plus **country** and **ADM1 region** names (or ids).
   Ocean clicks show **Ocean** and clear the highlight. A miss clears both.
9. Resize keeps the globe filling the client; **X** / Alt+F4 exits cleanly.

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

### Libraries linked by `gsg_blank`

`gsg::platform`, `gsg::render`, `gsg::globe`, `gsg::borders` (plus draw/ui/text
via globe). Manifest path is compiled in as `GSG_BORDERS_MANIFEST`.

## Layout

| Path | Role |
|------|------|
| `include/gsg/platform/window.hpp` | Win32 window API (click vs drag) |
| `src/window.cpp` | Create / pump / resize / close |
| `src/blank_main.cpp` | Globe + borders + pick + present loop |
| `../globe` | Shade, pick, border overlay cache |
| `../borders` | ADM0 loader (imported unchanged) |
| `../../data/borders` | geoBoundaries packs (imported unchanged) |

## Out of scope here

Simulation tick on the render thread, tactical battles, editing border packs,
root CMake.
