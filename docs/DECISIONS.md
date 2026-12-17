# Decisions

Format: ID · date · decision · reason · alternatives · revert path.

| ID | Date | Decision | Reason | Revert |
|---|---|---|---|---|
| D-001 | 2026-12-17 | `integration/playable-build` is the working base; `main` untouched until the owner decides. | It holds all integrated work; main is 33 behind. | – |
| D-002 | 2026-12-17 | Claude Code is the single coordinator; earlier AI tools stop writing to the repo after migration. | Avoid conflicting edits and lost ownership. | – |
| D-003 | 2026-12-17 | Parallel writers use manual worktrees from integration, not `isolation: worktree`. | Built-in worktrees branch from the default branch (main). | – |
| D-004 | 2026-12-17 | Review skill named `gsg-code-review`. | Avoid clash with built-in `/code-review`. | rename folder |
