# Compose app, Milestone 1 (feel comparison) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A pure Kotlin/Compose Android app that searches Gelbooru, shows results in the Panbooru
justified gallery and opens them in a swipeable, zoomable viewer, so its feel can be compared with
the Qt build on the same phone.

**Architecture:** A Gradle project in `compose/` with three modules:
- `core`: pure Kotlin logic ports, tested against `tests/vectors`;
- `backend`: Android library with the policy-checked HTTP client, Keystore secrets, Gelbooru
  client and media derivatives;
- `app`: Compose UI.

One `Backend` object is built in `PanbooruApp` and passed down. There is no library and no SQLite
yet (Milestone 2).

**Tech Stack:** Kotlin 2.x, Jetpack Compose (BOM), coroutines, kotlinx.serialization, OkHttp 4,
Coil 3, Telephoto `zoomable-image-coil3`, Media3 ExoPlayer, JUnit 5, Robolectric, Compose UI tests.

**Spec:** `docs/superpowers/specs/2026-12-08-compose-app-design.md` (approved). The C++ sources
named in each task are the behavioural reference; `docs/NATIVE-PLAN.md` sections 5 and 6 define
recipes and network rules.

## Global Constraints

- Package id `org.panbooru.compose`, app label "Panbooru (Compose)". `minSdk` 29, arm64 release; debug builds also run on the emulator.
- `core` has no Android imports; `core` and `backend` have no Compose imports.
- Every outbound request goes through `SafeClient` (Task 3). No other `OkHttpClient` instance, no direct URL loading in UI code (Coil fetches through the backend fetcher, Task 6).
- UI code never sees upstream URLs or API keys; it addresses media by `MediaKey` (Task 5).
- Never log passwords, API keys or Gelbooru user ids; all logging goes through `Log.redacted` (Task 4).
- Look: dark Panbooru theme. Background `#0c0d10`, text `#dddde3`, muted text `#8f99aa`, accent `#bcc9e4`, squircle radius 23, tile gap 4, default row height 190 (range 110..300), touch targets 48 dp.
- No "·" separator in any UI text.
- Ported functions match their vectors exactly. A vector or C++ test case that fails is a bug in the port, never a reason to edit the case.
- Commits end with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`; commit only files the task touched.

## Review Focus

1. **Gelbooru rate limiting (HTTP 429 or 5xx).** The gallery shows a "Gelbooru is rate limiting requests. Try again shortly." state with Retry, and it never retries in a loop. Test: Task 5, `rateLimitedIsReportedNotRetried`.
2. **Posts with width or height 0 or missing.** They are laid out as square tiles, not dropped, and they never divide by zero. Test: Task 2, `zeroSizedPostBecomesSquare`.
3. **Half-configured credentials** (user id without API key). Nothing is sent and the UI says the credentials are incomplete. It never silently searches anonymously. Test: Task 5, `partialCredentialsSendNothing`.
4. **Network lost mid-scroll** while the next page loads. The footer shows Retry, and already-loaded tiles stay. Test: Task 8, `pageFailureKeepsLoadedPosts`.
5. **HTML-escaped tag names** (`girls&#039;_frontline`) in post tags. They are shown and searched decoded. Test: Task 5, `tagEntitiesDecoded`.

---

### Task 1: Gradle project and `justify` port

**Files:**
- Create: `compose/settings.gradle.kts`, `compose/build.gradle.kts`, `compose/gradle/libs.versions.toml`, Gradle wrapper, `compose/core/build.gradle.kts`, `compose/backend/build.gradle.kts`, `compose/app/build.gradle.kts` (empty `MainActivity` showing the background colour)
- Create: `compose/core/src/main/kotlin/org/panbooru/core/Justify.kt`
- Create: `compose/core/src/test/kotlin/org/panbooru/core/VectorFile.kt`, `JustifyTest.kt`
- Modify: `AGENTS.md` (new "Compose app (experiment)" section: layout, commands below)

**Interfaces:**
- Produces: `data class JustifiedItem(val id: String, val width: Double, val height: Double)`; `const val THUMBNAIL_GAP = 4.0`; `fun justifyRows(items: List<JustifiedItem>, containerWidth: Double, targetHeight: Double): List<List<JustifiedItem>>`
- Produces: test helper `fun vectorFile(name: String): JsonObject`, which reads `../tests/vectors/<name>.json` relative to the repo root through the Gradle property `vectorsDir`.

- [ ] **Step 1: Scaffold the build.** `./gradlew :app:assembleDebug` builds, and the app launches on the emulator with a `#0c0d10` screen.
- [ ] **Step 2: Write `JustifyTest`.** It runs one dynamic test per case in `justify.json`: `justifyRows(case.items, case.containerWidth, case.targetHeight)` equals `case.rows`, with widths and heights compared within 1e-9. It also asserts the file's `gap` equals `THUMBNAIL_GAP`.
- [ ] **Step 3: Run `./gradlew :core:test`.** Expected: FAIL, `justifyRows` is unresolved.
- [ ] **Step 4: Port `justifyRows` from `src/core/justify.cpp`.**
- [ ] **Step 5: Run `./gradlew :core:test`.** Expected: PASS, every case green.
- [ ] **Step 6: Commit** with `AGENTS.md`: "Compose app: Gradle project and justify port".

### Task 2: Gallery layout and squircle path

**Files:**
- Create: `compose/core/src/main/kotlin/org/panbooru/core/GalleryLayout.kt`, `Squircle.kt`
- Test: `compose/core/src/test/kotlin/org/panbooru/core/GalleryLayoutTest.kt`, `SquircleTest.kt`

**Interfaces:**
- Consumes: `justifyRows`, `THUMBNAIL_GAP`.
- Produces:
  - `data class GalleryPost(val id: String, val width: Double, val height: Double)`;
  - `data class GalleryTile(val index: Int, val id: String, val x: Double, val width: Double, val height: Double)`;
  - `data class GalleryRow(val y: Double, val height: Double, val firstIndex: Int, val tiles: List<GalleryTile>)`;
  - `class GalleryLayout` with:
    - `fun setGeometry(containerWidth: Double, targetHeight: Double): Boolean`
    - `fun setPosts(posts: List<GalleryPost>)`
    - `fun append(posts: List<GalleryPost>)`
    - `val rows: List<GalleryRow>`
    - `val contentHeight: Double`
    - `fun rowForIndex(index: Int): Int`
  - `MIN_CONTAINER_WIDTH = 320.0`.
- Produces: `fun squirclePath(width: Double, height: Double, radius: Double? = null, ox: Double = 0.0, oy: Double = 0.0): String` and `const val SQUIRCLE_RADIUS = 23.0`.

- [ ] **Step 1: Write `GalleryLayoutTest`.**
  - Port every test function in `tests/tst_gallerylayout.cpp` with the same inputs and assertions.
  - Add `zeroSizedPostBecomesSquare`: a post with width 0 and height 0, at width 900 and target 140, gives one tile with `width == height`, and no NaN anywhere in `rows`.
- [ ] **Step 2: Write `SquircleTest`.** It runs every case in `squircle.json` (`op` = `squirclePath`) and compares the result string exactly.
- [ ] **Step 3: Run `./gradlew :core:test`.** Expected: FAIL, unresolved symbols.
- [ ] **Step 4: Port `src/core/galleryLayout.cpp` and `src/core/squircle.cpp`.** Do the same zero-size normalisation `galleryLayout.cpp` applies; if it applies none, treat a missing size as 1:1.
- [ ] **Step 5: Run `./gradlew :core:test`.** Expected: PASS.
- [ ] **Step 6: Commit** "Compose app: gallery layout and squircle ports".

### Task 3: Destination policy and `SafeClient`

**Files:**
- Create: `compose/backend/src/main/kotlin/org/panbooru/backend/net/DestinationPolicy.kt`, `SafeClient.kt`
- Test: `compose/backend/src/test/kotlin/org/panbooru/backend/net/DestinationPolicyTest.kt`, `SafeClientTest.kt` (MockWebServer, Robolectric not needed)

**Interfaces:**
- Produces:
  - `enum class FetchKind { Api, Media }`;
  - `data class Verdict(val ok: Boolean, val reason: String = "")`;
  - `data class DestinationOptions(...)`, with defaults exactly as in `destinationpolicy.h`;
  - `fun checkUrl(url: HttpUrl, kind: FetchKind, options: DestinationOptions): Verdict`
  - `fun isBlockedAddress(address: InetAddress): Boolean`
  - `fun checkAddresses(answers: List<InetAddress>): Verdict`
- Produces: `class SafeClient(options: DestinationOptions = DestinationOptions(), dns: Dns = Dns.SYSTEM)` with `suspend fun get(url: HttpUrl, kind: FetchKind): FetchResult`. `FetchResult` is a sealed type: `Ok(bytes, contentType)`, `Rejected(reason)`, `Http(status)`, `RateLimited`, `Network(message)`.
- Rejection reason strings are exactly: invalid-url, scheme, userinfo, fragment, port, query, ip-literal, host, path, dns, address, redirect.

- [ ] **Step 1: Write `DestinationPolicyTest`.** Port every case of `tests/tst_destinationpolicy.cpp` with the same URLs, addresses and expected reasons.
- [ ] **Step 2: Write `SafeClientTest`.**
  - `redirectIsRefused`: a 302 gives `Rejected("redirect")`, and the location is never requested.
  - `blockedDnsAnswerRefused`: a fake `Dns` returning `127.0.0.1` gives `Rejected("address")`.
  - `status429IsRateLimited`
  - `status503IsRateLimited`
- [ ] **Step 3: Run `./gradlew :backend:testDebugUnitTest`.** Expected: FAIL.
- [ ] **Step 4: Implement both.**
  - `SafeClient` builds a single `OkHttpClient` with `followRedirects(false)` and `followSslRedirects(false)`.
  - A `Dns` wrapper applies `checkAddresses` (this pins the connection to the checked answers).
  - An application interceptor applies `checkUrl` before any connection.
- [ ] **Step 5: Run the tests.** Expected: PASS.
- [ ] **Step 6: Commit** "Compose app: destination policy and SafeClient".

### Task 4: Secrets and redacting log

**Files:**
- Create: `compose/backend/src/main/kotlin/org/panbooru/backend/SecretVault.kt`, `Log.kt`
- Test: `compose/backend/src/test/kotlin/org/panbooru/backend/LogTest.kt`, `compose/backend/src/androidTest/kotlin/org/panbooru/backend/SecretVaultTest.kt`

**Interfaces:**
- Produces: `class SecretVault(context: Context)`:
  - `fun get(key: String): String?` returns `""` when unset and `null` when unreadable;
  - `fun set(key: String, value: String): Boolean`
  - `fun remove(key: String)`
  - The cryptography is a port of `src/app/android/src/org/panbooru/app/SecretVault.java`: AES-256-GCM, Keystore alias `panbooru.secrets`, its own prefs file.
- Produces: `object SecretKeys { USER_ID = "gelbooru.userId"; API_KEY = "gelbooru.apiKey"; VALIDATED = "gelbooru.validated" }`. Copy these from `gelbooruclient.h`; use the C++ strings if they differ.
- Produces: `object Log { fun redacted(tag: String, message: String) }`, which strips the values of `api_key`, `user_id`, `pass_hash` and `Authorization` before calling `android.util.Log`.

- [ ] **Step 1: Write the tests.**
  - `LogTest.redactsQueryCredentials`: `"...&api_key=abc&user_id=42"` logs as `"...&api_key=REDACTED&user_id=REDACTED"`.
  - `SecretVaultTest`, instrumented: a value set then read gives the same value, and an unset key gives `""`.
- [ ] **Step 2: Run the tests.** Expected: FAIL.
- [ ] **Step 3: Implement both.**
- [ ] **Step 4: Run** `./gradlew :backend:testDebugUnitTest :backend:connectedDebugAndroidTest` (emulator). Expected: PASS.
- [ ] **Step 5: Commit** "Compose app: Keystore secrets and redacting log".

### Task 5: Gelbooru client and normalisation

**Files:**
- Create: `compose/backend/src/main/kotlin/org/panbooru/backend/source/GelbooruNormalize.kt`, `GelbooruClient.kt`, `MediaKey.kt`
- Test: `compose/backend/src/test/kotlin/org/panbooru/backend/source/GelbooruNormalizeTest.kt`, `GelbooruClientTest.kt`

**Interfaces:**
- Consumes: `SafeClient`, `SecretVault`, `SecretKeys`.
- Produces:
  - `data class Post(val id: String, val tags: List<String>, val width: Int, val height: Int, val rating: String, val score: Int?, val postedAtMs: Long?, val mediaType: MediaType)`;
  - `enum class MediaType { Image, Animated, Video }`;
  - `data class MediaKey(val postId: String, val variant: Variant)` with `enum class Variant { Preview, Sample, File }`. The upstream URLs live only in `GelbooruClient`'s in-memory `MediaUrls` map.
- Produces: `class GelbooruClient(safe: SafeClient, vault: SecretVault)`:
  - `suspend fun search(tags: String, page: Int): SourceResult<SearchPage>`, where `SearchPage(posts, total: Long?)` and `limit` is 20 (as in `sourceservice.cpp`);
  - `suspend fun autocomplete(prefix: String): SourceResult<List<Tag>>`, with `orderby=count`, `limit=10` and `name_pattern = tagPrefix(prefix)`;
  - `suspend fun validate(userId: String, apiKey: String): SourceResult<Unit>`;
  - `fun mediaUrl(key: MediaKey): HttpUrl?`
- `sealed interface SourceResult<out T>` with `Ok<T>(val value: T)` and `Failure(val reason: Reason, val message: String)`. `enum class Reason { Auth, Invalid, RateLimited, Unavailable, Credentials }` mirrors `UpstreamResult::Reason`; `message` is the user message from `sourceservice.cpp`.

- [ ] **Step 1: Write `GelbooruNormalizeTest`.**
  - Port the normalisation and `postedAtMs` cases from `tests/tst_gelboorufetcher.cpp`, and any other test covering `gelboorunormalize`.
  - `tagEntitiesDecoded`: post tags `"girls&#039;_frontline a&amp;b"` give `["girls'_frontline", "a&b"]`.
- [ ] **Step 2: Write `GelbooruClientTest`** (MockWebServer behind a test `SafeClient` that allows its host).
  - `searchSendsLimitAndPid`: page 2 requests `pid=2&limit=20&json=1`.
  - `credentialsAppendedOnce`: `user_id` and `api_key` appear exactly once.
  - `partialCredentialsSendNothing`: a stored user id with an empty key gives `Credentials`, and the server receives no request.
  - `rateLimitedIsReportedNotRetried`: a 429 gives `RateLimited`, and the server receives exactly one request.
- [ ] **Step 3: Run the tests.** Expected: FAIL.
- [ ] **Step 4: Implement**, porting from `gelboorunormalize.cpp`, `gelbooruclient.cpp` and `sourceservice.cpp`.
- [ ] **Step 5: Run the tests.** Expected: PASS.
- [ ] **Step 6: Commit** "Compose app: Gelbooru client".

### Task 6: Media derivatives and the Coil fetcher

**Files:**
- Create: `compose/backend/src/main/kotlin/org/panbooru/backend/media/Recipes.kt`, `DerivativeCache.kt`, `MediaFetcher.kt` (Coil `Fetcher.Factory<MediaKey>` and `Keyer<MediaKey>`)
- Test: `compose/backend/src/test/kotlin/org/panbooru/backend/media/RecipesTest.kt` (Robolectric, native graphics)

**Interfaces:**
- Consumes: `GelbooruClient.mediaUrl`, `SafeClient.get(…, FetchKind.Media)`.
- Produces:
  - `enum class Recipe { Thumb, Display }`;
  - `fun render(source: ByteArray, recipe: Recipe): Rendered?`, where `Rendered(bytes, mime, width, height)`;
  - `class DerivativeCache(dir: File, maxBytes: Long = 512 MiB)`;
  - `fun ImageLoader.Builder.panbooruMedia(client: GelbooruClient, safe: SafeClient, cache: DerivativeCache)`, which registers the fetcher and keyer.
- Recipes (`docs/NATIVE-PLAN.md` section 5):
  - Thumb: fit inside 320x320, JPEG q85, or WebP q75 when the source has alpha.
  - Display: fit inside 1920x1080, WebP q75.
  - Both: no upscaling, EXIF orientation applied, sources over 16.7 MP refused (JPEG up to 268 MP, decoded with sampling), inputs over 32 MiB refused.
- Thumb renders from `Variant.Preview` when the post has one, else `Sample`. The viewer loads `Display` from `Sample`, else `File`. Animated and video posts get a first-frame thumb.

- [ ] **Step 1: Write `RecipesTest`.**
  - `thumbFitsAndNeverUpscales`: 1000x500 gives 320x160 JPEG, and 100x50 stays 100x50.
  - `alphaThumbIsWebp`
  - `exifRotationApplied`: a fixture with orientation 6 comes out rotated.
  - `oversizedRefused`: a 5000x5000 PNG gives `null`.
- [ ] **Step 2: Run.** Expected: FAIL.
- [ ] **Step 3: Implement.** Decode with `BitmapFactory` and `inSampleSize` to the nearest power of two above the target, then scale. Cache files go to `cacheDir/derivatives/<recipe>/<postId>.<ext>` with LRU eviction by access time.
- [ ] **Step 4: Run.** Expected: PASS.
- [ ] **Step 5: Commit** "Compose app: media recipes and Coil fetcher".

### Task 7: App shell, theme and settings

**Files:**
- Create in `compose/app/src/main/kotlin/org/panbooru/app/`:
  - `PanbooruApp.kt`: an `Application` that builds the `Backend` and the Coil `ImageLoader`;
  - `Backend.kt`: holds `SafeClient`, `SecretVault`, `GelbooruClient` and `DerivativeCache`;
  - `theme/Theme.kt`, `theme/Squircle.kt` (a `Shape` from `squirclePath`);
  - `shell/Shell.kt`: edge to edge, drawer, `PredictiveBackHandler` stack;
  - `settings/SettingsScreen.kt`;
  - `Prefs.kt`: DataStore with `rowHeight` (110..300, default 190) and `searchBarPosition` (Top/Bottom, default Bottom).
- Test: `compose/app/src/androidTest/kotlin/org/panbooru/app/SettingsScreenTest.kt`

**Interfaces:**
- Consumes: Tasks 3 to 6.
- Produces:
  - `val LocalBackend = staticCompositionLocalOf<Backend>`;
  - `sealed interface Screen { Explore; Viewer(index: Int); Settings }`;
  - `class AppNavigator`: `push(Screen)`, `pop(): Boolean`, `val stack: StateFlow<List<Screen>>`.
  - Back at the root returns `false`, so the system's predictive back-to-home runs.

- [ ] **Step 1: Write `SettingsScreenTest`.**
  - `validateShowsResult`: with a fake `GelbooruClient` returning `Auth`, pressing Validate shows "Gelbooru rejected these credentials" (or the C++ wording if it differs).
  - `apiKeyFieldIsMasked`
- [ ] **Step 2: Run** `./gradlew :app:connectedDebugAndroidTest`. Expected: FAIL.
- [ ] **Step 3: Implement.**
  - `enableEdgeToEdge()`, with a 0→60% black scrim behind the status bar.
  - Drawer items: Explore, Settings. Library items come in Milestone 2.
- [ ] **Step 4: Run.** Expected: PASS. Then on the Pixel: credentials typed by the owner validate, and back at the root shows the home preview.
- [ ] **Step 5: Commit** "Compose app: shell, theme, settings".

### Task 8: Explore: search bar, autocomplete, gallery

**Files:**
- Create in `compose/app/src/main/kotlin/org/panbooru/app/explore/`: `ExploreViewModel.kt`, `ExploreScreen.kt`, `SearchBar.kt`, `Gallery.kt`, `Tile.kt`
- Test: `compose/app/src/test/kotlin/org/panbooru/app/explore/ExploreViewModelTest.kt`, `compose/app/src/androidTest/kotlin/org/panbooru/app/explore/GalleryTest.kt`

**Interfaces:**
- Consumes: `GelbooruClient.search/autocomplete`, `GalleryLayout`, `MediaKey`, `Prefs`.
- Produces: `class ExploreViewModel(client: GelbooruClient)` with:
  - `val state: StateFlow<ExploreState>`, where `ExploreState(query, posts: List<Post>, rows: List<GalleryRow>, paging: PageState, error: SourceResult.Failure?, suggestions: List<Tag>)` and `PageState` is `Idle`, `Loading`, `Failed` or `End`;
  - `fun submit(query: String)`, `fun loadMore()`, `fun retry()`, `fun width(px: Double)`, `fun suggest(prefix: String)`.
- Behaviour:
  - Load the next page when the last laid-out row is within 1.5 screen heights.
  - Autocomplete is debounced by 150 ms and completes the last token.
  - At the bottom, the search bar floats above the gesture bar, hides when scrolling down and shows when scrolling up, rides above the IME (`imePadding`), and opens suggestions upward.

- [ ] **Step 1: Write `ExploreViewModelTest`** (fake client).
  - `submitLoadsFirstPage`
  - `loadMoreAppendsWithoutRelayingEarlierRows`: the first page's row geometry is unchanged after an append.
  - `pageFailureKeepsLoadedPosts`: page 2 fails, the posts are kept, `paging == Failed`, and `retry()` loads page 2.
  - `emptyPageMeansEnd`
- [ ] **Step 2: Write `GalleryTest`.**
  - `tapOpensViewer`
  - `rowsUseLayoutGeometry`: tile bounds match `GalleryRow` within 1 px.
- [ ] **Step 3: Run.** Expected: FAIL.
- [ ] **Step 4: Implement.**
  - `LazyColumn` with one item per `GalleryRow`, keyed by `firstIndex`. Each row is a `Row` of absolutely sized tiles clipped by the squircle shape, with a 4 dp gap.
  - Coil `AsyncImage` with `MediaKey(post.id, Preview)`.
  - The rating filter is out of scope here: plain tags only.
- [ ] **Step 5: Run.** Expected: PASS.
- [ ] **Step 6: Commit** "Compose app: explore and gallery".

### Task 9: Viewer

**Files:**
- Create in `compose/app/src/main/kotlin/org/panbooru/app/viewer/`: `ViewerScreen.kt`, `ImagePage.kt`, `VideoPage.kt`, `InfoSheet.kt`
- Test: `compose/app/src/androidTest/kotlin/org/panbooru/app/viewer/ViewerTest.kt`

**Interfaces:**
- Consumes: `ExploreViewModel.state` (shared posts and `loadMore`), `MediaKey`, `AppNavigator`.
- Produces: `@Composable fun ViewerScreen(start: Int, explore: ExploreViewModel, onClose: () -> Unit)`.
- Behaviour:
  - `HorizontalPager` over posts, calling `loadMore()` when within 3 of the end.
  - Images use Telephoto `ZoomableAsyncImage` with Display, and double-tap zooms.
  - Video and animated posts use ExoPlayer on the File variant, resolved by `MediaFetcher` to a cache file, never by URL in UI code.
  - Swipe down at zoom 1 closes. Predictive back shrinks the page towards its tile and closes on commit.
  - The info sheet lists the tags. Tapping one goes back to Explore with that tag searched (the full tag action matrix comes in Milestone 4).

- [ ] **Step 1: Write `ViewerTest`.**
  - `swipeMovesToNextPost`
  - `nearEndLoadsMore`
  - `tagTapSearchesTag`
  - `backClosesViewer`
- [ ] **Step 2: Run.** Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run.** Expected: PASS.
- [ ] **Step 5: Commit** "Compose app: viewer".

### Task 10: Feel comparison on the Pixel

**Files:**
- Create: `compose/tools/measure.sh`, which installs the app, cold-starts it 5 times (`am start -W`), records `TotalTime`, the APK size and `dumpsys gfxinfo` jank stats after a scripted fling sequence (`input swipe 640 2200 640 1000 70`, ten times).
- Create: `docs/superpowers/specs/2026-12-08-compose-app-m1-results.md`

- [ ] **Step 1: Run `compose/tools/measure.sh`** against the Compose build. Run the same swipe sequence against the Qt build (`org.panbooru.app`), using `adb shell dumpsys gfxinfo` and the Qt build's frame log.
- [ ] **Step 2: Write the results doc.** It records, for both builds:
  - cold start (median of 5);
  - APK size;
  - janky frames during flings;
  - the owner's notes from using both side by side.
- [ ] **Step 3: Commit** "Compose app: milestone 1 feel comparison".

---

## Later milestones (one plan each, written when the previous milestone is done)

| Plan | Contents | Gate before writing it |
|---|---|---|
| M2 Library | `store` module: bundled SQLite, migrations v1–v5 verbatim with checksums, writer dispatcher; items, favorites, albums, saved searches, local query syntax (`tst_localquery` cases), removals with undo, covers (`cover.json`, `collectionsort.json`, `library.json` vectors) | M1 results reviewed by the owner and the experiment continued |
| M3 Jobs | original downloads (lease, retry, hash, progress), task sheet, collection imports, export ZIP, archive import, backup and restore with desktop compatibility test (restore a Qt backup, open it, counts match) | M2 done |
| M4 Workspaces and review | views and history, checkpoints, progress (`progress.json`), quick album (`quickalbum.json`), selection (`selection.json`), viewer nav and zoom (`navigation.json`, `zoom.json`), blacklist and safe mode, filters sheet, tag action matrix | M3 done |
| M5 Parity walk and verdict | every section of `docs/features/phone-layout.md` checked side by side on the Pixel; final comparison doc | M4 done |
