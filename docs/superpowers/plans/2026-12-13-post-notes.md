# Gelbooru Notes Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Show Gelbooru notes (translations) as boxes over the image in the viewer, with the text
on hover, and keep the notes of saved posts in the library.

**Architecture:** A pure XML parser turns Gelbooru's notes answer into a note list. A new
`NotesService` answers "notes for this post" from a `post_notes` table (saved items), an
in-memory cache (remote posts) or upstream, and captures notes when a post is saved. QML asks
through `ViewerSupport.notes()` and draws a `NotesLayer` over the stage's image rect.

**Tech Stack:** Qt 6 / C++20 (QtCore `QXmlStreamReader`), SQLite migrations, QML, Qt Test.

**Spec:** `docs/superpowers/specs/2026-12-13-post-notes-design.md`

## Global Constraints

- The database is touched only from `DbThread` (`backend().db().run(...)`).
- All network goes through `GelbooruClient` / `SafeFetcher`; never log the API key or user id.
- QML never sees upstream URLs; notes JSON holds only `{id, x, y, width, height, body}`.
- Migrations are append-only: add v8, never edit v1–v7. Notes never touch `PostMetadata`, the
  snapshot or the metadata hash.
- Stored notes are written once (first successful answer) and never overwritten.
- Only successful upstream answers are stored; an empty array means "asked, none".
- dev preset builds with `-Werror`; `.clang-format` for C++.
- No middle dot "·" in any UI text.

## Review Focus

- A note box partly outside the image (x+width > post width) or with zero/negative size: drawn
  clamped, or skipped when size <= 0 (Task 1 test `skipsInactiveAndEmpty`).
- Stepping to the next post while the previous post's notes request is in flight: the late reply
  must not draw the old notes on the new post (Task 5, guarded by post id).
- Note body with markup outside the whitelist (`<script>`, `<a href>`, `<img>`) or a stray `<`:
  shown as plain text, never as a link or image (Task 4 test `stripsUnknownTags`).
- Saving a post while offline: the save succeeds, nothing is stored, the first online view fetches
  (Task 3 test `captureFailureStoresNothing`).
- Two quick opens of the same uncached post: one upstream request, both callers answered (Task 3
  test `concurrentRequestsShareOneFetch`).

---

### Task 1: Notes XML parser, `hasNotes`, XML requests

**Files:**
- Create: `src/backend/source/gelboorunotes.h`, `src/backend/source/gelboorunotes.cpp`
- Create: `tests/fixtures/gelbooru/notes.xml`, `tests/fixtures/gelbooru/notes-empty.xml`
- Modify: `src/backend/source/gelboorunormalize.cpp` (`normalizePosts`)
- Modify: `src/backend/source/gelbooruclient.h/.cpp`
- Test: `tests/tst_notes.cpp` (new)

**Interfaces:**
- Produces (namespace `panbooru::backend::gelbooru`):
  - `struct Note { QString id; double x = 0, y = 0, width = 0, height = 0; QString body; };`
  - `std::optional<QList<Note>> parseNotesXml(const QByteArray &xml);` nullopt when the root is
    not `<notes>` or the XML is malformed.
  - `QJsonArray notesToJson(const QList<Note> &notes);` objects `{id, x, y, width, height, body}`.
- Produces: normalized post JSON gains `hasNotes` (bool, `has_notes == "true"` or `true`;
  absent when the field is missing).
- Produces: `UpstreamResult::raw` (`QByteArray`) and
  `void GelbooruClient::requestXml(const Params &params, QObject *context, std::function<void(UpstreamResult)> done);`
  Same credentials, fetcher and failure mapping as `request`; success when the trimmed body
  starts with `<`, with `raw` set; `Invalid` otherwise. Factor the shared part of `request` into
  a private helper rather than copying it.

- [ ] **Step 1: Fixtures.** `notes.xml`: the real shape, three notes: one with body
  `&lt;i&gt;Naoto-kun!&lt;/i&gt;` (x 1202 y 370 w 107 h 407), one plain body with `&amp;`, one with
  `is_active="false"`, plus a fourth with `width="0"`. `notes-empty.xml`: `<notes type="array"/>`.
- [ ] **Step 2: Failing tests** in `tst_notes.cpp`:
  - `parsesNotes`: 1 active+sized note decoded: `body == "<i>Naoto-kun!</i>"`, x 1202, y 370,
    width 107, height 407, id "930128"; the `&amp;` body decodes to `&`.
  - `skipsInactiveAndEmpty`: the inactive note and the zero-width note are left out (2 notes).
  - `emptyAndMalformed`: `notes-empty.xml` → empty list (has_value); `"<html>"` and `"{}"` →
    nullopt.
  - `postHasNotes`: `normalizePosts` on a post object with `has_notes: "true"` gives
    `hasNotes == true`, `"false"` gives false, missing gives no key.
  - `requestXmlWire`: with `FakeHttpServer` answering `notes.xml` (content-type text/xml),
    `requestXml({{"s","note"},{"q","index"},{"post_id","15465356"}})` succeeds, `raw` parses to
    2 notes, the request carries `user_id`/`api_key`; an answer of `{"a":1}` → `Reason::Invalid`;
    401 → `Reason::Auth`. (Copy the `attach`/`saveCreds` helpers from `tst_source.cpp`.)
- [ ] **Step 3: Run** `cmake --build --preset dev && ctest --preset dev -R notes` → FAIL (missing).
- [ ] **Step 4: Implement** the parser with `QXmlStreamReader` (attributes are already
  entity-decoded by the reader), the `hasNotes` field, and `requestXml`.
- [ ] **Step 5: Run** `ctest --preset dev -R "notes|source"` → PASS.
- [ ] **Step 6: Commit** `Gelbooru: parse notes XML, keep has_notes on posts`.

### Task 2: `post_notes` table and store functions

**Files:**
- Modify: `src/store/migrations.cpp` (add `kV8`, `{8, ...}`)
- Create: `src/backend/library/notesstore.h`, `src/backend/library/notesstore.cpp`
- Modify: `src/backend/library/removal.cpp` (purge, next to `delete from post_snapshots`)
- Test: `tests/tst_notes.cpp`

**Interfaces:**
- Migration v8:
  `CREATE TABLE post_notes (item_id text primary key references saved_items(id), notes text not null, fetched_at integer not null);`
- Produces (namespace `panbooru::backend::library`, DB thread only):
  - `std::optional<QJsonArray> storedNotes(QSqlDatabase &db, const QString &itemId);`
  - `bool storeNotes(QSqlDatabase &db, const QString &itemId, const QJsonArray &notes, qint64 now);`
    `insert or ignore` (first answer wins); false only on SQL error.
  - `QString remoteIdOfItem(QSqlDatabase &db, const QString &itemId);` empty when unknown.

- [ ] **Step 1: Failing tests:** `storeRoundTrip` (store 1 note, read back equal; unknown item →
  nullopt; store `[]` → `QJsonArray{}` present), `storeKeepsFirst` (second `storeNotes` with a
  different array leaves the first), `purgeDeletesNotes` (favorite a post via
  `svc::addFavorite`, store notes, `svc::removeFavorite` then let the removal expire/purge the
  way `tst_libraryitems.cpp` does it → `storedNotes` nullopt and no FK error).
- [ ] **Step 2: Run** `ctest --preset dev -R notes` → FAIL.
- [ ] **Step 3: Implement** migration, store functions and the purge line.
- [ ] **Step 4: Run** full `ctest --preset dev` → PASS (`tst_store` checks `latestVersion()`).
- [ ] **Step 5: Commit** `Library: post_notes table for saved posts' notes`.

### Task 3: `NotesService`

**Files:**
- Create: `src/backend/notes/notesservice.h`, `src/backend/notes/notesservice.cpp` (add to
  `src/backend/CMakeLists.txt` if it does not glob)
- Modify: `src/backend/services.cpp` (`addService<NotesService>()` after `SourceService`)
- Modify: `src/backend/source/sourceservice.h/.cpp`: make `failureFor` public static; in
  `annotate`, call `notes->rememberHasNotes(id, hasNotes)` for posts whose JSON has `hasNotes`.
- Modify: `tests/svccall.h` (`inline Result notes(Backend &b, const QJsonValue &post)`)
- Test: `tests/tst_notes.cpp`

**Interfaces:**
- Consumes: Task 1 parser and `requestXml`; Task 2 store functions; `LibraryDelta`.
- Produces:
  - `void NotesService::notes(const QJsonObject &post, Reply reply);` → `{notes: [...]}`.
    The post is the QML post map: item id from `mediaRef` when it parses as `MediaRef` item
    (`i:<id>`); remote id from `remoteId`, else `id` when there is no item; `hasNotes` when
    present as bool.
  - `void NotesService::rememberHasNotes(const QString &remoteId, bool hasNotes);` thread-safe
    (mutex), bounded like `RatingRegistry` (forget oldest past 50'000).
- Rules, in order:
  1. Saved item with a stored row → that row; no request.
  2. `hasNotes` false (from the post, else from memory) → `[]`, no request; for a saved item also
     store `[]`.
  3. Remote post (no item) with a session-cache entry → it.
  4. Otherwise fetch `s=note&q=index&post_id=<remoteId>`. Success: saved item → store, remote →
     cache; reply with the notes. Failure → `SourceService::failureFor(upstream)`, nothing stored.
  - Concurrent requests for the same remote id share one fetch (pending callbacks list).
- Capture: connect `Backend::delta`; on `FavoriteAdded` and `AlbumItemAdded`, look up the remote
  id (`remoteIdOfItem`) and whether a row exists; if no row and memory says `true`, fetch and
  store; if memory says `false`, store `[]`; unknown → nothing (first view fetches). Errors are
  only logged (`qCDebug(lcApi)`), never surfaced.

- [ ] **Step 1: Failing tests** (FakeHttpServer counting requests by `s` param):
  - `remoteWithoutNotesSkipsRequest`: post `{id:"1", hasNotes:false}` → `[]`, 0 note requests.
  - `remoteFetchesOnceThenCaches`: `{id:"15465356", hasNotes:true}` twice → 2 notes, 1 request.
  - `concurrentRequestsShareOneFetch`: two `notes()` calls before the event loop runs → both
    answered with 2 notes, 1 request.
  - `savedItemStoresAndWorksOffline`: favorite a post (fixture post), call `notes` with
    `{mediaRef:"i:<itemId>", remoteId, hasNotes:true}`, then switch the server to 500 and call
    again → same notes, still 1 note request.
  - `savedUnknownFetchesOnce`: saved post map without `hasNotes` → 1 request, then 0 more.
  - `fetchFailureStoresNothing`: server 503 for the saved item → error result; then server OK →
    notes returned and stored.
  - `captureOnFavorite`: run `svc::search` with a fixture whose post has `has_notes: "true"`,
    favorite it, wait for the capture → `storedNotes(item)` has 2 notes; a `has_notes: "false"`
    post favorited → stored `[]` and no note request.
  - `captureFailureStoresNothing`: notes endpoint 503 during capture → save still ok, no row.
- [ ] **Step 2: Run** `ctest --preset dev -R notes` → FAIL.
- [ ] **Step 3: Implement** `NotesService` per the rules.
- [ ] **Step 4: Run** full `ctest --preset dev` → PASS.
- [ ] **Step 5: Commit** `Notes: service that fetches, caches and keeps Gelbooru notes`.

### Task 4: Note text and bubble placement (C++ logic)

**Files:**
- Modify: `src/app/viewerlogic.h/.cpp`
- Test: `tests/tst_notetext.cpp` (new)

**Interfaces:**
- Produces:
  - `Q_INVOKABLE QString noteText(const QString &body) const;` Qt StyledText. Keeps `b i u s`
    (open and close) and `br` (any form → `<br>`); `tn`…`/tn` → `<br><small><i>`…`</i></small>`;
    drops every other tag but keeps its text; escapes `&`, `<`, `>` in text; newlines → `<br>`;
    trims leading/trailing `<br>`.
  - `Q_INVOKABLE QVariantMap noteBubble(const QVariantMap &box, double bubbleWidth, double bubbleHeight, double areaWidth, double areaHeight) const;`
    → `{x, y}`: right of the box with an 8 px gap, top-aligned; flipped to the left when it does
    not fit; then clamped into the area with an 8 px margin.

- [ ] **Step 1: Failing tests:** `keepsInlineStyle` (`"<i>because</i> you"` unchanged),
  `stripsUnknownTags` (`"<a href=\"x\">hi</a><img src=y><script>z</script>"` →
  `"hi" + "z"` text only, no `<a`/`<img`), `escapesText` (`"a < b & c"` → `"a &lt; b &amp; c"`),
  `translatorNote` (`"Hi<tn>a pun</tn>"` → `"Hi<br><small><i>a pun</i></small>"`),
  `bubbleRight`, `bubbleFlipsLeft`, `bubbleClamped` (box near the bottom-right corner).
- [ ] **Step 2: Run** `ctest --preset dev -R notetext` → FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** → PASS.
- [ ] **Step 5: Commit** `Viewer: note text sanitizer and bubble placement`.

### Task 5: Viewer overlay, toggle, shortcut

**Files:**
- Modify: `src/app/viewersupport.h/.cpp`: `Q_INVOKABLE void notes(const QVariantMap &post, const QJSValue &callback);`
  → `callback(notesArray)` on success, `callback([])` on failure (never throws).
- Create: `src/app/qml/viewer/NotesLayer.qml`
- Create: `src/app/icons/notes.svg` (Lucide `message-square-text`, same stroke style as
  `panel.svg`)
- Modify: `src/app/qml/viewer/ViewerStage.qml` (host the layer above the artwork, below input
  overlays), `src/app/qml/viewer/ViewerChrome.qml` (BarButton), `src/app/qml/Viewer.qml`
  (state, key), `src/app/shortcutscontroller.cpp` (`{"notes", "Notes", "Show or hide translation notes on the open image"}`, default `c("n")`)
- Test: `tests/tst_shortcuts.cpp` (default binding for `notes` is `n`)

**Interfaces:**
- Consumes: `ViewerSupport.notes`, `ViewerLogic.noteText`, `ViewerLogic.noteBubble`,
  stage `zoom.imageLeft/imageTop/displayWidth/displayHeight`, `post.width/height`.
- Behavior:
  - `Viewer.qml`: `property var notes: []`; on `current` change: clear, and unless video or
    blurred, call `ViewerSupport.notes(current, …)`; apply the reply only if `current.id` still
    matches the id it was asked for.
  - `notesShown` = `Prefs.get("viewer/notes", true)`; toggled by the chrome button and the
    `notes` shortcut (only when `notes.length > 0`); written back with `Prefs.set`.
  - `NotesLayer`: one box per note at `imageLeft + x * displayWidth / post.width` (same for y,
    sizes scaled), clamped to the image box; 1 px white border at 70% opacity over 8% white fill;
    visible when `notesShown && stage.ready && !stage.mediaHidden && !blurred` and not during the
    morph. Hover (or tap) a box shows a bubble (`Theme.viewerGlass`, white text,
    `textFormat: Text.StyledText`, max width 320, wraps) placed by `noteBubble` inside the
    stage. A tap elsewhere hides a tapped bubble. Boxes don't steal drag/zoom: `HoverHandler` +
    `TapHandler` only.
  - Chrome: `BarButton { iconName: "notes"; label: qsTr("Notes"); active: notesShown; visible: hasNotes }`
    placed before the panel button.

- [ ] **Step 1: Failing test** in `tst_shortcuts.cpp`: the defaults include `notes` bound to `n`.
- [ ] **Step 2: Implement** the C++ bridge, shortcut, icon and QML.
- [ ] **Step 3: Build and test:** `cmake --build --preset dev && ctest --preset dev` → all PASS.
- [ ] **Step 4: Reload:** `tools/dev/reload` → exits 0, no QML errors in
  `build/dev/dev-reload/app.log`.
- [ ] **Step 5: Commit** `Viewer: show Gelbooru notes over the image`.
- [ ] **Step 6: Hand the owner the manual check:** open a post tagged `translated` with notes
  (for example 15465356): boxes sit on the speech bubbles at fit and while zoomed/panned; hover
  shows the text; `N` and the button hide/show and the choice survives a restart; favorite it,
  go offline, reopen from Favorites: notes still show.
