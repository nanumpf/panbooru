# Build and test progress page

Status: approved by the owner on 2026-12-25 and built.

## Why

Agents run long builds and test suites, and the owner could not see how long they take, how far they
are, or whether they are stuck.

## What it does

- `tools/dev/check [dev|asan]` configures, builds and tests, and records its progress.
- http://localhost:8766 shows every run of the main checkout and its worktrees: phase, count, time left,
  the running tests next to their usual time, and failures with their output.
- `tools/dev/reload` reports its app build there too.
- A run that was killed shows as stopped instead of a bar that never moves.
- `AGENTS.md` tells agents to use `check` and to open the page in the thread's browser tab.

Not included: notifications, charts of earlier runs, CI runs.

## Approaches considered

1. **Agent habits only.** Nothing to maintain, but agents forget and each update costs tokens.
2. **Status lines in the terminal.** Simple, but T3 Code shows little of a running command's output.
3. **A live page in T3 Code's browser tab.** Chosen by the owner. T3 Code refuses `file:` addresses, so
   the page needs a small local server.

## How it works

- Each run writes one JSON record to the main checkout's `build/progress/` every second. A record that
  says "running" but is older than 10 seconds belongs to a killed run.
- The server (`tools/dev/progress/server.py`) only reads these records. It listens on 127.0.0.1, refuses
  other host names, starts with the first run, and quits after an hour without a run or an open page, or
  when its own files change.
- Build time left is Ninja's own estimate (1.12 or newer). A new worktree has no history, so it is
  computed from the main checkout's Ninja log.
- Test time left spreads CTest's recorded averages over the preset's jobs, longest first.
- Runs in one build folder take a lock (`.build-lock`) while they configure and build, so `check` and
  `reload` wait for each other and the page says so. Two Ninjas in one folder damage `.ninja_deps`,
  after which it rebuilds hundreds of steps every time. Tests run outside the lock.
- Python 3.9 or newer, standard library only. Without `python3`, `reload` builds as before.
