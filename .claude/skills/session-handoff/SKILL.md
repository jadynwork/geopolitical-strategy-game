---
name: session-handoff
description: "End a GSG session by writing docs/NEXT_SESSION.md and updating status, tasks, and issues from commands, so the next session can resume from the repo alone. Use before /clear, before switching devices, or when context runs low."
---
# Session handoff

## Prerequisites
Work committed on its branch, or stashed with a named stash message (`git stash push -m "<task>: <why>"`).

## Steps
1. Capture facts by command: `git branch --show-current`, `git rev-parse HEAD`, `git status --short`, `git stash list`, `git worktree list`, `git log --oneline -5`.
2. Overwrite `docs/NEXT_SESSION.md` (under 60 lines) with: branch and commit; tree state, stashes, worktrees; done this session (with commits); in progress; blockers and owner decisions needed; tests run (command + exit code) and tests not run with reasons; the single recommended next action.
3. Update only what changed among `docs/PROJECT_STATUS.md` (include "last audited commit"), `docs/TASKS.md`, `docs/KNOWN_ISSUES.md`, `docs/DECISIONS.md`.
4. Commit docs on the working branch: `docs: session handoff <date>`. Do not push unless the owner asked.

## Done when
A fresh session with no chat history can resume using `session-start` alone, and no statement lacks a command or file behind it.
