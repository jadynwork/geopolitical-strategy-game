# Development guide

## 1. Toolchain [from CI at f491736; local versions PENDING]
- Windows, Visual Studio 2026 (CMake generator "Visual Studio 18 2026", x64), MSVC flags `/W4 /permissive-`.
- C++20; CMake ≥ 3.20 per root file (a newer CMake is needed for the VS 2026 generator: record yours).
- Linux CI uses g++ for root targets (platform is Windows-only).
- Third-party libraries: none found in CMake besides Threads [PENDING confirm].
- No `CMakePresets.json` in the repo; `CMakeUserPresets.json` is gitignored.
- Fill in after T-003: VS version ___ · MSVC ___ · Windows SDK ___ · CMake ___ · Claude Code ___.

## 2. Commands
See `CLAUDE.md` "Build and test". Logs go to `build/logs/` (`build/` is gitignored).

## 3. Validation matrix [config checked f491736]
| Layer | Target / test | Root CI (`ci.yml`) | Windows platform workflow | Notes |
|---|---|---|---|---|
| Sim (unit + determinism) | `gsg_tests` (≈54 test files in `tests/`) | push to main, all PRs | – | not on integration pushes |
| Data loader | `gsg_data_loader` | push to main, all PRs (root + standalone) | – | |
| Save/load | inside `gsg_tests` (`test_save_load.cpp`) | as sim | – | |
| Headless smoke | `gsg_headless --days 10 --speed 2 --seed 1` | as sim | – | |
| Text / UI / draw | `gsg_text_tests`, `gsg_ui_tests`, `gsg_draw_tests` | – | every push and PR | |
| Globe CPU | `gsg_globe_cpu` | – | every push and PR | includes source-scanning tests |
| Borders | `gsg_borders_load` | – | – | not run anywhere |
| Platform build | `gsg_blank` | – | every push and PR | compile only |
| Interactive DX12/UI | manual | – | – | owner |
| Performance | to create | – | – | |
| Sanitizers / static analysis / format check | none found | – | – | [PENDING confirm] |

## 4. Agents, parallelism, models, context
See `docs/AGENT_ARCHITECTURE.md`.

## 5. Git workflow
Base `integration/playable-build`. Branches `feature|fix|refactor|audit|integrate/<name>`. PRs target integration and follow `pull-request-preparation`. Owner approves every merge. No force-push, no history rewrite, no commits to `main`.
