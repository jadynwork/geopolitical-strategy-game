# Migration checklist (previous AI tools → Claude Code on Windows)

## A. Before switching (protect work)
- [ ] In each previous tool (GrokBot, Cursor agents), list sessions with unpushed work. Push each to its own branch (`backup/<tool>-<date>-<topic>`), or export the diff. Do not merge anything.
- [ ] Export notes, task lists, and prompts that exist only in those tools into a folder outside the repo; later move what matters into `docs/`.
- [ ] Stop the old tools from writing to the repo once their work is pushed (D-002).
- [ ] Optional: export the usage CSV for KI-011.

## B. Windows machine
- [ ] Git for Windows (Claude Code on Windows can use Git Bash; PowerShell also works) [check current install docs].
- [ ] Visual Studio 2026 with "Desktop development with C++" and a Windows SDK; CMake new enough for the "Visual Studio 18 2026" generator.
- [ ] Claude Code installed per the current docs at code.claude.com; `claude --version` recorded.
- [ ] `gh auth login` (lets Claude read PRs; it still may not merge).

## C. Repository (Phase 1, read-only)
- [ ] Clone, or open the existing clone. Note: `.git` is ~1.5 GB and `data/borders/packs` ~322 MB; first clone takes a while.
- [ ] `git status`, `git stash list`, `git branch -a -vv`, `git remote -v`, `git fetch --all`, `git worktree list`. Commit or stash anything local before going further.
- [ ] Confirm `integration/playable-build` is still `f491736` (or note what changed since).

## D. Install the package
- [ ] `git switch -c audit/claude-infra origin/integration/playable-build`
- [ ] Copy everything under the package's `repo/` into the repo root. Nothing in it overwrites an existing repo file (checked at f491736: no `CLAUDE.md`, `.claude/`, or `docs/` existed).
- [ ] Review `.claude/settings.json` before the first session (deny/ask/allow rules).
- [ ] Start `claude` at the repo root; run `/agents` and check all 8 agents appear; type `/` and check the skills appear; `/status` shows the project settings loaded; `/model` shows which aliases exist (switch agent `model:` to `inherit` if one fails).
- [ ] Paste `KICKOFF_PROMPT.md`.
- [ ] Commit: `Add Claude Code project infrastructure`. Push the branch only when you're ready; open a PR into integration if you want review history.

## E. Verify and audit
- [ ] T-003 first local build and all suites; fill DEVELOPMENT_GUIDE versions.
- [ ] `/full-project-audit 1` … wave by wave (see AUDIT_PLAN).
- [ ] Review `docs/FULL_AUDIT.md`; approve the top-3 fixes.

## F. Every session
Start: `session-start`. One task. End: `session-handoff`. `/clear` between unrelated tasks.

## G. Retire old tools
- [ ] All valuable old-tool work is in git or `docs/`.
- [ ] Old tools are read-only or off for this repo.
