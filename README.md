# Panbooru

Panbooru is a native desktop app (Qt 6, C++20 + QML) for macOS and Linux. It owns the library
itself: SQLite store, Gelbooru access, media pipeline, download and import jobs all run in-process.
There is no server to start, no accounts and no cookies. The old Node server is only a reference
and is not needed to build or run.

- Plan: [docs/NATIVE-PLAN.md](docs/NATIVE-PLAN.md) (see its Status section for what is done)
- Product behavior (snapshot): [docs/spec/](docs/spec/) (see [docs/spec/SOURCE.md](docs/spec/SOURCE.md))
- Historical: [docs/PORT-PLAN.md](docs/PORT-PLAN.md), [docs/WORK-PACKAGES.md](docs/WORK-PACKAGES.md); reply shapes: [docs/library-shapes.md](docs/library-shapes.md)

## Layout

```text
src/core/            Pure logic ported from the TypeScript client (QtCore only)
src/store/           SQLite, migrations, DbThread
src/backend/         In-process services: source, library, media, jobs, workspaces, secrets, logging
src/app/             panbooru_app (controllers, models, QML module `Panbooru`) and main.cpp
tests/               Qt Test; tests/vectors/ holds JSON generated from the TypeScript originals
tools/import-legacy  One-time importer for a legacy Node-server data directory
tools/export-vectors TypeScript to JSON test vectors
docs/                Plan, spec snapshot, historical notes
```

## Build and run

Requires Qt 6.12 or newer, CMake 3.25+, and Ninja. No server is needed.

```bash
export QT_ROOT_DIR=/path/to/Qt/6.12.x/macos   # or gcc_64 on Linux; not needed if Qt is on CMAKE_PREFIX_PATH
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

`tools/dev/check` runs all three and shows the progress at http://localhost:8766.

```bash
./build/dev/src/app/panbooru                       # Linux
open build/dev/src/app/bundle.noindex/panbooru.app # macOS
```

Those are debug builds. For daily use, `tools/dev/release` makes an optimized build and, on macOS,
installs it as `~/Applications/Panbooru.app`.

Only one instance can use a library at a time (a lock file in the data directory).
Dev variables: `PANBOORU_DATA_DIR` (use another data directory), `PANBOORU_SECRET_BACKEND=file`
(force the 0600 file instead of the keychain), `PANBOORU_AUTO_WORKSPACE=1`, `PANBOORU_START_PAGE=<page>`,
`PANBOORU_KIT=1` (component gallery), `--screenshot <file> [--screenshot-delay ms]`.

## Data directory

Layout from NATIVE-PLAN section 4:

```text
<AppData>/Panbooru/
  library.sqlite            (+ -wal, -shm)
  originals/ab/cd/<sha256>.<ext>
  derivatives/<recipe>/ab/cd/<id>.webp
  cover-previews/
  tmp/
<Cache>/Panbooru/           disposable: decoded thumbnails, Gelbooru JSON, tag cache
```

A database written by a newer schema than the build is refused.

## Gelbooru credentials

Enter them in Settings. They are stored in the OS keychain (Keychain on macOS; on Linux through
`secret-tool`/libsecret, with a `0600` file as fallback) and are never logged or written to the
database.

## Importing a legacy library

`import-legacy` copies a legacy Node-server data directory (the folder containing `db/` and `media/`)
into a new native data directory. The legacy directory is opened read-only; stop the old server and
try it on a copy of `data/` first. Credentials are not imported; re-enter them in Settings.

```bash
build/dev/tools/import-legacy/import-legacy --from /path/to/legacy/data --to /path/to/new/data
build/dev/tools/import-legacy/import-legacy --from /path/to/legacy/data --verify-only
```

- `--from <dir>` legacy data directory (required).
- `--to <dir>` native data directory to create (required unless `--verify-only`).
- `--verify-only` write nothing; check the legacy files (and `--to`, if it already has a library).
- `--copy` copy original files instead of hard-linking them.

It prints a verification report (row counts, files, mismatches, missing files). Then start the app with
`PANBOORU_DATA_DIR=/path/to/new/data`.

## Backup and restore

The backend has backup and restore (`src/backend/jobs/backup.h`): a `Panbooru-backup-<timestamp>` folder
holding a consistent `library.sqlite` copy (`VACUUM INTO`), the originals and a `backup.json`. Library
writes are blocked while it runs. Restore targets an empty data directory and must run before the
backend opens it. There is no UI for either yet; it is a C++ API for a future menu action.

## Test vectors

Ported logic is checked against JSON generated from the original TypeScript, so the C++ must match
the web client on the same inputs. Regenerate only when the TypeScript behavior is meant to change:

```bash
PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/justify.mjs
```

Each vector file records the server-repo commit it came from. Needs Node 23.6 or newer.
