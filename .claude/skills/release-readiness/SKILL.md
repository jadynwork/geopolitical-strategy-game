---
name: release-readiness
description: "Assess whether a GSG build is ready to hand to testers with an evidence-based checklist. Never declares production-ready without evidence. Use only when the owner asks for a release check."
disable-model-invocation: true
---
# Release readiness

1. Clean-clone build following `docs/DEVELOPMENT_GUIDE.md` works.
2. Full automated suites pass (`test-and-verify` all), recorded.
3. Open P0/P1 in KNOWN_ISSUES listed; any P0 blocks.
4. Save compatibility: load a save from the previous release.
5. Owner's manual smoke test on Windows: launch, New Game, pick country, rotate and zoom globe, select and highlight countries, open each panel, diplomacy action, advance time at each speed, Save (S), Load, Menu (Esc), resize, quit cleanly.
6. Packaging: exe, data folders, border packs present; version string correct.
7. Release notes from merged PRs, with known limitations.

Output: ready / not ready with blockers; every line pass / fail / not run with who checked it.
