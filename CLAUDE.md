# Geopolitical Strategy Game (GSG): Claude Code guide

C++20 geopolitical simulation: world data, daily/monthly sim, AI governments, save/load, a globe rendered with DirectX 12 (CPU globe libs plus a GPU path in `src/render`), and UI panels.
Repo: https://github.com/jadynwork/geopolitical-strategy-game. Working baseline: `integration/playable-build` (`main` is behind it).

Facts tagged **[checked f491736]** were read from the public repo at commit `f4917361300a47bef61f094a4a0de53505c56420` on 2026-12-17 but never built or run. Facts tagged **[PENDING]** are unverified. Re-check both on your machine, then remove the tag.

## Start of every session
1. Read `docs/NEXT_SESSION.md` (short). Read other docs only when the task needs them.
2. Run `git status`, `git branch -vv`, `git log --oneline -5`. Never assume the last session's state still holds.
3. Confirm one task and one owner in `docs/TASKS.md`. Load a skill only when its workflow is needed.

## Build and test (Windows, from CI) [checked f491736, not yet run locally]
Generator "Visual Studio 18 2026" needs VS 2026 and a CMake that knows it [PENDING local versions].
- Sim + data + headless runner: `cmake -S . -B build -G "Visual Studio 18 2026" -A x64 -DGSG_BUILD_TESTS=ON` → `cmake --build build --config Release --parallel` → `ctest --test-dir build -C Release --output-on-failure`
- Headless smoke: `build/src/app/Release/gsg_headless.exe --days 10 --speed 2 --seed 1`
- Playable DX12 build: `cmake -S src/platform -B build/platform -G "Visual Studio 18 2026" -A x64` → `cmake --build build/platform --config Release --target gsg_blank` → `build/platform/Release/gsg_blank.exe`
- CPU libs each build and test standalone: `src/text`, `src/ui`, `src/draw`, `src/globe`, `src/borders`, `src/data` (`cmake -S src/<lib> -B build/<lib> ...` then `ctest --test-dir build/<lib> -C Release`).
- Always send build/test output to a log (`> build/logs/<name>.log 2>&1`) and read only the tail or the error lines.

## Directory map [checked f491736]
`src/data` loader (`.gsd` world files) · `src/sim` world state, simulation, save/load (`save.cpp` is here, not in data) · `src/app` headless runner · `src/globe` CPU globe, picking, highlight · `src/render` DX12 globe GPU · `src/platform` Win32/DX12 app and UI wiring (`blank_main.cpp`) · `src/ui`, `src/text`, `src/draw`, `src/borders` CPU libs · `tests/` one `gsg_tests` executable · `data/world/roster` 195 countries, 1,121 regions · `data/borders/packs` ~322 MB (never read these files) · `docs/` project memory.

Design source of truth: `docs/DESIGN.md` (Decided vs Proposal). Check new work against it and flag any Proposal you are about to build so Jadyn can confirm it.

Hotspot files, read by line range only: `src/sim/src/world_state.cpp` (2,700 lines), `src/sim/include/gsg/sim/world_state.hpp` (1,284), `src/platform/src/blank_main.cpp` (1,930), `src/render/src/globe_gpu.cpp` (1,163).

## Rules that are never broken
- Never commit to `main` or `integration/playable-build` directly. Never force-push, rewrite shared history, merge, or close PRs without the owner's explicit approval in this session.
- Never discard uncommitted work (no `reset --hard`, `clean`, `checkout --`); stash or branch instead.
- Never claim a test passed unless it ran here and exited 0. Say "compiled", "CI-tested" or "manually verified by <who>"; a compile never proves DX12 or UI behavior.
- Never change simulation behavior silently. Intended behavior changes go in `docs/DECISIONS.md` first, with a test.
- Reject invalid input (including NaN/Inf) at the boundary. No silent default substitution.
- Never invent repo facts, data values, or test results. Mark unknowns [PENDING].

## Branches and worktrees
`feature/<name>`, `fix/<name>`, `refactor/<name>`, `audit/<name>`, all cut from `integration/playable-build`. For parallel implementation create the worktree yourself: `git worktree add ../gsg-wt/<name> -b fix/<name> integration/playable-build`. Do not rely on agent `isolation: worktree`: it branches from the GitHub default branch (`main`), which is 33 commits behind.

## Agents
Main session = coordinator: owns git, task assignment, integration, and final review. Specialists are in `.claude/agents/`. Rules: one owner per implementation task (in `docs/TASKS.md`); many may investigate read-only; no two agents edit the same file; each report lists changed files, commands with exit codes, and open questions; agents never merge. Spawn an agent only for independent work. Details: `docs/AGENT_ARCHITECTURE.md`.

## Context budget
Grep before reading; read line ranges; report `path:line` not pasted code; logs go to files; delegate noisy searches to a subagent so only the conclusion returns; never re-audit files unchanged since the commit recorded in `docs/PROJECT_STATUS.md`; `/clear` between unrelated tasks; end each session with the `session-handoff` skill.

## Definition of done
Builds; new or changed behavior has a test that fails without the change; relevant suite run with command and exit code recorded; diff holds only intended files; docs updated; revert path is one branch or revertable commits; `docs/NEXT_SESSION.md` current.
