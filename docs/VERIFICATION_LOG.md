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
