---
name: pull-request-preparation
description: "Write a complete, evidence-based PR description for a finished GSG branch and run the pre-PR checklist. Use after test-and-verify and gsg-code-review pass."
disable-model-invocation: true
---
# Pull request preparation

1. `git status` clean; `git diff --stat integration/playable-build...HEAD` shows only intended files; no secrets, logs, `gsg_save.txt`, or build output.
2. Draft the body with: Purpose · Scope and non-goals · Implementation summary · Files changed · Tests added · Tests executed (command, environment, exit code, results) · Known limitations · Risks · Screenshots (visual changes; ask the owner) · Docs updated · Rollback.
3. Save to `docs/pr/<branch>.md`. Open the PR (base `integration/playable-build`) only if the owner asks. Never merge.

Done when every section holds evidence rather than intentions.
