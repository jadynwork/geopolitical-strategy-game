# Audit 05: PR reconciliation against integration/playable-build

- Date: 2026-12-17
- Baseline: `origin/integration/playable-build` @ `f491736`
- Method: read-only. Used `git cherry -v`, then compared each file the branch touches (blob at the branch tip vs. blob on integration), checked commit subjects against integration history, and ran `git merge-tree --write-tree` to find conflicts. For phase0 the check compared trees, not single commits. No branch was changed, merged or closed.

## Summary

| PR | Branch | Unique commits | Classification | Merge-tree vs integration | Recommendation |
|---|---|---|---|---|---|
| #9 | cursor/country-selection-highlight-86c7 | 1 (`7fa8d83`) | Already integrated in another form | Conflicts: `src/globe/tests/test_globe.cpp`, `src/platform/src/blank_main.cpp` | Close as superseded by `fabf656` |
| #7 | cursor/economy-contributions-45c6 | 1 (`ad1b89d`) | Unique and valuable | Clean (no conflicts) | Cherry-pick onto a `feature/ai-governments` branch, run the full suite, then integrate |
| #5 | cursor/geoboundaries-borders-9b11 | 13 + 1 merge | Unique and valuable code, but the data is too large | Clean | Rework: take the code (neighbors, segments, LOD, fills) without the ~2.5 GB of generated sidecars |
| #3 | cursor/dx12-blank-window-2c18 | 3 | 2 superseded, 1 possibly unique (`7f19ab6`, LOD GPU borders) | Conflicts: `blank_main.cpp`, `globe_gpu.hpp/.cpp`, `renderer.hpp` | Close the PR. Re-evaluate the `7f19ab6` LOD idea only if drag performance is a measured problem |
| #2 | cursor/phase0-simulation-foundation-45c6 | 79 | 72 integrated (squashed into `fa5a547`); the last 7 are unique | Conflicts in 50+ files | Close the PR. Port the budget-effects readout later if the cause-chain UI needs it |
| #1 | cursor/world-data-layer-2c18 | 1 (`d40c8f2`) | Superseded | Conflicts in all 5 data-loader files | Close as superseded |
| #6 | cursor/build-1-0-menu-40e6 | 0 | Fully in main and integration | n/a | Close as merged in another form |
| #8 | cursor/interface-panels-2c18 | 0 (vs integration) | Fully in integration | n/a | Closes when integration merges to main |
| #10 | cursor/open-world-data-335d | 0 (vs integration) | Fully in integration | n/a | Closes when integration merges to main |

The `git cherry` patch-ids differ for every commit listed, so "integrated" below means the same files and features exist on integration, checked at file level.

## #9: country selection highlight (`7fa8d83`)
- **What it adds:** draws the selected country as its own triangle-mesh shell (a warm fill, an amber country ribbon and a cyan region ribbon), because PSLine discarded the old highlight lines at radius 1.003/1.004. It adds `src/globe/include/gsg/globe/highlight.hpp`, `src/globe/src/highlight.cpp` and renderer upload/clear calls. It touches 9 files.
- **Evidence:** 7 of the 9 files are byte-identical on integration (`highlight.hpp/.cpp`, renderer, globe_gpu and CMake). Integration added them in `fabf656` "Draw the selected country as a warm fill and amber outline". All 325 lines the commit adds to `test_globe.cpp` exist on integration. In `blank_main.cpp`, 73 of its 86 added lines exist on integration. The other 13 are comments and argument-wrapping differences.
- **Conflicts:** `src/globe/tests/test_globe.cpp` and `src/platform/src/blank_main.cpp`.
- **Recommendation:** close as superseded. Nothing would be lost.

## #7: AI government budgets (`ad1b89d`)
- **What it adds (639 lines):**
  - `GovernmentPersonality`, one of growth, austerity, populist or militarist, picked by a stable hash of the ISO code and not saved.
  - `WorldState::apply_ai_governments()`. Once a month, every country except the player nudges its tax and spending sliders by at most 0.02. The signals are deficit, debt/GDP, inflation, unemployment, approval, shortages and growth.
  - About 20 `k_ai_*` constants in `EconomyParams`.
  - A call on month rollover in `Simulation::tick_one_day()` (`src/sim/src/simulation.cpp`).
  - 4 lines in `blank_main.cpp`.
  - `tests/test_ai_government.cpp` (272 lines).
- **Why it's missing:** integration merged economy-contributions at `199a8f9` and `cf69bb2` (18:42 and 18:48 UTC). `ad1b89d` was committed at 19:00 UTC, after both merges.
- **Conflicts:** none. `git merge-tree` exits 0. It touches `world_state.hpp/.cpp`, `simulation.cpp`, `blank_main.cpp` and `tests/CMakeLists.txt`.
- **Design check:** the design's AI section ("same rules and economy as the player"; "every decision logs its reason") is a Proposal. This commit follows the same rules, but it does not log reasons. Flag that for Jadyn.
- **Risk:** it changes simulation behavior for all non-player countries from the first month on. Determinism and save tests must be re-run, and it needs a `DECISIONS.md` entry before integration.
- **Recommendation:** cherry-pick onto `feature/ai-governments` cut from integration, then build and run ctest. This is the cheapest high-value integration.

## #5: geoBoundaries borders (13 commits + 1 merge)
- **What it adds:**
  - Code in `src/borders`, about 7,075 lines: land-neighbor graph for ADM0 and ADM1 (`neighbors.cpp`), lat/lon containment, interior label points, Visvalingam-Whyatt LOD1/LOD2 packs, ring bounding caps, deduplicated segments with side naming, per-country and per-region segment indexes, and in-tree ear-clip fill meshes. It includes 9 tools and 940 lines of tests.
  - Data: 125 new files under `data/borders/`.
- **Evidence:**
  - None of the 125 data files exist on integration.
  - For `neighbor`, `lod1`, `fill_mesh` and `segment`, grep finds far fewer hits on integration (`neighbor` 67 vs 3; `segment` 410 vs 82).
  - `data/borders` is about 2.88 GB on the branch and about 337 MB on integration.
- **Conflicts:** none. `git merge-tree` exits 0.
- **Value:** the neighbor graph is a prerequisite for adjacency in war, secession and trade. Fills, segments and LOD help rendering.
- **Risk:** merging would add about 2.5 GB of binary sidecars to history, which permanently bloats every clone.
- **Recommendation:** rework. Port the code and tests, have the tools regenerate the sidecars locally or in CI, and store only small outputs, or use Git LFS. Decide this with Jadyn before anyone merges.

## #3: DX12 blank window (3 commits)
- `b8aa1a3` "Stencil-mask globe borders": superseded by `450a5a0`, `84c0eb7` and `d210b27` on main/integration, which do depth+stencil limb handling.
- `3c1a96e` "Keep the sun in frame": superseded, and the approach was reversed. `d210b27` says "drop sun screen slide".
- `7f19ab6` "Speed up mid-drag frames with LOD GPU borders" (+325/−86 in 6 files): possibly unique. Integration has an older CPU-side LOD (`f98311b`), and grep for `lod` finds 92 hits on the branch vs 41 on integration [PENDING: profile before deciding].
- **Conflicts:** `blank_main.cpp`, `globe_gpu.hpp`, `globe_gpu.cpp` and `renderer.hpp`. PR #3 is the base of the stale stack #3 → #5/#6.
- **Recommendation:** close the PR. Keep the branch for reference until the LOD question is settled.

## #2: Phase 0 simulation foundation (79 commits)
- **Tree comparison:** the `src/sim` tree at phase0 commit `032c873` ("Add player country persistence and compact country summary", the 72nd unique commit) is identical to the `src/sim` tree in `fa5a547` ("Combine globe, simulation, and basic menu for build 1.0"). Integration contains `fa5a547`. So commits 1–72 were squashed into build 1.0, and integration has evolved past them (world_state.cpp is 1,812 lines on phase0 vs 2,700 on integration).
- **Unique remainder (`2ec2335`..`af3880a`, 7 commits, +1,758 lines):** a simulation-level player-action API (`apply_player_action`, domestic budget action, tax/stability, education/healthcare, stance controls), a budget readout of daily effects (`report.cpp`), `make_player_decision_state`, and the `--report` additions in `src/app/main.cpp`. It brings 6 test files: `test_budget_readout`, `test_player_actions`, `test_player_decision_state`, `test_player_education_healthcare`, `test_player_stance` and `test_player_tax_stability`.
- **What integration does instead:** the decisions panel (`src/platform/src/blank_main.cpp:610-690`, `apply_decision_value`) calls the per-slider `WorldState::set_*` setters, which return `bool` (`src/sim/include/gsg/sim/world_state.hpp:1165-1190`). Integration therefore already validates at the sim boundary. What it lacks is phase0's single player-action entry point, the budget-effects readout and the decision-state snapshot, along with their 6 test files.
- **Conflicts:** 50+ files. A merge or cherry-pick is not practical.
- **Recommendation:** close the PR. If the design's "cause chain always visible" goal needs the budget readout (`deb6a12`), port that piece onto integration as a new branch. The player-action wrapper is optional.

## #1: world data layer (`d40c8f2`)
- This is the first loader. It is also the first unique commit of phase0. Integration's `src/data` has evolved past it: all 5 touched files differ, and the other 5 are identical.
- **Recommendation:** close as superseded.
