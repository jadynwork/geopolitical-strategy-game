---
name: session-start
description: "Resume GSG work at the start of a session from repo state and docs/NEXT_SESSION.md, without relying on chat memory. Use at the start of every session or after /clear."
---
# Session start

1. Read `docs/NEXT_SESSION.md` only (not every doc).
2. Run and compare with it: `git status --short`, `git branch --show-current`, `git rev-parse --short HEAD`, `git stash list`, `git worktree list`, `git fetch --quiet && git status -sb`.
3. If anything differs from NEXT_SESSION (branch, commit, dirty files, new remote commits), report the difference before doing anything else. Never discard or overwrite local changes.
4. Open `docs/TASKS.md`; state the one task for this session, its owner, and the files it owns.
5. Name the skill the task needs and load only that one.

Output: five lines or fewer: branch@commit, tree state, differences from handoff, task, next step.
Done when the owner has confirmed the task, or the next step is unambiguous from NEXT_SESSION.
