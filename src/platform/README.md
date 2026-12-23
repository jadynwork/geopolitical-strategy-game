# Platform + DirectX 12 window (`gsg_blank`)

Win32 windowing (`gsg::platform`), DirectX 12 present (`gsg::render`), and
`gsg_blank`, the game executable: main menu, country select, the globe with
country and region borders, the play pages (Globe, Policy, Military,
Diplomacy, Trade), the war room, the region view and the tactical battle
screen. Saves are `GSGSAVE` v48 in `gsg_save.txt`.

## What you should see on a Windows PC

1. Build with MSVC (see below). The game reads `data/` from the source tree
   it was built from.
2. Run `gsg_blank.exe`: the main menu with New Game, Load Game and Quit.
3. **New Game** opens a searchable country list. Picking one starts on that
   country as the player country (kept in saves).
4. **Load Game** loads `gsg_save.txt` if present; otherwise the menu says no
   save exists.
5. In-game: drag to orbit, wheel to zoom, click to select a country or
   region. Zooming all the way in, or clicking a company, opens the region
   view; `Esc` or zooming out returns to the globe. `V` opens the tactical
   view of the region in view. The full key list is in the root README and
   on screen with `H`.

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

`gsg::platform`, `gsg::render`, `gsg::globe`, `gsg::borders`, `gsg::terrain`,
`gsg::sim`, `gsg::ui`, `gsg::warroom`, `gsg::tacmap` and `gsg::tactical` (plus
draw and text). Data paths are compiled in as `GSG_BORDERS_MANIFEST`,
`GSG_DEFAULT_WORLD_DIR` and `GSG_TERRAIN_DIR`.

`gsg_globe_snapshot` renders the real DX12 globe and region view on the WARP
adapter to image files, so map changes can be reviewed without a GPU. CI runs
it and uploads the `globe-snapshots` artifact. It exits with an error if the
player's outline shows through the globe from the far side.

## Layout

| Path | Role |
|------|------|
| `include/gsg/platform/window.hpp` | Win32 window API (pointer, keys, text input) |
| `src/window.cpp` | Create / pump / resize / close |
| `src/blank_main.cpp` | Entry point: opens the window, shows the loading screen, starts `GameApp` |
| `src/startup.cpp` | What loads before the menu: borders, region outlines, terrain, world roster |
| `src/game_app.hpp`, `src/game_app.cpp` | `GameApp`: the state the screens share, setup, the frame loop, picking places on the globe |
| `src/menu_screens.cpp` | Main menu and country list: new game, load |
| `src/play_screen.cpp` | Play screen input: time, threats and offers, keys, HUD pages and pop-ups, moving the globe |
| `src/play_draw.cpp` | Drawing the play screen: globe, region view labels, war-room map, HUD |
| `src/battle_layer.cpp` | The tactical battle while one is open |
| `src/globe_scene.cpp` | Globe GPU uploads (borders, highlights, space backdrop) and the CPU fallback frame |
| `src/region_view.cpp` | Region view: bird's-eye camera over one region's sector map |
| `src/map_render.cpp` | Glue between terrain packs, the map camera and the DX12 globe |
| `src/globe_snapshot_main.cpp` | `gsg_globe_snapshot`: offscreen WARP renders for review |

## Not in this folder yet

The root `CMakeLists.txt` does not build this folder; build it standalone as
above. The tactical battle is drawn by the software rasterizer in
`src/tactical` and presented here, not by DirectX 12.
