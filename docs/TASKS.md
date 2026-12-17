# Tasks

One owner per implementation task; list owned files; statuses todo / in-progress / blocked / review / done.

| ID | Task | Owner | Files owned | Branch | Status | Depends |
|---|---|---|---|---|---|---|
| T-001 | Phase 1: local repo state report; reconcile with `docs/VERIFICATION_LOG.md` | coordinator | none | – | done (2026-12-17, see VERIFICATION_LOG) | – |
| T-002 | Install this package on `audit/claude-infra`; verify agents (`/agents`) and skills load | coordinator | `CLAUDE.md`, `.claude/**`, `docs/**` | audit/claude-infra | done: committed and pushed on audit/claude-infra (`6179d12`). `/agents` load check [PENDING in a Claude Code CLI session] | T-001 |
| T-003 | First local build + all suites (`test-and-verify all`); fill DEVELOPMENT_GUIDE versions | qa-engineer | `docs/DEVELOPMENT_GUIDE.md` | audit/claude-infra | done: all suites built. 1 test failure (KI-017). Versions in PROJECT_STATUS | T-002 |
| T-004 | Audit wave 1: data/save, CI/tests, PR triage | per lane | `docs/audits/*` | audit/full-audit | todo | T-003 |
| T-005 | Audit waves 2–3; write `docs/FULL_AUDIT.md` | per lane, then documentation-engineer | `docs/**` | audit/full-audit | todo | T-004 |
| T-006 | Propose top-3 fixes; owner approves | coordinator | – | – | todo | T-005 |
| T-007 | KI-001/002 NaN/Inf tests + fix | data-engineer | `src/data/src/loader.cpp`, `tests/data/**`, `tests/test_save_load.cpp` | fix/nonfinite-input | blocked | T-006 |
| T-008 | KI-005/013 CI coverage on integration branch + borders tests | qa-engineer | `.github/workflows/**` | fix/ci-integration-coverage | blocked | T-006 |
| T-009 | KI-004 AI budgets: integration plan for `ad1b89d` | coordinator + simulation-engineer | `world_state.*`, `simulation.cpp`, `blank_main.cpp`, `tests/test_ai_government.cpp`, `tests/CMakeLists.txt` | integrate/ai-budgets | blocked | T-006 |
| T-010 | KI-006 trade benchmark only (no behavior change) | qa-engineer | new benchmark files | audit/trade-benchmark | blocked | T-003 |
| T-011 | KI-003 README save-version cleanup | documentation-engineer | `README.md` | fix/readme-save-version | blocked | T-006 |
| T-012 | KI-011 usage/context review | owner + coordinator | – | – | todo | owner CSV |
| T-013 | KI-012 Windows smoke test | owner | – | – | todo | T-003 |
| T-014 | Reconcile local clones (`source/repos/geopolitical-strategy-game`, `gsg-10`, `gsg-hl`, `gsg-play`, `gsg-ui`): unpushed commits and dirty files backed up to `backup/*` branches or reported | coordinator | none | backup/* | done: no unpushed work found; only untracked screenshots remain in place | – |
| T-015 | Reconcile design map vs code: fill the "Design map status vs current code" table in `docs/DESIGN.md` with `path:line` evidence; feature maturity matrix | project-architect + simulation-engineer (read-only) | `docs/DESIGN.md` | audit/claude-infra | review: table and maturity matrix in DESIGN.md, PR audit in docs/audits/05 | T-002 |
| T-016 | KI-017 investigate failing `default_sliders_five_year_economy_stays_in_bounds` (regression vs outdated bound) | simulation-engineer | `tests/test_economy_horizon.cpp` (read), sim (read) | fix/economy-horizon | todo | T-003 |
