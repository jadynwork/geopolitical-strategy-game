# Roadmap

Workflow first, features later. Priorities are proposals until the audit confirms them.

## Stage 0: Migration (now)
Install package → verify baseline → first local build/test → audit.

## Stage 1: Correctness and safety (after audit approval)
- P1 NaN/Inf validation in loader, consistent with save/load (KI-001/002).
- P1 CI runs sim/data tests for integration pushes; borders tests in CI (KI-005/013).
- P1 Decide and integrate AI government budgets `ad1b89d` (KI-004).
- P2 Atomic save write (KI-014) if the audit agrees.

## Stage 2: Measurement and maintainability
- Trade benchmark + fingerprint; optimize only with identical output (KI-006).
- Staged split proposal for `world_state.cpp` and `blank_main.cpp` (KI-007).
- DX12 lifetime/sync review (KI-008).
- README and docs consistency (KI-003).

## Stage 3: Product (after the feature maturity matrix exists)
Simulation depth, AI behavior, UI roadmap, scenarios. Not planned until the audit's maturity matrix is written.
