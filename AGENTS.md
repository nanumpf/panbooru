# Panbooru

Native desktop app (Qt 6, C++20, QML) that owns the library itself: SQLite store, Gelbooru and other Gelbooru-engine boorus as sources, media, jobs
and workspaces run in-process. There is no Node server, no HTTP between UI and backend, no accounts and
no cookies. Plan and decisions: `docs/NATIVE-PLAN.md`.

The old Node server (a separate repository) is a **reference only**. Its source may be read while writing
native services, but it is never modified, never built or run from here, and never a dependency.

## Layout

- `src/core/` — pure logic ported from TypeScript, QtCore only, plus the booru logic written here (`postkey`,
  `booruprofile`, `booruquery`). No QtGui/QtQuick includes.
- `src/store/` — SQLite connection, versioned migrations, `DbThread`.
- `src/backend/` — in-process services (`Backend` facade, source (one client per booru, `BooruRegistry`,
  `BooruSetup`), library, media, jobs, workspaces, image lookup (`lookup/`), secret store, redacting logger). No QtQuick.
- `src/app/` — `panbooru_app` (controllers, models, the `Panbooru` QML module; tests link it) and the
  executable (`main.cpp` only). `src/app/userscripts/` holds browser userscripts the app ships and
  copies from Settings (the E shortcut's Gelbooru tag editor).
- `tests/` — Qt Test. `tests/vectors/*.json` are generated from the TypeScript originals; do not edit by hand.
- `tools/import-legacy/` — one-time, read-only importer for a legacy Node-server data directory.
- `tools/export-vectors/` — regenerates vectors from a server checkout (`PANBOORU_DIR`).
- `packaging/` — launcher entry, Arch package, macOS `Info.plist.in` and the app icon. `icon/Panbooru.icon`
  is the source (open it in Icon Composer). After changing it, update `icon/Panbooru.icns` (copy it from
  `build/dev/src/app/icon/`) and the flat `icon/panbooru.svg` (Linux and the sidebar logo) and, by hand,
  the same shapes in `src/app/android/res/drawable/ic_launcher_foreground.xml` (Android).
- `docs/spec/` — snapshot of product docs; `docs/spec/SOURCE.md` records the source commit.
- `docs/NATIVE-PLAN.md` is the current plan. `docs/PORT-PLAN.md` and `docs/WORK-PACKAGES.md` are historical.

## Commands

Build and test need no server and no network:

```bash
cmake --preset dev && cmake --build --preset dev && ctest --preset dev
```

`tools/dev/check` (or `tools/dev/check asan`) runs the same three steps and shows their progress, time
left and failures on a live page, http://localhost:8766, for the main checkout and every worktree.
Agents: use it for every full build or test run, so the owner can follow along. Run it in the
background, and at the start open the page in the thread's browser tab if it is not open yet (T3 Code:
`preview_open` with port 8766). Leave the tab open. The time left comes from earlier runs, so it is off
while several agents build at once. Runs started with `cmake` or `ctest` directly don't appear.
`check` and `tools/dev/reload` wait for each other's builds in the same folder. `cmake --build` does not:
don't run it next to them, two builds at once damage Ninja's records and it rebuilds too much from then on.
Arguments after `--` go to ctest: `tools/dev/check dev -- -R '^albums$'`. The page's code is in
`tools/dev/progress/`.

GitHub CI (`.github/workflows/ci.yml`): the owner's pushes to `native` and `ci/**` run on the owner's own
runners (Linux in a fresh container, macOS on an arm64 Mac), which refuse every other job; pull requests run
on GitHub's machines. If a job stays queued, its runner is off: the owner can start `ci` by hand on GitHub
(Actions, ci, Run workflow) with "Use GitHub's runners only". Agents' logins may not start it. A new Qt
version or system package has to be installed on both runners too.

The dev preset builds with `-Wall -Wextra -Wpedantic -Werror`. The `asan` preset (AddressSanitizer
and UBSan) builds into `build/asan`: `cmake --preset asan && cmake --build --preset asan && ctest
--preset asan`. ThreadSanitizer needs a TSan-built Qt (Qt's own synchronization is invisible to it
otherwise); set `PANBOORU_SANITIZE=thread` only against such a Qt.

Performance budgets (docs/NATIVE-PLAN.md section 14) are measured on synthetic data by
`tests/bench_*.cpp`, which the dev preset skips: `ctest --preset bench` prints each measurement
next to its budget and warns when one is over.

Run the app: `./build/dev/src/app/panbooru` (Linux) or `open build/dev/src/app/bundle.noindex/panbooru.app`
(macOS; Spotlight skips `*.noindex` folders, so it lists only the installed app).
`PANBOORU_DATA_DIR` points it at another data directory.
Before an upgrade migrates a library, the app copies it to `library.v<N>-backup.sqlite` next to
it (N: the schema version it had). To undo an upgrade, quit the app, delete `library.sqlite-wal`
and `library.sqlite-shm`, and copy the backup over `library.sqlite`. The dev app opens the real
library unless `PANBOORU_DATA_DIR` says otherwise: try a new migration on a copy first
(`tools/dev/worktree-data <dir>`, then `PANBOORU_DATA_DIR=<dir> tools/dev/reload`).

Android (arm64; tests and tools are not built): `tools/dev/android` builds the optimized app, signs it
with this machine's Android debug key (`~/.android/debug.keystore`), and installs and starts it on the
connected phone or running emulator (`--device <serial>` when there are several, `--no-install` to only
build `build/android/panbooru.apk`). Judge speed only on this build, never on a debug one. Logs go to
logcat (`adb logcat -s panbooru`). It needs, once:

- Qt for `android_arm64_v8a` with qtmultimedia, qtshadertools and qtimageformats (WebP), next to a
  desktop Qt of the same version with qtshadertools, in the main checkout's `build/qt-android/<version>/`:
  `aqt install-qt all_os android 6.12.0 android_arm64_v8a -m qtmultimedia qtshadertools qtimageformats
  --autodesktop -O build/qt-android`.
- The Android SDK with the NDK version Qt was built with (`ndk_version` in the Android Qt's
  `modules/Core.json`), and JDK 21.
- KDAB's prebuilt OpenSSL for HTTPS: `git clone --depth 1 https://github.com/KDAB/android_openssl.git
  build/android_openssl` in the main checkout.

Two faults of the API 37 emulator on macOS are not the app's: with its default graphics every icon is a
solid square (start it with `-gpu swiftshader`), and no app can play a video (its decoder is denied its
own memory). Check videos on a phone.

`QT_ANDROID_ROOT`, `QT_HOST_PATH`, `ANDROID_SDK_ROOT`, `ANDROID_NDK_ROOT`, `JAVA_HOME` and
`PANBOORU_ANDROID_OPENSSL` point it elsewhere.

Live reload while developing. When you finish a change (not after every edit), run:

```bash
tools/dev/reload
```

It builds the dev preset and then brings the running dev app up to date. If only QML changed, it
hot-reloads the QML in place: the backend and the claimed workspace stay alive, and QML state
starts over. If anything else changed, or a QML file was added or removed, it restarts the app.
It finds the running dev app however it was started, and a restart keeps that app's `PANBOORU_*`
environment and arguments. If the app is not running, it launches it with this shell's
`PANBOORU_*` variables. It exits non-zero and prints the errors when the build or the QML load
fails. `--restart` forces a restart and `--quit` stops the app. The app log is
`build/dev/dev-reload/app.log`.

Debug builds load QML from `src/app/qml` instead of the compiled-in copy, so the running app
always shows the source tree. Set `PANBOORU_QML_LIVE=0` to turn this off, or
`PANBOORU_QML_LIVE=watch` to also reload on every QML save.

For daily use, `tools/dev/release` builds the `release` preset (optimized, QML compiled in) and, on
macOS, installs it as `~/Applications/Panbooru.app`; run it again to update that copy. It opens the
same library as the main dev app, so only one of the two can run at a time.

Several agents often work at the same time. In the shared checkout, `tools/dev/reload` builds only
the app, so another agent's unfinished test does not block it; an unfinished change of theirs under
`src/` still can. Then wait or say so; never edit or revert their files. For a larger or longer
change, work in a git worktree on its own branch off `native`, and merge it back when done. In T3 Code,
move the thread into its worktree with `t3_worktree_handoff` (`baseRef: "native"`, `startFromOrigin:
false`, since local `native` is often ahead of the remote; call it last in the turn), not with `git
worktree add` or another tool: the sidebar shows each thread's branch, and it stays on `native` for a
worktree T3 Code didn't make. A thread that already has a worktree stays in it. Subagents don't hand
off; a separate thread or delegate gets its worktree when it is launched. Outside T3 Code, use `git
worktree add`.

A worktree has its own `build/`, and `tools/dev/reload` there runs its own dev app on its own library
(`build/dev/dev-data`, cloned copy-on-write from the main library on first launch by
`tools/dev/worktree-data`), next to the main dev app: one process may open a library at a time.
Delete `build/dev/dev-data` for a fresh copy. A worktree's debug build carries the worktree's folder name in
the window title, the macOS app name and a coloured Dock icon, so side-by-side apps can be told apart. The Gelbooru login (OS keychain) and the cache
folder are shared by all of them.

Don't use computer use (screenshots, clicking or typing in the desktop app) to verify a fix. Verify
with tests and `tools/dev/reload`, and when only the running app can show the result, say what to
check and leave that to the user.

When the work is completely done (built, tests pass, `tools/dev/reload` run where it applies),
commit it. Don't commit half-finished work along the way, and commit only the files your change
touched, not unrelated edits already in the working tree.

Browse the docs with [Zensical](https://zensical.org): `tools/docs/serve` previews them at
http://localhost:8765 and reloads on save (restart it after adding or removing a doc);
`tools/docs/build` writes a static site to `build/docs`. The first run installs Zensical into
`build/docs-venv` (version pinned in `tools/docs/requirements.txt`). Sidebar order and names are
the `nav` in `zensical.toml`; add new docs there.

Import a legacy library (read-only against the source; run against a copy first):

```bash
./build/dev/tools/import-legacy/import-legacy --from <legacy data dir> --to <new data dir> [--verify-only] [--copy]
```

## Invariants

- The database is touched only from `DbThread`. The GUI thread never runs SQL or blocks on I/O.
- No process-wide singletons in `src/app`: controllers take their `Backend` explicitly
  (`BackendClient`); QML gets it from the engine's `AppContext` (singletons via `create`, which
  only runs when the class is not default-constructible; instantiated types in
  `componentComplete`).
- All network access goes through `SafeFetcher` (`backend.fetcher()`), which applies the destination policy.
  No direct `QNetworkAccessManager` use elsewhere.
- Never log passwords, tokens, Gelbooru user ids or API keys. Log through one redacting logger.
  Credentials live in the OS keychain via `SecretStore`.
- Never commit `.env`, key files, credentials, or data directories.
- QML never sees upstream URLs or API keys; media and API calls go through the backend only, no direct
  third-party URLs.
- Ported logic must match the TypeScript behavior: add a vector case before changing a ported function.
- Posts are addressed by a post key (`core::PostKey`) everywhere outside `src/backend/source/`: the bare id on
  Gelbooru, `<booru>:<id>` on any other booru. QML never parses or builds keys; it passes them through.
- The network allow-list is per booru and owned by `BooruRegistry`: only `BooruRegistry` calls
  `SafeFetcher::setDestinations`, and only `BooruSetup` adds boorus or sets a probe. One exception, a
  constant in the destination policy: the image lookup's own request kind, the only POST, reaches exactly
  `https://saucenao.com/search.php`, and no other kind reaches SauceNAO.
- An image leaves the computer only in a lookup the user started ("Find on Gelbooru"), with a SauceNAO key
  saved, and after Gelbooru answered that it doesn't have the exact file. It goes as a small re-encoded
  JPEG without name or metadata.
- Credentials stay with their booru (`booru.<id>.*` keychain keys, Gelbooru's names unchanged) and go only to
  that booru's API host.
- Booru icons reach QML only through the `image://booru/<id>` provider. The offline network guard stays
  closed to `data:` URLs.
- An md5 match counts as the same saved file only between different boorus, never within one.
- A view, saved search, import or download keeps the booru it was created with and never falls back to
  another. A booru that is off or removed fails it with a message.
- A post placed in a feed never moves, and its tile keeps the key it was first shown with.
- A Multi-Booru search never sends a broader query than typed: a booru that lacks a required tag fails for
  that search.
- Tag matches are stored per booru; a user's correction is never overwritten by a lookup.
- Replies of other boorus are always checked locally for rating and blacklist, since their servers may not
  apply them.
- Formatting: `.clang-format` for C++; tabs in JSON/YAML/JS per `.editorconfig`.
