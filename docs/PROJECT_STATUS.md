# Project status

Last updated: 2026-12-17 (on the owner's PC, Desktop clone).
Last audited commit: `f4917361300a47bef61f094a4a0de53505c56420` (`integration/playable-build`). Reconciliation audits: `docs/audits/05-pr-reconciliation.md`, `docs/DESIGN.md` (status table and maturity matrix).

## Baseline
- Working copy: `C:\Users\there\Desktop\geopolitical-strategy-game`, a fresh clone made 2026-12-17.
- Working branch: `integration/playable-build` @ `f491736`, 33 ahead / 0 behind `main` @ `598b4be`.
- Infra branch: `audit/claude-infra` (cut from `f491736`; docs and Claude Code config only).
- Old clones in `C:\Users\there\source\repos`: one main clone plus 4 worktrees. No unpushed commits, stashes or tracked edits. Only untracked screenshots remain (see `VERIFICATION_LOG.md`).

## Toolchain (local)
- CMake 4.4.4
- Visual Studio Community 2026 18.13.1 (18.13.12511.8), MSVC 14.52.37025, generator "Visual Studio 18 2026"
- `gh` CLI: not installed. `claude` CLI: not on PATH (desktop app only).

## Validation state (local run, 2026-12-17, Release x64)
| Suite | Command (build dir) | Exit | Result |
|---|---|---|---|
| Root configure + build | `cmake -S . -B build/root ... -DGSG_BUILD_TESTS=ON`, `cmake --build build/root --config Release --parallel` | 0 / 0 | compiled. 41 C4996 (`getenv` in tests) warnings |
| Root ctest | `ctest --test-dir build/root -C Release --output-on-failure` | 8 | `gsg_data_loader` passed. `gsg_tests` **failed: 436 passed, 1 failed** (`default_sliders_five_year_economy_stays_in_bounds`, KI-017) |
| Headless smoke | `build/root/src/app/Release/gsg_headless.exe --days 10 --speed 2 --seed 1` | 0 | ran 10 days, 195 countries, 1,121 regions |
| Platform gsg_blank | `cmake -S src/platform -B build/platform`, `--target gsg_blank` | 0 / 0 | compiled (`build/platform/Release/gsg_blank.exe`). 2 warnings (C4456 `play_hud.cpp:225`, C4324 `globe_gpu.cpp:1006`). Not launched by Claude, so DX12 behavior is unverified |
| src/text | standalone configure/build/ctest | 0/0/0 | 1/1 passed |
| src/ui | standalone | 0/0/0 | 2/2 passed |
| src/draw | standalone | 0/0/0 | 3/3 passed |
| src/globe | standalone | 0/0/0 | 5/5 passed |
| src/borders | standalone | 0/0/0 | 1/1 passed (`gsg_borders_load`) |
| src/data | standalone | 0/0/0 | 1/1 passed |

The build used `build/root` rather than `build/` for the root project, so the platform and lib build dirs sit beside it. Logs are in `build/logs/` (gitignored).

## Current priorities
1. Decide on the failing economy horizon test (KI-017): a regression or an outdated bound.
2. Integrate AI budgets (`ad1b89d`, PR #7). It merges cleanly.
3. Close superseded PRs (#1, #2, #3, #6, #9) after the owner approves; decide the borders data-size approach (#5).
