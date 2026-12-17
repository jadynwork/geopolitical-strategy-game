---
name: documentation-update
description: "Bring GSG docs back in line with the code after a change, verifying each touched fact against source or commands. Use after substantial tasks or when docs look stale."
---
# Documentation update

1. From the diff or task, list affected docs (ARCHITECTURE, DEVELOPMENT_GUIDE, DATA_SOURCES, STATUS, ISSUES, DECISIONS, README).
2. Verify each fact you touch at `path:line` or by command. Unverified → [PENDING].
3. Replace stale text; never leave two contradicting statements.
4. Keep `CLAUDE.md` short; move procedures into skills.
5. Cross-check TASKS ↔ STATUS ↔ KNOWN_ISSUES.

Output: edits plus a list of facts verified vs left [PENDING]. Done when no known doc/code mismatch remains in the touched area.
