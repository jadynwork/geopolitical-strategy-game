# Multi-agent architecture

## Shape
```mermaid
flowchart TD
  O[Owner - approves scope, merges, manual Windows checks] --> C
  C[Coordinator = main Claude Code session<br/>git, tasks, integration, final review] -->|read-only lanes| A[project-architect]
  C --> S[simulation-engineer]
  C --> D[data-engineer]
  C --> G[graphics-engineer]
  C --> U[ui-engineer]
  C --> Q[qa-engineer]
  C -->|every diff| R[code-reviewer - read-only]
  C --> W[documentation-engineer]
  S & D & G & U & Q -->|report: files, commands+exit codes, questions| C
  C <--> M[(docs/ = durable memory)]
```
The coordinator is not an agent file; it is the session you talk to, guided by `CLAUDE.md`. Specialists start with a clean context, do one narrow job, and return a short report. Only the coordinator touches shared git state.

## Agents (`.claude/agents/`)
| Agent | Writes? | Owns | Model alias (suggestion) | Why that tier |
|---|---|---|---|---|
| project-architect | no | architecture analysis, refactor staging | opus | cross-module reasoning, rare calls |
| simulation-engineer | yes | `src/sim` (not save.cpp), `src/app`, sim tests | sonnet | well-specified implementation |
| data-engineer | yes | `src/data`, `save.cpp`, `data/world`, DATA_SOURCES | sonnet | validation and tests |
| graphics-engineer | yes | `src/render`, `src/globe`, render parts of platform | sonnet; escalate to opus for sync/lifetime bugs | |
| ui-engineer | yes | `src/ui`, `src/text`, `src/draw`, UI parts of platform | sonnet | |
| qa-engineer | yes | tests, workflows, benchmarks | sonnet | |
| code-reviewer | no | reviews | opus | catching subtle bugs pays for itself |
| documentation-engineer | docs only | `docs/`, README | haiku | routine summarising |

Frontmatter uses `name`, `description`, `tools`, `model`, `color`, matching the subagent docs at code.claude.com (checked 2026-12-17). If an alias isn't available on your plan, change it to `inherit`. Per-call overrides: the coordinator can pass a model when delegating.

Shared hotspot files need one owner per task: `world_state.cpp/.hpp` (sim), `blank_main.cpp` (graphics + UI), `tests/CMakeLists.txt` (anyone adding a test; serialize).

## Ownership and parallelism rules
1. Every implementation task has one owner and a file list in `docs/TASKS.md`.
2. Any number of read-only investigations may run in parallel.
3. Two writers never share a file. If two tasks need the same file, run them one after another.
4. Each writer works in its own worktree cut from `integration/playable-build` (`git worktree add ../gsg-wt/<name> -b fix/<name> integration/playable-build`). Avoid `isolation: worktree` in agent frontmatter: it branches from `main`.
5. Reports list changed files, commands with exit codes, and open questions.
6. Agents never merge, push, or open PRs. The coordinator integrates; the owner approves merges.
7. Parallelise only independent work. Good parallel sets: data-validation audit, CI audit, graphics audit, UI audit, docs audit. Serial: anything touching `world_state.cpp` or `blank_main.cpp`, shared refactors, CMake restructuring.

## Skills (`.claude/skills/`)
| Need | Skill | Auto-invoked? |
|---|---|---|
| Resume / end session | `session-start`, `session-handoff` | yes |
| Auditing | `full-project-audit` (manual `/full-project-audit`), `bug-investigation`, `data-validation`, `performance-investigation` | audit is manual only |
| Implementation | `new-feature` | yes |
| Testing | `test-and-verify` | yes |
| Review | `gsg-code-review` | yes |
| Integration | `integrate-branch`, `pull-request-preparation` | manual only |
| Docs | `documentation-update` | yes |
| Release | `release-readiness` | manual only |

Manual-only skills use `disable-model-invocation: true`, which also keeps their descriptions out of context. `gsg-code-review` is prefixed so it doesn't collide with Claude Code's built-in `/code-review`.

## Token and context policy
Where tokens go, and the rule for each:
1. **Always-loaded text** (CLAUDE.md, skill descriptions, agent descriptions). Keep CLAUDE.md under ~120 lines; descriptions one or two sentences; heavy skills manual-only.
2. **Reading big files.** `world_state.cpp` is ~105 KB, `world_state.hpp` ~76 KB, `blank_main.cpp` ~75 KB. Never read them whole: `grep -n` for the symbol, then read 50–150 lines around it. `data/borders/packs` (~322 MB) is denied in settings.
3. **Build and test logs.** Always redirect to `build/logs/*.log`; read `tail -40` or `grep -n "error\|FAILED"`.
4. **Exploration.** Send wide searches to a subagent (or the built-in Explore agent) and ask for ≤60 lines back; the noise stays in its context.
5. **Audit lanes** write full reports to `docs/audits/<lane>.md` and return a 10-line summary.
6. **No repeat audits.** `docs/PROJECT_STATUS.md` records the last audited commit; re-audit only `git diff --stat <commit>..HEAD` paths.
7. **Session hygiene.** One task per session; `/clear` between unrelated tasks; `/compact` with a focus hint when long; `session-handoff` before stopping.
8. **Model allocation.** Search, summaries, docs, handoffs: haiku or sonnet. Specified implementation and tests: sonnet. Architecture calls, subtle sim or GPU bugs, integration conflicts, final review: opus. Don't run opus on log reading.
9. **Parallel agents cost tokens.** Each starts cold. Use them when the work is genuinely independent and large; do small lookups yourself.
