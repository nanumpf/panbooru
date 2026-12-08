# Panbooru for Android in Jetpack Compose (experiment)

Status: draft for approval, 8 December 2026.

## Intent

The Qt app runs on Android, but on a phone it keeps needing workarounds:
- the safe-area insets;
- keyboard geometry;
- the back gesture;
- the accessibility bridge stalling input;
- Flickable dropping the start of fast swipes.

The owner wants to find out, as an experiment, whether a fully native Android app is the better
path: a pure Kotlin app with a Jetpack Compose UI, no Qt and no C++. The question it answers: does
native Android feel enough better, and cost little enough, to be worth a second implementation?

Success:
- The Compose app reaches the Qt app's **phone-layout feature parity** (`docs/features/phone-layout.md`).
- It feels native: scrolling, flings, predictive back, edge-to-edge bars, the keyboard, TalkBack.
- The gallery and viewer are usable early (milestone 1), so feel can be compared long before
  parity.

## Goals, non-goals, anti-goals

Goals:
- A standalone Android app (`org.panbooru.compose`, installable next to the Qt build) that owns its
  library: SQLite store, Gelbooru source, media, jobs and workspaces, all in-process.
- **Behaviour parity** with the Qt app wherever the ported logic is covered by
  `tests/vectors/*.json`. The Kotlin ports pass the same vectors.
- **Schema compatibility.** The Kotlin app uses the same SQLite schema (migrations v1–v5 of
  `src/store/migrations.cpp`, verbatim) and the same `originals/` layout. A desktop backup restores
  on the phone, and a phone backup restores on desktop.
- The same security rules as the Qt app:
  - every outbound fetch goes through one policy-checked client;
  - credentials live in the Android Keystore;
  - nothing logs passwords, tokens, user ids or API keys.

Non-goals:
- Tablets, foldables and landscape layouts beyond "does not break".
- Desktop-only features: keyboard shortcuts, the command palette, drag and drop onto albums, hover
  actions, mouse navigation buttons, multiple windows.
- Downloads that continue after the app is closed (WorkManager). Jobs resume on the next launch, as
  on desktop.
- Sharing code with the Qt app, or Kotlin Multiplatform.

Anti-goals (a failure even if it works):
- A Material-default look. It must look like Panbooru: same dark theme, squircle tiles, typography
  and spacing. Otherwise the comparison measures the design, not the toolkit.
- Two diverging behaviours for the same logic. Where the vectors and the Kotlin code disagree, the
  Kotlin code is wrong.
- Changes to the Qt app or its data directory to make this work.

## Approaches

| | Approach | Trade-off |
|---|---|---|
| A | Compose UI on the existing C++ backend through one JNI bridge | One backend and one test suite; needs the Qt runtime loaded inside a non-Qt app and a new bridge. |
| **B (chosen)** | **Pure Kotlin: port backend and UI** | Fully native, smallest APK, no Qt anywhere. Costs a port of about 30k lines of C++ (backend about 18k, logic in controllers about 11k), and two backends to keep in step if the experiment wins. |
| C | Kotlin Multiplatform for everything | Rewrites the desktop app too. Dropped. |

The owner chose B.

## Design

### Project and stack

Location:
- A Gradle project in `compose/` at the repo root. Its build is separate from CMake.
- It reads the shared test vectors from `../tests/vectors`.
- `AGENTS.md` gets a short section on how to build and test it.

Stack (builder's calls, each replaceable if a better fit shows up):

| Concern | Choice |
|---|---|
| Language, UI | Kotlin 2.x, Jetpack Compose (Material 3 components restyled with a Panbooru theme) |
| Concurrency | Coroutines. One single-thread writer dispatcher for SQLite (the `DbThread` invariant). |
| SQLite | `androidx.sqlite` with the bundled driver (a known SQLite version on every device), plain SQL and hand-written mappers. The migrations are copied verbatim with their checksums. Not Room: Room would own the schema and break compatibility. |
| Network | OkHttp. A custom `Dns` and interceptor implement `DestinationPolicy`, and `followRedirects(false)`. |
| JSON | kotlinx.serialization |
| Images | Coil 3 with a custom `Fetcher` / `Keyer` for media refs. Derivatives are rendered with `ImageDecoder` / `BitmapFactory` (sampled decode, EXIF orientation) and encoded with `Bitmap.compress`. |
| Zoom | Telephoto (`zoomable-image-coil3`) |
| Video | Media3 ExoPlayer |
| Secrets | Android Keystore, AES-256-GCM. A Kotlin port of `SecretVault.java`. |
| Navigation | One activity. App history is our own back stack (workspace views), driven by `PredictiveBackHandler`. |
| DI | Manual: one `Backend` object built in `Application`. No singletons in UI code; screens get it passed in or through a CompositionLocal. |
| Tests | JUnit 5 for logic and vector tests, Robolectric or instrumented tests for SQLite and the network policy, and Compose UI tests for key flows. |

### Modules

```text
compose/
  core/        pure Kotlin ports of src/core (no Android imports), with vector tests
  store/       SQLite connection, migrations, writer dispatcher, backup API
  backend/     source (Gelbooru client, normalize, date walk), net (policy), library
               (items, albums, favorites, saved searches, tags, search/query, removals, covers),
               media (derivatives, remote media), jobs (originals, collection imports, archive
               import, export ZIP, backup), workspaces, blacklist, secrets, redacting log
  app/         Compose UI: theme, components, shell, explore, viewer, collections, settings,
               plus the per-screen view models that replace the Qt controllers
```

`core` and `backend` must not depend on Compose. `core` must not depend on Android.

### Porting rules

- Each `src/core/*.cpp` gets a Kotlin port and a test that runs its vector file. Before a ported
  function changes, a vector case is added, as in the Qt repo.
- Backend services are written from `docs/NATIVE-PLAN.md`, `docs/spec/` and the C++ sources.
  Behaviour matches; code structure need not.
- Logic in the Qt controllers that has no vectors (selection rules, viewer logic, justified rows
  model, progress) moves into `core` or a view model. The relevant `tests/tst_*.cpp` cases become
  Kotlin tests.

### UI

Phone layout only, following `docs/features/phone-layout.md`:
- **Explore:** a search bar with autocomplete. Its position is a setting, Top or Bottom (default
  Bottom); it hides on scroll and rides up with the keyboard. Next to it, a filters sheet and a ⋮
  menu.
- **Gallery:** justified rows in a `LazyColumn` (the `justify` port), squircle tiles. Tap opens,
  long-press selects, and the selection bar acts on the selection.
- **Viewer:** `HorizontalPager` between posts, Telephoto zoom, video, a bottom sheet for info and
  tags with the tag action matrix, and swipe down to close.
- **Shell:**
  - a modal navigation drawer: views, albums, favorites, saved searches, settings;
  - the task bar as a sheet;
  - toasts with undo.
- **Edge to edge:** content draws under both system bars, with a scrim behind the status bar.
- **Back:** Android's predictive back previews leaving the app at the root. Inside the app, sheets,
  the viewer and the drawer animate with back progress.

### Data and migration between apps

- The app starts with an empty library.
- **Settings → Library** offers restore from a desktop backup (a folder chosen with the Storage
  Access Framework: `library.sqlite` plus `originals/`) and import of a `panbooru-archive-1` ZIP.
- Gelbooru credentials are entered in Settings and never migrated.
- If one app's schema moves ahead, a new migration lands in both apps together. Either app refuses
  to restore a backup whose schema version is newer than its own, as the Qt app does today.
- Derivatives and cover previews are never restored; they are regenerated lazily.

## Milestones

1. **Feel comparison.** Gelbooru search, gallery and viewer, with no library. Credentials, policy
   client, derivatives cache and the justify port.
2. **Library.** Store and migrations; favorites, albums and saved searches; local search with the
   Gelbooru syntax; removals with undo; covers.
3. **Jobs.** Original downloads with the task sheet, collection imports, export ZIP, archive import,
   backup and restore.
4. **Workspaces and review.** Views and history, checkpoints, the reviewed frontier and last viewed,
   quick album, blacklist and safe mode.
5. **Parity walk and verdict.** Every item in the phone-layout doc checked on the Pixel, side by side
   with the Qt build. Then a short written comparison: feel, APK size, startup time, effort spent.

## Constraints

- Android 10 (API 29) or newer. Release builds target arm64; debug builds also run on the emulator.
- Credentials and API keys are never logged. Logs go through one redacting logger.
- No `.env`, keystores, credentials or data directories committed.
- No "·" as a separator in any UI text, docs or mockups.

## Left to the builder

- Exact library versions, Gradle setup, and package layout inside each module.
- Mapper and statement style for SQLite.
- How to mirror the visual theme (tokens from `Theme.qml` and the design handoff in `docs/spec/`).
- The derivative recipe implementation, as long as it matches the recipes in `docs/NATIVE-PLAN.md`
  section 5 visually.

## Calls made without the owner (check these)

- The app lives in `compose/` in this repo, not in a new repository.
- Its package id is separate, so both apps can be installed side by side.
- The schema is identical to the Qt app's, so backups move between the two apps.
- It copies the Qt app's look instead of using Material defaults.
- Milestone 1 has no library, so the feel can be compared early.
- No downloads after the app is closed (no WorkManager) in this experiment.
- Minimum Android version 10.

## Milestone 2 notes

- The schema is v7. The Qt app added the v6 and v7 blacklist migrations after this design was
  written; all seven are copied, and their checksums match the Qt ones.
- Moved to milestone 4: safe mode, the tag blacklist, the filters sheet, quick album, selection and
  the selection bar.
- Queued posts are shown in collections until milestone 3 runs downloads. Desktop hides them until
  they are downloaded.
- Deleting an album can be undone.
