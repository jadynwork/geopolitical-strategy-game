---
name: gsg-code-review
description: "GSG-specific read-only review of a branch or diff against integration/playable-build using the code-reviewer agent checklist. Use before PRs and integration. Named gsg-code-review to avoid clashing with Claude Code's built-in /code-review."
argument-hint: "[branch] [base, default integration/playable-build]"
---
# GSG code review

1. `git diff --stat <base>...<branch>`; flag unrelated, generated, log, save, or build files.
2. Delegate to the `code-reviewer` agent with the branch, base, task id, and acceptance criteria. Ask for ≤60 lines back.
3. Check that new tests would fail without the change (reason it through, or run on the base in a separate worktree).
4. Compare the PR description's claims with the diff and test evidence.
5. Optionally also run the built-in `/code-review` for a second opinion; reconcile both.

Output: verdict and findings (blocker/major/minor/nit, `path:line`). No code edits.
Done when a verdict is given, blockers have evidence, and unverifiable items are listed.
