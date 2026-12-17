---
name: full-project-audit
description: "Run the phased, evidence-based GSG audit from docs/AUDIT_PLAN.md with read-only specialist lanes and produce docs/FULL_AUDIT.md. Use only when the owner asks for the full audit or a named audit lane."
disable-model-invocation: true
argument-hint: "[lane number or 'all']"
---
# Full project audit

## Prerequisites
- Phase 1 baseline recorded in `docs/PROJECT_STATUS.md` (branch, commit, tree clean or stashed).
- On branch `audit/full-audit` cut from `integration/playable-build`.

## Steps
1. Read `docs/AUDIT_PLAN.md`. Items tagged [checked f491736] need a quick re-check only if the files changed since then (`git diff --stat f491736 -- <paths>`). Items tagged [PENDING] are hypotheses.
2. Run lanes in waves, each a read-only subagent given only its lane row, the return format, and a line budget (≤80 lines back):
   - Wave 1 (parallel): data + save/load (data-engineer); CI/build/tests incl. running the suites (qa-engineer); PR and branch triage (coordinator itself, needs `gh`).
   - Wave 2 (parallel): sim correctness + AI (simulation-engineer); graphics (graphics-engineer); UI (ui-engineer); architecture + large files (project-architect).
   - Wave 3: trade benchmark (qa-engineer, after the build works); security (code-reviewer); docs and maturity matrix (documentation-engineer).
3. Each lane writes its full report to `docs/audits/<lane>.md` and returns only a 10-line summary to the coordinator. This keeps the main context small.
4. Coordinator re-checks any contradicting or P0/P1 claim at the cited lines itself.
5. Write `docs/FULL_AUDIT.md` (sections in AUDIT_PLAN). Keep confirmed defects, risks, and recommendations in separate sections. Include the feature maturity matrix.
6. Update KNOWN_ISSUES, TASKS, ROADMAP, PROJECT_STATUS (set "last audited commit").
7. Propose the three most valuable, lowest-risk fixes with a short plan each. STOP for owner approval. Change no game code in this skill.

## Lane return format
Summary · Findings (confirmed / risk / recommendation) · Evidence `path:line` · Severity P0–P3 with reason · Repro steps · Recommended fix · Tests run (command + exit code) · Remaining uncertainty.

## Done when
Every finding has evidence or a [PENDING] tag; no source code changed; the owner has the top-3 proposal.
