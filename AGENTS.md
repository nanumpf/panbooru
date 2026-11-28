# Panbooru Qt

Native Qt 6 client (C++20, QML) for the Panbooru Node server. The server is a separate repository and a
black box here: never read its source at build time, and never assume behavior the contract docs do not state.

## Layout

- `src/core/` — pure logic, QtCore only. No QtGui/QtQuick includes.
- `src/app/` — executable and QML (`Panbooru` module).
- `tests/` — Qt Test. `tests/vectors/*.json` are generated from the TypeScript originals; do not edit by hand.
- `tools/export-vectors/` — regenerates vectors from a server checkout (`PANBOORU_DIR`).
- `docs/spec/` — snapshot of product docs; `docs/spec/SOURCE.md` records the source commit. `docs/PORT-PLAN.md` is the plan.

## Commands

```bash
cmake --preset dev && cmake --build --preset dev && ctest --preset dev
```

## Invariants

- Never send an `Origin` header. The server rejects mismatching origins on mutations and accepts none.
- Never log passwords, session cookies, tokens, Gelbooru user ids or API keys. Log through one redacting logger.
- Never commit `.env`, key files, cookies, or server data directories.
- Media and API calls go through the server only; no direct third-party URLs.
- Ported logic must match the TypeScript behavior: add a vector case before changing a ported function.
- Formatting: `.clang-format` for C++; tabs in JSON/YAML/JS per `.editorconfig`.
