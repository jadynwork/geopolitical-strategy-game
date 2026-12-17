---
name: integrate-branch
description: "Evaluate a GSG branch or PR against integration/playable-build (integrated, duplicated, superseded, valuable, conflicting) and prepare, but never perform without approval, a merge, cherry-pick, or close. Coordinator only."
disable-model-invocation: true
argument-hint: "[branch or PR number]"
---
# Integrate branch / PR

## Known state [checked f491736; PR numbers PENDING]
`integration/playable-build` = `f491736`, 33 ahead / 0 behind `main`. `cursor/economy-contributions-45c6` head `ad1b89d` ("Add monthly AI government budgets...") is NOT an ancestor of integration; `apply_ai_governments` is absent there. That branch was merged into integration twice earlier (`199a8f9`, `cf69bb2`), so only `ad1b89d` is new.

## Steps
1. `git fetch origin` (never force). Record source and target hashes.
2. `git merge-base`, `git log --oneline target..source`, `git cherry -v target source` to list unique commits.
3. Classify each unique commit and note PR dependencies. Choose per PR: cherry-pick, merge, rebase into a NEW branch, rewrite, or recommend closing. Write the reason in `docs/DECISIONS.md`.
4. Work on `integrate/<name>` cut from the target, never on the target.
5. Resolve conflicts keeping both sides' tests; for hotspot files, read the conflict hunks only.
6. `test-and-verify` (full root suite plus the affected libs) and `gsg-code-review`.
7. Check for temp/generated files and unfinished agent work.
8. Present the result and the exact command that would land it. Wait for the owner's explicit yes. No force, no history rewrite.

Done when the owner approved and the landing was a normal merge or fast-forward, with rollback steps recorded.
