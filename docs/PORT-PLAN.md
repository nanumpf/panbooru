# Panbooru — Qt 6 client port plan

> **Partly superseded.** [`NATIVE-PLAN.md`](NATIVE-PLAN.md) replaces decision D3, section 2 (API contract), section 5.1 (cookies) and section 5.3 (video proxy). The app no longer talks to the Node server. The rest (UI behavior, core ports, view model) still applies.


Drafted 28 November 2026. Scope: replace the SvelteKit browser client with a native Qt 6 desktop client for macOS and Linux. **The Node server (`panbooru/src/lib/server/`, `dispatch()`) stays unchanged** and remains the only owner of the database, media, jobs and Gelbooru credentials.

**Authority:** product behavior comes from [`Panbooru-UI-Decisions.md`](spec/Panbooru-UI-Decisions.md) (authoritative for UI), then [`Panbooru-Specification.md`](spec/Panbooru-Specification.md) and [`Panbooru-Album-Fan-Specification.md`](spec/Panbooru-Album-Fan-Specification.md). This plan does not change product behavior. Where the spec says "browser" it is read as "client".

**Measured from the current tree:** about 14.8k lines of Svelte (largest: `Viewer.svelte` 2,628, `Sidebar.svelte` 1,944, `SearchField.svelte` 1,013), about 5.4k lines of client TypeScript in `src/lib/`, and about 10k lines of server TypeScript (not ported). Page routes: `/`, `/albums`, `/albums/[id]`, `/favorites`, `/saved`, `/settings`, `/login`, `/setup`.

---

## 1. Decisions to confirm before starting

| # | Decision | Recommendation | Why it matters |
|---|---|---|---|
| D1 | Language | **Confirmed: C++20 + QML (Qt Quick)**, with logic and models in C++ | Gallery virtualization, image/video pipelines and shortcut handling want C++ models. PySide6 is faster to write but slower for 10k+ item grids and harder to package. |
| D2 | Qt version | Latest **Qt 6 LTS** at project start (6.8 or newer) | FFmpeg multimedia backend is the default since 6.5. Pin one version for both platforms. |
| D3 | Where the server runs | Client takes a **server URL** (default `http://127.0.0.1:<port>`). Optional later: client launches a local Node server as a child process. | Keeps the client independent of how the server is deployed (Docker, local). |
| D4 | Keep the web client? | Keep it while the Qt client reaches parity; remove nothing from `panbooru/` as part of this work | The web client is the behavioral reference and the e2e suite stays valid. |
| D5 | Styling | **Qt Quick Controls "Basic" style, fully custom-themed** | The spec defines a custom look (squircles, blurred surfaces, rounded popovers). Native platform styles would fight it. |
| D6 | Interface sounds | Confirm whether they stay | The spec calls them mandatory, but the working tree currently deletes `sounds.ts` and `static/sounds/*.wav`. Port only if they are meant to return (`QSoundEffect`). |

---

## 2. What the client must talk to (API contract)

There is **no machine-readable API contract** in the repo; the contract is the route code. Observed surface (all JSON via `jsonData` / `jsonError`; errors carry a code such as `FORBIDDEN`, `UNAUTHORIZED`, `RATE_LIMITED`, `NOT_FOUND`):

- **Auth/setup:** `POST /api/setup/owner` (needs the `bootstrap.token` file's contents from the server data dir plus a password), `POST /api/auth/login`, `POST /api/auth/logout`, `POST /api/auth/password`, `GET /api/auth/session`, `GET /api/ready`, `GET /health` (unauthenticated).
- **Settings:** `GET /api/settings/gelbooru`, `POST /api/settings/gelbooru/validate` (credentials never returned).
- **Source (Gelbooru through the server):** `POST /api/source/gelbooru/search`, `/date-bounds`, `/tags`, `/autocomplete`, `GET /api/source/gelbooru/posts/:id`.
- **Library:** favorites (`POST`, `DELETE /:id`, `GET /lookup`, `/suggestions`), albums (list, create, `:id` get/delete, `/name`, `/pin`, `/open`, `/cover`, `/items`, `/items/:id`, `/suggestions`, `/membership`, `album-lookup`), saved searches (list, create, `:id`, `/cover`, `/open`, `/match`), removals (`/removals/:id/undo`), imports and jobs (`/imports`, `/imports/:id/...`, `pause-all`, `resume-all`, `/jobs`, `/jobs/:id/(retry|dismiss|cancel)`, `gelbooru-favorite-imports`), `POST /exports` (ZIP), `GET /originals/:id`.
- **Media:** `GET|HEAD /api/media/<ref>` with `?recipe=` (derivative recipes, including `sample`) or `?download=1`; supports single `Range`.
- **Workspaces:** `GET|POST /api/workspaces`, `:id` get/patch/delete, `claim`, `heartbeat`, `release`, `PUT checkpoint`.

Constraints the client must respect:

- **Session cookie** `panbooru_session`. A native client must keep a cookie jar and persist it.
- **Origin check:** `sameOrigin()` accepts requests with **no `Origin` header**. The Qt client must **not send an `Origin` header** (Qt does not by default) and must never send a mismatching one.
- **Rate limiting** on setup and login (HTTP 429, `retryable`): surface it, do not loop.
- **Maintenance mode:** non-GET library calls can be refused while a backup/restore runs; show the error, keep state.
- **Polling, not push:** the web client polls jobs every 2 s (`Sidebar.svelte`, `library-refresh.ts`, settings import) and heartbeats workspaces on a timer. There is no SSE/WebSocket. The Qt client does the same.
- **Secrets:** AGENTS.md invariants apply to the client too: never log passwords, session tokens, Gelbooru ids or API keys; redact upstream URLs.

**Step 0 deliverable:** write `client-qt/docs/api.md` (endpoint inventory with request/response samples captured from the running server) and generate typed C++ DTOs from it. Do not invent fields: capture them from real responses.

---

## 3. Architecture

New top-level directory **`client-qt/`** (CMake). Nothing under `panbooru/` is modified.

```text
client-qt/
  CMakeLists.txt
  src/
    net/        ApiClient, CookieJar, ErrorEnvelope, RangeDevice, MediaProvider
    core/       ported pure logic (see section 4), no Qt GUI types
    models/     QAbstractListModel subclasses (gallery rows, albums, saved searches, tasks, tags)
    controllers/ ExploreView, CollectionView, Viewer, Selection, QuickAlbum, WorkspaceSession, Navigation, Tasks
    platform/   menus, shortcuts, settings store, secret storage, file dialogs
  qml/
    Theme.qml (singleton)  components/  pages/  viewer/  sidebar/  dialogs/
  tests/
    unit/ (Qt Test)   qml/ (QtQuickTest)   contract/ (against a real Node server)
  docs/api.md
```

Layers:

1. **`net`**: one `ApiClient` over `QNetworkAccessManager` with a persistent `QNetworkCookieJar`. Typed methods per endpoint, one error type mirroring the server envelope, request cancellation, per-call timeouts, redacted logging.
2. **`core`**: deterministic logic ported from TypeScript (section 4). No GUI dependency, so it is testable with Qt Test and the existing spec vectors.
3. **`controllers` + `models`**: replace the `*.svelte.ts` runes modules. Controllers are `QObject`s with `Q_PROPERTY` and signals; list models expose data to QML.
4. **`qml`**: presentation only. No business rules in QML beyond layout.

Svelte-to-Qt state mapping: a `$state` module becomes a `QObject` singleton exposed through `qmlRegisterSingletonType`; `$derived` becomes a bound `Q_PROPERTY` with `NOTIFY`; effects become signal handlers.

---

## 4. Port map (source → Qt)

**Pure logic, port to `core/` with the existing `.spec.ts` cases as golden vectors:**

| Source | Lines | Notes |
|---|---|---|
| `workspace.ts` (+ `workspace.spec.ts`) | 514 | View list, history, restoration. Port first; everything depends on it. |
| `navigation.ts` | 212 | Back/close-return history. Replaces the browser history stack. |
| `justify.ts` | 105 | Justified-row layout; must not oscillate on async load/resize. |
| `zoom.ts` | 73 | Fit/native/2× targets and clamping rules. |
| `posted-date.ts`, `posted-window.ts` | 192, 165 | `date:` token parsing and range summaries. Time-zone handling must use the client's local zone. |
| `tag-meta.ts` | 100 | Tag grouping, ordering, display names. |
| `collection-sort.ts`, `playable.ts`, `playback.ts`, `outline.ts`, `progress.ts`, `tasks.ts`, `prefetch.ts`, `gallery-scroll.ts`, `library-refresh.ts` | small | Straight ports. |
| `selection.svelte.ts` (+spec) | 432 | Whole-query selection with exclusions, range anchor, per-view persistence. |
| `quick-album.svelte.ts`, `favorites.svelte.ts`, `album-members.svelte.ts`, `explore.svelte.ts`, `workspace-session.svelte.ts` | 124, 32, 53, 390, 569 | Become controllers. `workspace-session` keeps the claim/heartbeat/release/checkpoint lease protocol. |
| `shortcuts.ts` | 61 | Chord model `{key, mod, shift, alt}`; `mod` maps to Qt `Ctrl`, which Qt maps to **Cmd on macOS** automatically. |
| `viewer-morph.ts` | 211 | Thumbnail-to-viewer transition. Late phase, lowest priority. |

**UI, rewritten in QML:**

| Svelte | Lines | Qt counterpart | Notes |
|---|---|---|---|
| `+layout.svelte` | — | `Main.qml` shell, menus, sidebar splitter | Persisted sidebar width. |
| `Sidebar.svelte` | 1,944 | `sidebar/*` | Views list (drag reorder), temporary/pinned albums with dashed/solid borders, resizable album section, fixed bottom destinations, task bar, drag-onto-destination drops, Dock-style drag-out unpin. |
| `SearchField.svelte` | 1,013 | `SearchRow.qml` | Embedded rating/sort/media/date filters, autocomplete with the exact Tab/Enter/Up/Down rules, `rating:` and `date:` token staging, pending-state Search highlight, scroll-hide with floating opaque backing. |
| `Viewer.svelte` | 2,628 | `viewer/*` | Split into: `ViewerStage` (image/video, zoom/pan), `ViewerChrome` (edge buttons, icon bar, fade rules), `DetailsPanel`, `TagPanel`, `VideoBar`. Split deliberately; do not recreate a 2.6k-line file. |
| `ThumbnailItem.svelte`, `Thumbnail.svelte` | 147, 69 | `GalleryTile.qml` | Squircle clip, favorite outline, hover actions, media-type badge, retry-once-after-1s then retry icon. |
| `AlbumPicker.svelte`, `WorkspacePicker.svelte` | 291, 273 | `AlbumPicker.qml`, `WorkspacePicker.qml` | Checkboxes incl. indeterminate state, inline create, Use as target. |
| `CoverEditor.svelte` | 465 | `CoverEditor.qml` | Drag-to-reorder/swap fan, live preview, Save/Cancel. |
| `SearchProgress`, `TaskBar`, `Toaster`, `ContextMenu`, `Icon` | 110, 87, 176, 61, 43 | `components/*` | Icons from SVG assets, tinted at runtime. |
| `routes/*/+page.svelte` | — | `pages/*` | Explore, Albums grid, Album, Favorites, Saved searches, Settings (sticky section nav), Login, Setup. |
| `routes/layout.css` | — | `Theme.qml` singleton | Read-only reference for tokens; AGENTS.md says that file changes only for token tasks. |

Browser-only concepts that need a native replacement: `localStorage` (view prefs, shortcuts, thumbnail size, sidebar/panel widths, volume/mute, Next-after-add) → `QSettings`; browser history/tabs → internal navigation stack + native window/menu actions; `startViewTransition` → QML animations; `IntersectionObserver`/`ResizeObserver` → `Flickable` geometry and `onWidthChanged`; `<video>` → `QtMultimedia`.

---

## 5. Key technical designs

### 5.1 Authentication, cookies and secrets
- First run: server URL → `GET /health` → if no owner, **Setup** page (bootstrap token + password) → else **Login**.
- `ApiClient` owns the cookie jar; persist it to a file with `0600` permissions or to the OS secret store (Keychain on macOS, libsecret on Linux; QtKeychain is a candidate third-party dependency to evaluate).
- On any `401`, drop the session and route to Login while preserving workspace state.
- Log through one redacting logger. Unit-test that cookies, tokens and API keys never reach log output.

### 5.2 Media pipeline (images and thumbnails)
- A `QQuickAsyncImageProvider` fetches `/api/media/<ref>?recipe=...` through `ApiClient` (so cookies apply), with a memory LRU and an on-disk cache.
- Priority queue and cancellation per the spec: visible tiles first, then adjacent viewer posts, then gallery lookahead; cancel stale requests when rows scroll away.
- Failure policy: retry once after 1 s, then expose a per-tile retry state.
- Honor decoded-size limits so a full-size original cannot exhaust memory.

### 5.3 Video: authenticated streaming (highest-risk item)
`QtMultimedia` fetches `http` sources with its own networking, which will **not** carry the session cookie. Plan:
- **Primary:** implement a seekable `QIODevice` (`RangeDevice`) that serves reads through `ApiClient` using `Range` requests, and play it via `QMediaPlayer::setSourceDevice`.
- **Fallback:** a small loopback HTTP proxy inside the client that adds the cookie and forwards `Range`.
- Either way, verify `200`, `206`, `416`, `Content-Range` and seek behavior against `range.ts` semantics (spec section on ranges).
- Verify codec coverage (H.264, VP9, AV1 as present in the library) on both platforms with the bundled FFmpeg; document any gaps.
- Neighboring videos preload poster and metadata only.

### 5.4 Animated images
GIF, animated WebP and APNG support differs by Qt image-format plugin. Spike early; if a format is unreliable, fall back to decoding frames in C++ (`QImageReader`) behind one `AnimatedMedia` item. Thumbnails of animated media stay static, per spec.

### 5.5 Gallery: justified rows at scale
- `core/justify` computes rows from aspect ratios; expose **rows** (not tiles) as the model. A `ListView` of row delegates virtualizes naturally, with tiles positioned inside each row.
- Scroll anchoring is **item-based** (item id + offset), preserved across sidebar resize, thumbnail-size change, relayout and return from the viewer.
- Infinite scroll with multi-batch lookahead; batch-failure keeps results and shows bottom Retry; a new search clears to placeholders and scrolls to top.
- Performance budget (to be verified in the spike): smooth scrolling at 10,000 loaded items on a mid-range laptop with thumbnail decode off the GUI thread.

### 5.6 Squircle tiles and rounded surfaces
- Clip tiles with a superellipse mask via a small `ShaderEffect` (compiled with `qsb`) or `MultiEffect` mask. The red favorite outline uses the same shape and is inset, with no dimension change.
- Blurred viewer background: `MultiEffect` blur/brightness on a low-resolution derivative of the current image. Blurred control surfaces (`ShaderEffectSource` + blur) are the costly part; keep them small and measure.

### 5.7 Viewer interaction
- Zoom/pan state machine ported from `zoom.ts` plus the spec rules: fit baseline, 100% double-click target (2× when the initial fit is already ≥100%), per-axis clamping and centering, reset on image change.
- Input mapping: `PinchHandler` (macOS native zoom gesture), `WheelHandler` with Cmd/Ctrl for zoom and plain two-finger scroll for pan when zoomed, `DragHandler` with grab/grabbing cursors. Arrow/A/D always navigate, even when zoomed, unless a control consumes the key.
- Fullscreen via `Window.visibility`; first Escape leaves fullscreen only.
- **Escape layering:** a single `LayerStack` controller decides which layer (picker, popover, left sidebar, fullscreen, viewer, multi-select) closes first. Port this explicitly rather than scattering handlers.
- Cursor hiding after inactivity, control fade timers, edge-hover zones, details/tag panel remembered per view.

### 5.8 Keyboard shortcuts and menus (the original motivation)
- All actions go through one `ShortcutRegistry` backed by the defaults in `shortcuts.ts` (`select-all`, `deselect`, `remove`, `undo`, `dismiss`, `favorite`, `album`) plus viewer keys (F, I, B, J/L, Space, W, S, Shift+S, Shift+W).
- **Cmd/Ctrl+W** is a normal bound action in a native app (for example "close view" or "close window"); define it in the menu bar so it is discoverable. Decide its meaning against the spec's existing **Shift+W close view** binding.
- Use the native menu bar (Qt Labs Platform `MenuBar` or Quick Controls `MenuBar`) so macOS gets the global menu.
- Suppress single-key shortcuts while a text field has focus (`ShortcutOverride` normally lets `TextInput` claim printable keys; confirm for `TextField`/`TextArea` in every dialog and test it).
- Settings capture UI: click to capture, Escape cancels, conflicts are flagged and blocked, per-action reset and Clear. Persist in `QSettings`.

### 5.9 Drag and drop
In-app only: thumbnails (single or whole selection) onto sidebar albums/Favorites; album tiles onto the pinned section; reorder of views and pinned albums; cover-editor fan reorder/swap; the Dock-style "Remove" arm-and-drop to unpin. Implement with `DragHandler` + `DropArea` and a shared drag-state controller. Drag-to-select is explicitly out of scope per the spec.

### 5.10 Tasks, downloads, exports
- Poll `/api/library/jobs` every 2 s (back off when the window is hidden). Sidebar bar: indeterminate when the total is unknown, green flash on completion, red priority on failure, popover with per-task Cancel/Retry/Pause/Resume and Pause all/Resume all.
- Single original download streams to a user-chosen path (default Downloads) with progress; bulk download requests `POST /exports`, polls the job, then streams the ZIP to disk. Never buffer whole files in memory.

### 5.11 Workspace session
Port the lease protocol in `workspace-session.svelte.ts`: claim → heartbeat on the interval → checkpoint → release on quit. Handle a lapsed lease (another instance took over) without losing local state, matching commit `1c8e50d`'s behavior. Release in `aboutToQuit`; treat crash-recovery as the server's lease expiry.

### 5.12 Accessibility and platform polish
Add `Accessible.role`/`name` to every interactive item (the web client has `a11y.e2e.ts`; the Qt equivalent targets VoiceOver on macOS and AT-SPI on Linux). Honor reduced-motion (macOS: `NSWorkspace` setting; Linux: desktop setting where detectable; otherwise an in-app setting). Respect HiDPI and system dark/light only where the spec allows (the gallery is near-black by design).

---

## 6. Phases (single developer, calendar estimates)

| Phase | Weeks | Scope | Exit criteria |
|---|---|---|---|
| **0 Spikes and contract** | 2 | CMake + Qt version pin; `docs/api.md`; ApiClient + login; **video-with-cookie spike**; animated-image spike; 10k-tile scroll spike; squircle shader; macOS and Linux build in CI | Each spike has a written pass/fail and a chosen design. Go/no-go on 5.3 and 5.5. |
| **1 Shell** | 3 | Theme tokens, window/menu bar, sidebar skeleton, `core/workspace` + `navigation` ported with vectors, workspace-session lease, Setup/Login, `ShortcutRegistry` | Can sign in, create/switch/close views, restore on restart, shortcuts and Cmd/Ctrl+W work. |
| **2 Exploration gallery** | 4 | Search row (filters, autocomplete, token staging, pending state, scroll-hide), justified gallery, infinite scroll, tiles, favorite heart and border, album picker, target-album quick add | A search → scroll → favorite → add to album loop works against a real server. |
| **3 Viewer** | 5 | Stage, zoom/pan, prefetch, neighbor navigation, details/tag panels, chrome fade rules, fullscreen, video bar and shortcuts, retry/blur-preview | Viewer behavior matches section 17 for images and video. |
| **4 Collections** | 4 | Albums grid, album/Favorites pages, covers fan and editor, saved searches, multi-select incl. whole-query, removal/undo, drag and drop | Section 4, 8–11 and 26 behaviors pass. |
| **5 Tasks, settings, downloads** | 3 | Task bar and popover, imports, Gelbooru credential validate flow, settings page (all sections, shortcut editor), single and ZIP downloads | Section 13 and 14 behaviors pass. |
| **6 Polish and release** | 3 | Viewer morph, accessibility pass, performance tuning, packaging, signing and notarization, docs | Signed macOS `.app`/`.dmg`; Linux AppImage (and/or Flatpak); regression suite green. |
| **Total** | **≈24** | | About 5–6 months; plausible range 4–8 depending on spike outcomes. |

This is higher than my earlier rough "2–3 months" figure; that estimate predated reading the full UI decision record (722 lines of behavior rules, most of which land in the viewer, sidebar and search field).

---

## 7. Testing strategy

1. **Golden-vector unit tests (Qt Test):** port the existing specs (`workspace.spec`, `selection.spec`, `navigation.spec`, `zoom.spec`, `justify.spec`, `posted-date.spec`, `quick-album.spec`, `prefetch.spec`, `progress.spec`, `playable.spec`, `tag-meta.spec`, `viewer-morph.spec`) case-for-case. Behavior equality with the TypeScript originals is the acceptance bar for `core/`.
2. **Contract tests:** boot the real Node server on a temporary data dir (same approach as the e2e reset endpoint `e2eLibraryReset` and its `e2e-isolation` helper) and run `ApiClient` against it, including 401, 403, 429 and maintenance mode.
3. **QML UI tests (QtQuickTest):** translate the Playwright suites as behavior checklists: `foundation`, `library`, `viewer`, `selection`, `collections`, `workspace`, `dates`, `overlays`, `a11y`, `settings-nav`.
4. **Visual regression:** screenshot tests for tile geometry, squircle, favorite outline, fan covers; run on both OSes because font and rasterization differ.
5. **Manual matrix per release:** macOS (Apple Silicon, trackpad pinch/scroll), Linux (X11 and Wayland, GNOME and KDE), HiDPI, a slow/remote server, a server restart mid-session.
6. **Security checks:** log-redaction test; verify no `Origin` header is sent; cookie file permissions; no secrets in crash output.

---

## 8. Risks

| Risk | Likelihood | Impact | Mitigation |
|---|---|---|---|
| Video over cookie-authenticated HTTP | High | High | Phase 0 spike; `RangeDevice` primary, loopback proxy fallback (5.3). |
| Codec gaps in the bundled FFmpeg on Linux | Medium | Medium | Inventory the library's codecs; test per distro package; document supported set. |
| Animated WebP/APNG support | Medium | Medium | Spike; C++ frame-decoder fallback (5.4). |
| Gallery performance at 10k+ tiles | Medium | High | Row-based virtualization, off-thread decode, texture budget; decide at spike. |
| Blur and backdrop surfaces cost GPU time | Medium | Medium | Limit blur regions, lower-resolution sources, allow a "reduce effects" setting. |
| Gesture parity on macOS (pinch vs. scroll vs. Cmd+scroll) | Medium | Medium | Test on real trackpads early; `QNativeGestureEvent` handling. |
| Spec/behavior drift while porting 700+ lines of rules | High | Medium | Behavior checklist per section with test IDs; port e2e suites, not just code. |
| Server changes during the port break the contract | Medium | Medium | Contract tests in CI against the current server; pin the server commit used for a release. |
| Packaging/notarization lead time | Medium | Low | Start the signing pipeline in phase 1, not phase 6. |
| Licensing | Low | Medium | Use dynamic linking (LGPL), ship license notices, avoid GPL-only Qt modules. |

---

## 9. Definition of done

- Every section 1–27 behavior in `Panbooru-UI-Decisions.md` is either implemented and covered by a test, or listed in a "known deviations" file with a reason.
- Client runs against an unmodified Node server from this repo.
- Signed/notarized macOS build and a Linux package install and launch cleanly; first-run setup and login work end to end.
- Cmd/Ctrl+W and every customizable shortcut work from the native menu and keyboard, with conflict handling.
- CI builds and tests both platforms on every change.
- No secrets in logs; AGENTS.md invariants unaffected on the server side.

## 10. Out of scope

- Any change to server behavior or schema (if one proves necessary, for example a media access token to simplify video, it is a separate server task that must preserve the AGENTS.md invariants).
- Mobile clients, web client removal, new product features, new visual design.
- Bundling or auto-starting the Node server (optional follow-up, decision D3).

## 11. First week, concretely

1. Create `client-qt/` with a CMake skeleton, pinned Qt version, and CI for macOS and Linux.
2. Capture real API responses into `docs/api.md`; generate DTOs.
3. Implement `ApiClient`, cookie persistence and the Login page; prove an authenticated `GET /api/auth/session`.
4. Run the video, animated-image and 10k-tile spikes; record results.
5. Port `workspace.ts` and `justify.ts` with their spec vectors.
