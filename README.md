# Geopolitical strategy game

Phase 0 foundation: a **headless, deterministic simulation core** (game clock + RNG + save/load). No renderer, window, globe, UI, economy, politics, or battles yet.

## Requirements

- CMake 3.20+
- A C++20 compiler
  - **Windows:** MSVC with Visual Studio Community 2026 (CMake generator `Visual Studio 18 2026`)
  - **Linux / CI:** g++ 10+ or clang++ 12+ (standard library only; no game engines or media libraries)

## Layout

| Path | Role |
|------|------|
| `src/sim/` | Simulation library (`gsg::sim`) — clock, RNG, save/load |
| `src/app/` | Small headless executable that advances day ticks |
| `tests/` | Tiny home-grown test harness + CTest |
| `data/`, `src/data/` | Reserved for a parallel world-data effort — **not** part of this build yet |

CMake leaves a commented hook in the top-level `CMakeLists.txt` for adding a future `src/data` library without coupling Phase 0 to it.

## Configure, build, and test (Windows / MSVC)

From a **x64 Native Tools** / Developer PowerShell for VS 2026, in the repo root:

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64 -DGSG_BUILD_TESTS=ON
cmake --build build --config Release --parallel
ctest --test-dir build --output-on-failure -C Release
```

Headless runner (Release output path under the VS multi-config tree):

```powershell
.\build\src\app\Release\gsg_headless.exe --days 30 --speed 1 --seed 1
.\build\src\app\Release\gsg_headless.exe --days 10 --save save.txt
.\build\src\app\Release\gsg_headless.exe --load save.txt --days 10
```

## Configure, build, and test (Linux)

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DGSG_BUILD_TESTS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/src/app/gsg_headless --days 30 --speed 1 --seed 1
```

## Simulation notes

- **Time:** continuous calendar dates are advanced as discrete **day ticks**. `pause` and `speed` are inputs to how many ticks run per step (`GameClock::advance_step`).
- **RNG:** `DeterministicRng` (xorshift64*) with an explicit seed and serializable 64-bit state. Same seed + same inputs ⇒ same results.
- **Save format:** simple versioned text (`GSGSAVE`) covering clock + RNG state only.

## CI

GitHub Actions builds and runs tests on Linux (g++) and Windows (MSVC, generator `Visual Studio 18 2026`).
