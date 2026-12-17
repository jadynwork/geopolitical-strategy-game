---
name: test-and-verify
description: "Build GSG and run the available test suites, producing an honest verification table with commands and exit codes. Use before any PR, integration proposal, or \"done\" claim."
argument-hint: "[scope: root | platform | libs | all]"
---
# Test and verify

Commands come from `.github/workflows/ci.yml` and `windows-platform.yml` [checked f491736]. If they fail locally, record the failure; do not guess replacements.

1. Record: OS, `cmake --version`, MSVC version, config, `git rev-parse HEAD`.
2. Root (data + sim + headless): configure with `-DGSG_BUILD_TESTS=ON`, build Release, `ctest --test-dir build -C Release --output-on-failure > build/logs/ctest-root.log 2>&1`, then the headless smoke run.
3. Platform: build `gsg_blank` from `src/platform`. This proves it compiles only.
4. Libraries: text, ui, draw, globe, borders, data standalone, each with ctest. `src/borders` tests are not run by any workflow [checked f491736]: run them here.
5. Read only log tails or failing lines. Never re-run silently or hide failures; a flaky test is reported with both outcomes.
6. Table per suite: command, exit code, passed/failed/not run, reason. Then per area mark compiled / automated-tested / manually verified (by whom).
7. Note what CI runs that you did not, and the reverse.

Done when every "passing" claim maps to a command and exit 0 here, and gaps are listed.
