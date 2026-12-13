# Tag blacklist: implementation prompts

> **Historical.** These prompts built the first version. Since then the editor dialog
> (`BlacklistEditorDialog`), paste splitting (`splitPaste`), tag counts and Clear were replaced by
> lists edited in place in Settings, with tags separated by any whitespace (`BlacklistField`,
> `docs/superpowers/specs/2026-12-13-blacklist-settings-inline-design.md`). See
> [tag-blacklist.md](tag-blacklist.md) for the current design.

Prompts for coding agents that implement [tag-blacklist.md](tag-blacklist.md). The work is split
so that most of it runs in parallel:

```
Step 1  Foundation (one agent)            ~1 day
          │
          ├── Track A  Gelbooru searches + "Blacklist on"   ~2 days ┐
Step 2    ├── Track B  Settings + editor                    ~2 days ├ in parallel, own worktrees
          └── Track C  Blur in collections + viewer         ~2 days ┘
          │
Step 3  Integration (one agent)           ~½ day
```

Done one after another the phases take about 6 to 9 days; split like this, about 3.5 to 4.

**Why this split.** Every track needs the same few things: the parser, the stored lists, the
per-workspace switch, and the shapes that cross between them (the fields on a library item, the
preference key, the `AppliedView` field). The foundation builds those first and freezes them.
After that the tracks touch different files. The only shared files are the CMake source lists
and `qmldir`-style registrations, which merge trivially. `SearchRow.qml` is used by Explore and by
collections, so it belongs to Track A alone; Track C sets a property on it instead of editing it.

**How to run it.** Run the foundation on a branch (`blacklist/foundation`) and merge it into
`native`. Start the three tracks at once, each in its own worktree branched from that commit
(`blacklist/upstream`, `blacklist/settings`, `blacklist/blur`). When all three are done, run the
integration prompt in one more worktree. Paste the shared rules below at the top of every prompt.

---

## Shared rules (paste at the top of every prompt)

> You are implementing part of the tag blacklist in Panbooru (Qt 6, C++20, QML). Read
> `AGENTS.md` and `docs/features/tag-blacklist.md` in full before writing code. The design doc
> is the spec: if the code and the doc disagree, or the doc leaves a choice open that changes
> behavior the owner would notice, stop and ask instead of deciding. Mockups are in
> `docs/features/mockups/tag-blacklist/`, rendered in `docs/features/img/tag-blacklist-*.png`.
>
> Rules that matter here:
> - SQL only on `DbThread`. The GUI thread never runs SQL or blocks on I/O.
> - No process-wide singletons in `src/app`; controllers take their `Backend` explicitly.
> - All network access through `SafeFetcher`. Never log tags lists together with credentials;
>   never log API keys or user ids.
> - `src/core` is QtCore only. Ported functions (anything with a vector in `tests/vectors`) keep
>   their exact behavior: add new fields with defaults so existing vectors still pass, and put new
>   behavior in new functions. Never edit `tests/vectors/*.json` by hand.
> - Never use the middle dot "·" in UI text. Separate secondary text by layout.
> - Short labels, sentence case, only `Theme` tokens and the tag category colors.
> - `cmake --preset dev && cmake --build --preset dev && ctest --preset dev` must pass with
>   `-Werror`. Format C++ with `/Library/Developer/CommandLineTools/usr/bin/clang-format`, only on
>   lines you wrote.
> - Commit only when your part is complete and tested, and only the files you changed.
>   Do not touch files owned by another track (listed in your prompt).

---

## Step 1: Foundation

> Build the shared base of the tag blacklist. Other agents start from your commit, so the
> interfaces below must be complete, tested and documented in their headers; the UI is not part
> of this step.
>
> 1. **`src/core/blacklist.{h,cpp}`** (new, not ported, QtCore only) with tests in
>    `tests/tst_blacklist.cpp`:
>    - `parseList(text)` returns the tags, the ratings and per-line results: comment, blank,
>      tag, rating, and errors for a leading `-` ("Ignored: no exceptions"), wildcards
>      ("Ignored: no wildcards") and several terms on one line ("Ignored: one tag per line").
>      Lowercases; `rating:e`/`rating:explicit` and the other Gelbooru ratings normalize to one
>      form.
>    - `splitPaste(text)` returns the text with one term per line and how many lines had to be
>      split (for "Split 3 lines into 7 tags"). Comment lines are kept whole.
>    - `effectiveList(global, useGlobal, workspace)`: union, no duplicates.
>    - `upstreamTerms(list, queryTags, selectedRatings, safe)`: the `-term`s to send. Skips tags
>      the query asks for and ratings the filter selects (the query wins), skips tags the query
>      already excludes, and sends no rating terms when `safe`. Also returns the skipped tags
>      (for the "Blacklist on" tooltip).
>    - `matchingTag(list, postTags, rating)`: the first matching tag or rating, empty when none.
> 2. **Storage**: migration v6 in `src/store/migrations.cpp`: `blacklist_lists(scope text primary
>    key, text text not null)` (scope `global` or a workspace id) and `workspaces.blacklist_global
>    integer not null default 1`. Deleting a workspace deletes its list. Test in `tst_store`.
> 3. **Backend**: a `Blacklist` service owned by `Backend`, next to the safe-mode flag. It loads
>    and saves the list text per scope and the per-workspace switch (on `DbThread`), holds the
>    claimed workspace's effective list (swapped atomically on claim and on every save), and
>    emits a change signal. Reads from any thread are safe. Test it like
>    `tst_workspaceservice`.
> 4. **Contracts the tracks build on** (document each in its header):
>    - `core::AppliedView` gains `blacklist` (the effective tags and ratings fixed when the view
>      was applied) and `blacklistOff` (bool, a view searched without it). Defaults keep
>      `navigation.json` and `workspace.json` vectors passing. The workspace checkpoint
>      reads and writes both fields; old checkpoints load with an empty list.
>    - Library item JSON (the rows albums and favorites get) gains `blacklisted` (bool) and
>      `blacklistTag` (string). Add the fields with `false`/empty for now; Track C fills them.
>    - The preference key for "In albums and favorites": `blacklist/collectionsMode` with
>      values `blur` (default), `hide`, `show`, read through `Prefs`.
>    - `SearchRow.qml` gets two properties with no visible effect yet: `blacklistState`
>      (`""`, `"on"`, `"off"`) plus `blacklistTooltip`, and `blurredCount` (int). Track A
>      implements the first pair, Track C sets the second.
>
> Do not build any UI, do not change `SourceService` or imports, and do not change library
> searches beyond the new empty fields. When done, list the exact signatures you created in the
> commit message so the track agents can rely on them.

---

## Step 2, Track A: Gelbooru searches and "Blacklist on"

> Start from the foundation commit; read its headers first. Implement the "Explore: left out
> upstream" section and the Gelbooru and import parts of "Behavior and rules" in
> `docs/features/tag-blacklist.md`.
>
> - `SourceService::search` appends `core::upstreamTerms(...)` from the view's fixed list to the
>   tags, after the safe-mode rewrite. This covers Explore, saved searches, related posts and
>   pools. `annotate` stays as it is: no local filtering of results.
> - `exploresearch` (core and app) copies the current effective list into the `AppliedView`
>   when a new search is applied; next pages, back/forward and the checkpoint keep it. Editing
>   the blacklist affects only the next search.
> - "Search without the blacklist" opens a new view with `blacklistOff`; from that view the
>   same control searches with the blacklist again.
> - `SearchRow.qml`: the quiet `eye` + "Blacklist on" / "Blacklist off" control before the
>   filter buttons, with the tooltip (tags left out; tags not left out because the query asks
>   for them; "Click to search without the blacklist"), hidden when the list is empty. Match
>   `img/tag-blacklist-explore.png`. (The "3 blurred" count was dropped; remove
>   `blurredCount` from `SearchRow.qml`.)
> - Collection imports from Gelbooru (`CollectionImportService::upstreamTags`): send the same
>   terms, fixed when the import is queued and stored with the import so a resumed import uses
>   the same list. Gelbooru favorites imports and copies between the owner's own albums are not
>   filtered.
> - Tests: the terms sent for a query with blacklisted, asked-for and already-excluded tags, in a
>   safe and a normal workspace; the list survives a checkpoint round trip; an import resumes
>   with its stored list; a "Blacklist off" view sends no terms.
>
> You own: `src/backend/source/*`, `src/backend/jobs/collectionimport*`, `src/core/exploresearch*`,
> `src/app/exploresearch*`, `src/app/qml/explore/SearchRow.qml`, `src/app/qml/pages/ExplorePage.qml`.
> Do not touch Settings, the editor, gallery tiles, the viewer or library searches.

---

## Step 2, Track B: Settings and the editor

> Start from the foundation commit; read its headers first. Implement "Settings > Blacklist" and
> "Editor" in `docs/features/tag-blacklist.md`. Match `img/tag-blacklist-settings.png`,
> `-settings-cleared.png`, `-editor.png` and `-editor-pasted.png`.
>
> - A `BlacklistController` (constructed with its `Backend`, no singleton) exposing: the
>   workspace's switch, both list texts, their tag counts, save (debounced 600 ms), clear with
>   undo, and the per-line results from `core::parseList`.
> - Settings section in `SettingsPage.qml`: the switch ("Use global blacklist", hint "In Main.
>   Turn off to use only Main's own list."), "Edit global blacklist…" and "Edit blacklist for
>   <workspace>…" with faint right-aligned counts, Clear (disabled when empty; toast "Cleared
>   blacklist for Main" with Undo), and the "In albums and favorites" combo writing
>   `blacklist/collectionsMode`. Add "Blacklist" to the section nav and settings search.
> - `BlacklistEditorDialog.qml`, one dialog for both lists: plain text, tags colored by
>   category, the search field's autocomplete. Space starts a new line (except on `#` lines);
>   accepting a suggestion starts a new line; paste goes through `core::splitPaste` with the
>   "Split N lines into M tags" note and Undo; Cmd+Z works. Ignored lines get the wavy red
>   underline and their message at the right end of the line.
> - Tag check: dropped from this version (no alias data available); leave it out. Was: one `SourceService::tags(names)` lookup for all lines (cached per name) on open and
>   after edits. Aliases show "alias of kneeling" with "Use kneeling" that replaces the line;
>   unknown tags show "unknown tag". Nothing is marked while offline.
> - Tests: controller save/clear/undo and counts; the switch per workspace; paste splitting and
>   Space handling where they can be tested outside QML.
>
> You own: `src/app/blacklistcontroller.*` (new), `src/app/settingscontroller.*`,
> `src/app/qml/pages/SettingsPage.qml`, `src/app/qml/components/BlacklistEditorDialog.qml`
> (new). Do not touch `SearchRow.qml`, searches, gallery tiles or the viewer.

---

## Step 2, Track C: Blur in collections and the viewer

> Start from the foundation commit; read its headers first. Implement "Albums and Favorites:
> blur", "Viewer" and the library part of "Behavior and rules" in
> `docs/features/tag-blacklist.md`. Match `img/tag-blacklist-gallery-blurred.png` and
> `-viewer.png`.
>
> - `src/backend/library/search.cpp`: `SearchSpec.blacklist` (list plus mode from
>   `blacklist/collectionsMode`). Blur fills `blacklisted`/`blacklistTag` on each row; Hide
>   removes matches before offset/limit, next to `safeOnly`, so pages and `total` stay right;
>   Show does nothing. `countItems` does not apply it. Collections use the current lists and
>   reload when the blacklist changes.
> - `GalleryTile.qml`: the blur layer (thumbnail decoded small and scaled up, cached), the glass
>   eye, and on hover the "Show" pill that reveals the post in place until the page is left. A
>   plain click on the tile opens the viewer as usual. Selection, drag, album and favorite
>   actions work on blurred tiles. Do not edit `SearchRow.qml` (the "3 blurred" count was
>   dropped).
> - Covers: a blurred post used as a cover is drawn blurred on album cards and the sidebar
>   thumbnail.
> - Viewer (`ViewerStage.qml` and the viewer logic): a post opened explicitly (plain click on its
>   tile, or by id) shows blurred with the glass card (eye, "Blacklisted", the matching tag in its
>   tag color, Show, Next); video does not autoplay while blurred. Next/previous (arrow keys,
>   buttons, the card's Next) skip blurred posts; a post revealed with Show on the page is not
>   skipped. Put the skipping in a new core function next to `viewerStep` and test it; do not
>   change `viewerStep`.
> - Tests: Hide keeps pages full and `total` right; Blur marks rows with the matching tag; Show
>   changes nothing; viewer stepping skips blurred ids but stops on revealed ones.
>
> You own: `src/backend/library/*`, `src/core/viewernav*`, `src/app/viewer*`,
> `src/app/qml/explore/GalleryTile.qml`, `src/app/qml/explore/Gallery.qml`,
> `src/app/qml/viewer/*`, `src/app/qml/collections/*`, `src/app/qml/pages/AlbumPage.qml`,
> `src/app/qml/pages/FavoritesPage.qml`, sidebar album thumbnails. Do not touch `SearchRow.qml`,
> Settings, the editor or `SourceService`.

---

## Step 3: Integration

> Merge `blacklist/upstream`, `blacklist/settings` and `blacklist/blur` (use full refs,
> `refs/heads/...`) into one branch from `native`. Resolve the CMake and registration
> conflicts. Then:
>
> - Build and run `ctest --preset dev` and `ctest --preset asan`.
> - Run `tools/dev/reload` and walk through the design doc in the running app: edit both lists,
>   switch the global list off in one workspace, search for and around blacklisted tags, use
>   "Blacklist on/off", check progress and totals stay exact, import from a search, check Blur,
>   Hide and Show in an album, step through an album in the viewer, open a blurred post
>   directly, check a blurred cover.
> - Fix what is broken, in the file's owning area. Report anything where the app and
>   `docs/features/tag-blacklist.md` disagree instead of changing the doc yourself.
> - Commit the merge and the fixes separately.
