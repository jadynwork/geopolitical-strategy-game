# CPU UI layer (retained rectangles)

Small retained UI: **panels**, **labels**, and **buttons** in pixel coordinates.
Standard library only — no ImGui or other UI frameworks.

Depends on `gsg::text` for label measurement and `gsg::sim` for
`SimTimeController` (wall-clock driver around `GameClock`). Does **not** read
Win32 messages or talk to DirectX; the caller passes `PointerInput` each frame.

## Simulation time (`sim_time.hpp`)

Wraps the existing discrete `gsg::GameClock`. Speed means **days per real
second** (presets 1 / 7 / 30). Starts **paused**. Call `update(dt)` each frame;
Space / speed keys are handled by the window and forwarded into this API.

## Behavior

| Widget | Bounds | Interaction |
|--------|--------|-------------|
| Panel | Caller rect | Hit-testable; no hover/press flags |
| Label | Size from `gsg::text::measure(text)`; origin set by caller | Hit-testable |
| Button | Caller rect + caption text | `hovered` / `pressed` from pointer |

Hit testing is deterministic: among visible widgets containing `(x, y)`, pick
the highest `z`; ties go to the later-inserted widget.

`Ui::update(pointer)` refreshes button hover/press from that hit test.
`pressed` means hovered and `primary_down`.

## Standalone build (Linux / g++)

```bash
cmake -S src/ui -B build/ui -DCMAKE_CXX_COMPILER=g++
cmake --build build/ui
ctest --test-dir build/ui --output-on-failure
```

## Later: window input + DirectX 12 draw

Not wired in this change. Intended path:

1. **Input:** `gsg::platform` window maps mouse move/button messages into
   `gsg::ui::PointerInput` and calls `Ui::update` each frame.
2. **Draw:** Walk `Ui::widgets()` back-to-front. For each visible widget,
   rasterize rectangles/text on the CPU (reuse `gsg::text::rasterize` for
   labels/button captions), then upload coverage or a UI atlas through
   `gsg::render` (DX12 texture / screen-space pass) over the swap-chain clear.

Keep this library OS- and GPU-agnostic so Linux can test layout and hit testing.

## Root CMake later

```cmake
add_subdirectory(src/text)
add_subdirectory(src/ui)
# target_link_libraries(<app> PRIVATE gsg::ui)
```

Out of scope: globe, economy, battles, GPU upload, root build edits.
