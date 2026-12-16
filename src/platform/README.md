# Platform + DirectX 12 window (build 1.0)

Win32 windowing (`gsg::platform`), DirectX 12 present (`gsg::render`), and
`gsg_blank`: menu → live simulation on the globe with **ADM0 country borders**,
orbit, click pick, player `CountrySummary` HUD, and GSGSAVE v41 save/load.

## What Jadyn should see on a Windows PC

1. Build with MSVC (see below). Requires `data/borders` packs and
   `data/world/roster` in the repo.
2. Run `gsg_blank.exe` → **basic menu**: New Game, Load Game, Quit.
3. **New Game** opens a country list; picking one starts the globe with that
   country as `player_country` (persisted in saves).
4. **Load Game** loads `gsg_save.txt` if present (including saved player
   country); otherwise the menu says plainly that no save exists.
5. In-game: **drag** orbit, **wheel** zoom, **click** select country/region,
   **Space** / **2–4** / **+/-** pause and speed, **S** or **Save** writes
   `gsg_save.txt`, **Esc** or **Menu** returns to the menu, **X** quits.
6. Status panel shows selection plus a small player readout from
   `CountrySummary` (date/name, treasury, debt, GDP) — simulation values only.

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
