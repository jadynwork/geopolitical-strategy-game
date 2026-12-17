---
name: new-feature
description: "Implement an approved, scoped GSG task from docs/TASKS.md on its own branch with tests-first and doc updates. Use only for tasks the owner has approved."
argument-hint: "[task id]"
---
# New feature / implementation

## Prerequisites
Task in `docs/TASKS.md` with owner, owned files, acceptance criteria, and owner approval. Clean tree.

## Steps
1. Restate goal and acceptance criteria; list files to change; confirm no other task owns them.
2. If behavior changes, write the intended rule in `docs/DECISIONS.md` first.
3. Branch or worktree from `integration/playable-build`: `git worktree add ../gsg-wt/<name> -b feature/<name> integration/playable-build`.
4. Tests first; confirm they fail for the right reason.
5. Smallest change that meets the criteria. No drive-by cleanup.
6. `test-and-verify` (relevant suite, then full root suite).
7. Update docs; then `gsg-code-review`; then `pull-request-preparation`.

Done when criteria are met with recorded test evidence, the diff is only intended files, and docs are updated.
