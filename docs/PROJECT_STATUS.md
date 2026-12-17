# Project status

Last updated: 2026-12-17 (prepared remotely; not yet confirmed on the owner's machine).
Last audited commit: none (pre-audit facts checked at `f491736`, see `docs/VERIFICATION_LOG.md`).

## Baseline (remote, read-only check) [checked f491736]
- Working branch: `integration/playable-build` @ `f4917361300a` (2026-12-16), 33 ahead / 0 behind `main` @ `598b4be`.
- No branch `combined` on the remote.
- Remote branches: `main`, `integration/playable-build`, `build-1.0` (= main), and nine `cursor/*` branches.
- Local clone state on the owner's PC: unknown [PENDING].

## Validation state
| Area | Compiled | Automated tests | Manually verified |
|---|---|---|---|
| Data + sim + headless | CI config exists | not run by Claude yet | – |
| Platform (gsg_blank, DX12) | CI config exists | – | not yet |
| text/ui/draw/globe libs | CI config exists | not run by Claude yet | – |
| borders | – | no CI | – |

## Current priorities
1. Install the Claude Code infrastructure; verify the baseline locally.
2. First local build and test run.
3. Audit wave 1 (data/save, CI, PRs).
