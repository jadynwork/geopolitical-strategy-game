# Prioritized technical audit plan

Inputs: the owner's prior audit (MASTER PROJECT MIGRATION PROMPT, Parts 2–3) and the read-only check at `f491736` (`docs/VERIFICATION_LOG.md`). Priorities are proposals; the audit confirms or changes them with evidence.

## Order of work
| # | Lane | Question | Start status | Proposed priority | Agent | Wave |
|---|---|---|---|---|---|---|
| 0 | Baseline | Local branch, dirty files, stashes, remotes, open PRs | remote checked; local PENDING | gate | coordinator | 0 |
| 1 | Build + tests | Do root, platform, and lib suites build and pass locally? Versions? | never run | gate | qa-engineer | 1 |
| 2 | NaN/Inf input | Reproduce KI-001/002 with failing tests across every numeric field | confirmed in code | P1 | data-engineer | 1 |
| 3 | Save/load | Version handling (v2–v41), missing fields, corruption, atomic write (KI-014), README (KI-003) | partly checked | P1/P2 | data-engineer | 1 |
| 4 | CI coverage | Validation matrix; integration pushes skip sim tests (KI-005); borders untested (KI-013); sanitizers/static analysis absent? | config checked | P1 | qa-engineer | 1 |
| 5 | PRs + branches | Map the nine PRs to `cursor/*` branches; per PR integrated / duplicate / superseded / valuable / conflicting; plan for `ad1b89d` (KI-004) | branch facts checked; PR data PENDING | P1 | coordinator (`gh`) | 1 |
| 6 | Simulation correctness | Per system (Part 3B list): what, where, inputs, tests, limits, risks | PENDING | by evidence | simulation-engineer | 2 |
| 7 | AI governments | Real vs hardcoded vs placeholder behavior; effect of missing budgets | PENDING | P1/P2 | simulation-engineer | 2 |
| 8 | Graphics/DX12 | Fences, allocators, descriptors, resize, device removal, shutdown; highlight completeness | PENDING | P2 | graphics-engineer | 2 |
| 9 | UI | Panel inventory, state consistency, usability; UI roadmap | PENDING | P2/P3 | ui-engineer | 2 |
| 10 | Architecture + large files | Module map, coupling, staged split proposal | sizes checked | P2 | project-architect | 2 |
| 11 | Trade performance | Benchmark + fingerprint; real cost (KI-006) | structure checked | P2 until measured | qa-engineer + simulation-engineer | 3 |
| 12 | Data provenance | Counts, licenses, fallbacks, stand-ins, population sums (KI-009) | partly checked | P2 | data-engineer | 3 |
| 13 | Security | Untrusted file input (gsd, saves, border packs), overflow, UB, resource exhaustion | PENDING | by evidence | code-reviewer | 3 |
| 14 | Docs + maturity matrix | README accuracy; feature maturity matrix (Part 7) | PENDING | P3 | documentation-engineer | 3 |
| 15 | Manual smoke | Interactive Windows checks | owner only | P2 | owner | any |
| 16 | Usage review | Earlier tools' context spikes (KI-011) | owner CSV | P1 (owner) | owner + coordinator | any |

Why this order: lanes 1–5 are cheap, already have concrete leads, and gate everything else (you can't trust later findings if the build or CI picture is wrong). Lanes 6–10 are read-heavy and parallel. Lane 11 needs a working Release build. The prior second audit ranked trade P1; it stays P2 here until measured.

## Context budget per lane
Each lane gets only its row plus the return format, writes its full report to `docs/audits/<lane>.md`, and returns ≤10 lines. Lanes may only re-read files changed since `f491736` for items already marked checked.

## FULL_AUDIT.md sections
1 Executive summary · 2 Repository state · 3 Architecture · 4 Simulation · 5 Data · 6 Save/load · 7 Graphics · 8 UI · 9 AI · 10 Performance · 11 Testing/CI · 12 Build · 13 Security · 14 Documentation · 15 PR audit · 16 Feature maturity matrix (System | Status | Evidence | Tests | Limitations | Priority) · 17 Prioritized defects · 18 Roadmap. Confirmed defects, risks, and recommendations stay separate.

## Gate
Likely top-3 low-risk fixes (confirm after audit): NaN/Inf rejection with tests (KI-001/002); CI runs sim tests for integration pushes and borders tests (KI-005/013); README save-version cleanup (KI-003). AI budgets (KI-004) is valuable but higher-risk; plan it separately. Stop for owner approval.
