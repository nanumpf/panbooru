# Panbooru Qt

A native Qt 6 (C++20 + QML) desktop client for Panbooru on macOS and Linux. It talks to the existing
Node server over its HTTP API and treats that server as a black box. The server lives in a separate
repository and is not modified from here.

- Port plan: [docs/PORT-PLAN.md](docs/PORT-PLAN.md)
- Product behavior (snapshot): [docs/spec/](docs/spec/) (see [docs/spec/SOURCE.md](docs/spec/SOURCE.md))
- API contract notes: [docs/API.md](docs/API.md)

## Layout

```text
src/core/        Pure logic ported from the TypeScript client (QtCore only)
src/app/         Executable and QML (module `Panbooru`)
tests/           Qt Test; tests/vectors/ holds JSON generated from the TypeScript originals
tests/contract/  Tests that run against a pinned, real server (not yet implemented)
tools/           export-vectors (TS to JSON), server (run the pinned server for dev and CI)
docs/            Plan, spec snapshot, API notes
```

## Build

Requires Qt 6.8 or newer, CMake 3.25+, and Ninja.

```bash
export QT_ROOT_DIR=/path/to/Qt/6.8.x/macos   # or gcc_64 on Linux; not needed if Qt is on CMAKE_PREFIX_PATH
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

Run the app:

```bash
./build/dev/src/app/panbooru-qt        # Linux
open build/dev/src/app/panbooru-qt.app # macOS
```

## Test vectors

Ported logic is checked against JSON generated from the original TypeScript, so the C++ must match
the web client on the same inputs. Regenerate only when the TypeScript behavior is meant to change:

```bash
PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/justify.mjs
```

Each vector file records the server-repo commit it came from. Needs Node 23.6 or newer.

## Dev server

`tools/server/run.sh` starts the server from a checkout with a throwaway data dir. See the script
header for the environment it uses.

## Status

All plan areas have a first implementation (see `docs/WORK-PACKAGES.md` for how the work was split
and the cross-package QML contracts). Verified on macOS with Qt 6.12 against a real server:

- 29 Qt Test suites pass: golden vectors for every ported TypeScript module, ApiClient
  (no `Origin` header, envelopes, 401, cookie file mode 0600), redaction, stream proxy, downloads.
  `tst_contract` runs against a live server when `PANBOORU_TEST_SERVER` is set.
- Driven by hand in the app: sign-in, workspace lease and restore, search, justified gallery with
  infinite scroll, opening the viewer, favoriting (tile outline and Favorites page update),
  Escape layering, Favorites and Albums pages. Viewer video (H.264 through the cookie-carrying
  loopback proxy), zoom and animated GIF were checked by screenshot.

Not yet verified by hand: multi-select, album picker and quick-album target, drag and drop onto
the sidebar, task popover, settings actions, cover editor, saved-search flows, downloads/exports.
Not built: viewer morph transition, real backdrop blur, reduced motion, packaging and signing,
Linux run.

Server facts the client depends on (details in `docs/API.md`):

- Every mutation needs `Content-Type: application/json` (the client sends `{}` when there is no body).
- Login/setup allow 5 attempts per server process; the client logs in once and keeps the cookie.
- Favorites lists and album contents have no JSON endpoint; the client reads SvelteKit
  `__data.json` page data. This should become a real API endpoint on the server.

Dev environment variables: `PANBOORU_SERVER_URL`, `PANBOORU_COOKIE_FILE`,
`PANBOORU_AUTO_WORKSPACE=1`, `PANBOORU_START_PAGE=<page>`, `PANBOORU_KIT=1` (component gallery),
`--screenshot <file> [--screenshot-delay ms]`.
