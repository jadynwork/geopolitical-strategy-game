# Architecture

Status: skeleton built from CMake files at `f491736` [checked f491736]. Module responsibilities beyond the target graph are [PENDING] the audit (lane 10).

## CMake targets and links
```mermaid
flowchart LR
  data[gsg_data<br/>src/data] --> sim[gsg_sim<br/>src/sim]
  sim --> headless[gsg_headless<br/>src/app]
  sim --> tests[gsg_tests<br/>tests/]
  text[gsg_text] --> ui[gsg_ui]
  sim -. optional .-> ui
  ui --> draw[gsg_draw]
  text --> draw
  draw --> globe[gsg_globe]
  borders[gsg_borders]
  render[gsg_render]
  platform[gsg_platform] --> blank[gsg_blank.exe WIN32]
  render --> blank
  globe --> blank
  borders --> blank
  sim --> blank
  ui --> blank
  draw --> blank
```
- Root `CMakeLists.txt` builds only data, sim, app, tests (C++20, CMake ≥ 3.20).
- `src/platform/CMakeLists.txt`, configured standalone, pulls in data, sim, text, ui, draw, borders, globe, render and builds `gsg_blank` (Windows only).
- `gsg_globe_tests` reads `src/render/src/globe_gpu.cpp` and `src/platform/src/blank_main.cpp` as text (`GSG_GLOBE_GPU_SRC`, `GSG_BLANK_MAIN_SRC`): source-scanning tests. Purpose and brittleness [PENDING].

## Layers (to confirm)
Data loads `.gsd` world files → `WorldState` → `Simulation` advances days/months → save/load serialises (`GSGSAVE` v41) → globe CPU libs do geometry, picking, highlight → render/platform present via DX12 and host UI.

## Open questions for the audit
Module responsibilities inside `world_state.cpp` (2,700 lines) and `blank_main.cpp` (1,930); circular or hidden coupling; staged split proposal.
