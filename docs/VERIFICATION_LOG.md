# Verification log

## 2026-12-17, read-only check of the public GitHub repo (prepared before migration)
Method: anonymous shallow `git clone` of https://github.com/jadynwork/geopolitical-strategy-game into a cloud sandbox, `git fetch --depth=200` of three branches, then `git`, `grep`, `wc`, `sed` on files. Nothing was built, run, pushed, or modified. The GitHub API (PRs) was not available, so PR state is unverified. The owner's local clone was not accessible.

| Prior-audit claim | Result | Evidence |
|---|---|---|
| Branch `combined` not found | confirmed | not in `git branch -r` |
| integration at `f4917361…`, 33 ahead / 0 behind main | confirmed | `git rev-list --left-right --count origin/main...origin/integration/playable-build` → `0 33` |
| `ad1b89d` AI budgets missing from integration | confirmed | not an ancestor; `apply_ai_governments` absent; head of `cursor/economy-contributions-45c6` |
| `ad1b89d` touches the 5 listed files | confirmed, plus `tests/CMakeLists.txt` | `git show --stat` (6 files, +639) |
| `parse_double` lacks finite check | confirmed in code | `src/data/src/loader.cpp:98-103` |
| `src/data/src/save.cpp` | path wrong: it's `src/sim/src/save.cpp`; it does check `isfinite` (`:85`) | file listing |
| Save writes v41, README says v40 | partly: README says v41 in 3 places and has 5 stale "stays v40" lines | `README.md` |
| Root CI on main pushes + PRs; Windows workflow on all pushes | confirmed | workflow `on:` blocks |
| `world_state.cpp` ~105 KB | confirmed 104,727 B, 2,700 lines | `wc` |
| `blank_main.cpp` ~75 KB, ~1,931 lines | confirmed 75,081 B, 1,930 lines | `wc` |
| Nested trade loops | confirmed structure; cost unmeasured | `world_state.cpp:2411-2520` |
| ~195 countries, ~1,121 regions | confirmed counts in data files | grep `[country]` header text / `[region]` blocks |
| Personnel data to 2020, spending to 2025 | confirmed in SOURCES.md | `data/world/roster/SOURCES.md` |
| Population totals mismatch | not supported by SOURCES.md text; PENDING data check | SOURCES.md |
| Highlight files present | `highlight.hpp` confirmed; `highlight.cpp` not separately checked | listing |
| Nine open PRs #1–#10 | PENDING (no API); nine `cursor/*` branches exist | `git branch -r` |

## 2026-12-17, local checks on the owner's PC
Method: fresh clone at `C:\Users\there\Desktop\geopolitical-strategy-game`, Release x64 builds, logs in `build/logs/`. Code was read only. No game code was changed.

| Check | Result | Evidence |
|---|---|---|
| integration HEAD | `f4917361300a47bef61f094a4a0de53505c56420`, 33 ahead / 0 behind main | `git rev-parse`, `git rev-list --left-right --count` |
| Old clones (`source/repos`: main clone plus worktrees gsg-10, gsg-hl, gsg-play, gsg-ui) | no unpushed commits, no stashes, no tracked edits. Untracked: gsg-10 31 PNG, gsg-hl 5 PNG, gsg-play 29 PNG + `space_preview.ppm` + `update_and_launch.bat`, gsg-ui 24 PNG. gsg-hl HEAD `7fa8d83` = PR #9 head; gsg-ui HEAD `3ec0b21` is on integration | `git log --branches --not --remotes`, `git status --short` |
| Root build | compiled | `build/logs/root-build.log` |
| Root ctest | exit 8: `gsg_tests` 436 passed, 1 failed (`default_sliders_five_year_economy_stays_in_bounds`, "AFG year 1 treasury collapsed or ran away from GDP") | `build/logs/root-ctest.log` |
| Headless smoke | exit 0 | `build/logs/root-smoke.log` |
| gsg_blank | compiled, not run | `build/logs/platform-build.log` |
| text/ui/draw/globe/borders/data standalone | all exit 0, all tests passed | `build/logs/*-ctest.log` |
| PR #7 `ad1b89d` vs integration | merges cleanly | `git merge-tree --write-tree` exit 0 |
| `parse_double` path claim | `save.cpp` is in `src/sim` (unchanged from the remote check) | file listing |

### Open PRs (public GitHub API, 2026-12-17)
| PR | Head → base | Title |
|---|---|---|
| #10 | cursor/open-world-data-335d → main | Replace roster placeholders with open demographic and economic data |
| #9 | cursor/country-selection-highlight-86c7 → main | Restore the selected country highlight on the globe |
| #8 | cursor/interface-panels-2c18 → main | Lay out the in-game inspector, policy, and diplomacy panels |
| #7 | cursor/economy-contributions-45c6 → main | Scale the simulation budget with GDP and population |
| #6 | cursor/build-1-0-menu-40e6 → cursor/dx12-blank-window-2c18 | Build 1.0: combine globe, simulation, and basic menu |
| #5 | cursor/geoboundaries-borders-9b11 → cursor/dx12-blank-window-2c18 | Add geoBoundaries gbOpen borders dataset and C++20 loader |
| #3 | cursor/dx12-blank-window-2c18 → cursor/phase0-simulation-foundation-45c6 | Win32 window and DirectX 12 blank clear |
| #2 | cursor/phase0-simulation-foundation-45c6 → main | Phase 0: simulation foundation + world data loader |
| #1 | cursor/world-data-layer-2c18 → main | World content data format and C++20 loader |
No PR exists for `integration/playable-build`. Per-PR classification: `docs/audits/05-pr-reconciliation.md`.
