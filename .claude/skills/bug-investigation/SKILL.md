---
name: bug-investigation
description: "Reproduce, isolate, and document (and, once approved, fix) a suspected GSG bug or audit claim with a failing test and path:line evidence. Use for reported defects and for checking an audit finding."
argument-hint: "[issue id or description]"
---
# Bug investigation

1. Start the claim as unverified. Find code with grep; read only the relevant line ranges.
2. Reproduce with a failing test (preferred) or exact steps. If it does not reproduce, say so and stop.
3. Root cause at `path:line`. Assess real impact (data corruption, crash, wrong numbers, cosmetic) and set P0–P3 with a reason.
4. Record or update the entry in `docs/KNOWN_ISSUES.md` (status: confirmed / not reproduced / risk).
5. Fix only if the task is approved: `fix/<name>` from `integration/playable-build`, minimal change, the regression test now passes, relevant suite passes (`test-and-verify`), then `gsg-code-review`.

Done when the status is evidenced, confirmed bugs have a regression test, and the diff has no unrelated changes.
