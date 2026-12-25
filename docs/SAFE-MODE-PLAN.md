# Safe mode — plan

Status: implemented (backend, UI and tests); see §10 for what differs from the first draft.

## 1. Goal

A workspace can be a **safe workspace**. In a safe workspace, nothing that is not rated **General**
reaches the UI: Explore results, the viewer, Favorites, albums, saved searches, covers, previews,
tag suggestions, and the media handed to QML. Albums are hidden in a safe workspace unless they are
marked **Show in safe mode**.

Safe mode only hides. It never deletes, moves or rewrites library content.

## 2. Rules

1. **Safe means `rating == "general"`.** Anything else is unsafe: `sensitive`, `questionable`,
   `explicit`, and an empty rating (see §2.1).
2. **Safe mode belongs to the workspace and is fixed at creation.** You choose it when you create a
   workspace and can't change it afterwards: no toggle, no menu item, no shortcut, no route. To browse
   without safe mode, open or create a different workspace. Choosing is free: no confirmation, PIN or
   OS authentication.
3. **On by default.** A setting, "Create new workspaces in safe mode", pre-selects the option in the
   create dialog. It is only a default; the user still picks per workspace.
4. **Albums are unsafe by default.** An album shows in a safe workspace only when it is marked
   **Show in safe mode** (`show_in_safe_mode`, default `0`). Unmarked albums don't exist in the UI
   of a safe workspace at all, whatever they contain.
5. **The backend enforces it; QML only reflects it.** Services filter before data leaves the
   backend, so a QML bug can't receive an unsafe post, item id, mediaRef, tag list or cover.
6. **Nothing hints at hidden content.** Counts, covers, membership chips, suggestions and empty
   states only count what is visible.
7. **The view's own rating filter is intersected, not replaced.** A view filtered to
   `[Questionable, Explicit]` shows nothing in a safe workspace. Saved filters are never rewritten.
8. **Mutations act on visible content only.** Select-all, whole-query exports, bulk album changes
   and cover editing all resolve their targets through the same filter.

### 2.1 Can a rating be empty?

Not in normal use. Every post in the library comes from Gelbooru, and Gelbooru always sends a
rating. Three code paths could still store an empty one:

- `gelboorunormalize.cpp` stores `str(p.value("rating"))`. If an upstream response ever left the
  field out or sent `null`, the post would be normalized with `rating: ""`.
- Save requests (`itemservice.cpp`, `parseSaveRequest`) treat `rating` as optional, and QML only
  sends it when the post has one (`QuickAlbum.qml` `if (post.rating) out.rating = post.rating`). A
  QML path that builds a post without copying `rating` would save an item with no rating.
- Archive imports (`archiveimport.cpp`) require the `rating` key to be a string but accept an empty
  string.

None of these happens today. Because `isSafeRating` only accepts `"general"`, an empty rating is
simply unsafe, and no extra code or "unknown" state is needed. Phase 2 adds a test that each path
stores the rating it was given.

## 3. State

- **Core** `src/core/safemode.{h,cpp}` (QtCore only): `bool isSafeRating(QStringView)` (exactly
  `general`, case-insensitive) and `QString stripRatingTerms(const QString &query)` (§5).
- **Workspace schema**, new migration *N+1* (append-only):

  ```sql
  ALTER TABLE workspaces ADD COLUMN safe_mode integer not null default 0;
  ALTER TABLE albums ADD COLUMN show_in_safe_mode integer not null default 0;
  ```

  `POST /api/workspaces` takes `{name, safeMode}`. `PATCH /api/workspaces/:id` rejects `safeMode`
  with `400`; only `name` can change. Workspace JSON (list rows, create and claim replies) gains a
  read-only `safeMode`.
- **Backend** `src/backend/safemode.{h,cpp}`: `class SafeMode` owned by `Backend`, holding the
  *active workspace's* flag in a `std::atomic_bool` (`backend.safeMode()`), readable from
  `DbThread` and worker threads. Claim and create set it from the workspace before their reply
  reaches QML; release sets it to **true**. The app sets it to true right after the backend opens,
  so a request that gets in before the first claim fails closed. (`Backend` itself defaults to
  false, which is what the tests use.)
- **Rating registry** (`src/backend/ratingregistry.{h,cpp}`, `backend.ratings()`): remote media refs
  are opaque URLs, so the source service remembers the rating of every post and `r:` ref it hands
  out (bounded, thread-safe; unknown = unsafe). Claiming a workspace also seeds it from the posts
  stored in the checkpoint, closed views included, so restored thumbnails still load after a
  restart.
- **Switching workspaces** already tears down and rebuilds the views. With safe mode the switch also:
  updates `SafeMode`, cancels in-flight source searches and prefetches, clears the QML pixmap cache
  for media URLs (or bumps a generation in `Api.image`), then emits `changed("albums" | "items" |
  "favorites" | "saved")` so every controller reloads under the new flag.
- **App side**: `WorkspaceController` exposes `Q_PROPERTY(bool safeMode READ ... NOTIFY
  workspaceChanged)` (read-only). The "Create new workspaces in safe mode" default lives in `Prefs`
  (`panbooru-safe-mode-default`, bool, default `true`): it is an interface preference, not
  library data.

Workspace checkpoints are per workspace, so a safe workspace's checkpoint only ever holds safe
posts. There is no mid-session flip to clean up.

## 4. Library (favorites and albums)

### Search and counts (`library/search.{h,cpp}`)

- `SearchSpec` gains `bool safeOnly`. `searchItems` drops unsafe rows **before** sort, offset and
  limit, so `total` and pages stay correct.
- `countItems` and `suggestTags` take the same flag, so tags that only occur on hidden posts aren't
  suggested.
- Every display caller sets `safeOnly = backend.safeMode()`: the Favorites page, album pages,
  saved-search content and collection-view search.
- Collection imports set it too, whether they add or remove posts (Explore's select all, then the
  heart or an album): queued in a safe workspace, they search for General posts only, and drop every
  reply and saved item that is not General. The import row keeps the flag
  (`collection_imports.safe`), so one resumed under another workspace still takes only what was
  visible.
- The import of the account's Gelbooru favorites is the exception: it is not a search, and it adds
  them all. Its results show according to these rules.
- Imports queued before schema 18 that were still adding keep adding everything, as they started.

### Albums (`library/album.cpp`, `albumservice.cpp`)

In a safe workspace:

| Surface | Behaviour |
|---|---|
| `listAlbumCollection`, sidebar pinned/temporary lists | Only albums with `show_in_safe_mode = 1` |
| `readAlbum`, `PAGEDATA /albums/:id` | Unmarked album → `404 NOT_FOUND`, like a deleted album |
| `itemCount` | Safe members only |
| Fallback cover (`firstItems`) | First four **safe** members |
| Stored cover slots | A slot that points at an unsafe item shows as `null`. If no stored slot survives, fall back to safe first items. A slot whose post left the library counts as unsafe: its kept preview is never served in a safe workspace |
| `albumLookup`, `albumMemberships`, album picker, QuickAlbum choices | Unmarked albums left out; unsafe items have no memberships |
| Quick add album | An unmarked album armed elsewhere (Favorites and albums share theirs across workspaces) counts as none: it is not named, and it stays armed for the other workspaces |
| Pin order | Worked out over the visible albums. Hidden albums keep their stored `pin_order` |
| Create album | Created with `show_in_safe_mode = 1`: an album made in a safe workspace is meant to be seen there, also one made by importing a download folder (a hidden album of the same name is left alone). Created anywhere else it gets `0` |
| Delete album | Only visible albums can be deleted. Deleting releases hidden members too, so in a safe workspace the confirm dialog says so in one generic sentence (no count of hidden posts) |
| Marking | Not possible in a safe workspace (that would be a way to reveal albums) |

A marked album with no safe items stays visible and just looks empty. An unmarked album is hidden
whether it is empty or not (rule 4).

Marking happens in a workspace without safe mode, through `POST
/api/library/albums/:id/show-in-safe-mode {showInSafeMode: bool}` (403 `SAFE_MODE` in a safe
workspace); album JSON gains `showInSafeMode`. UI: a "Show in safe mode" toggle in the
album context menu (album card and sidebar) and the album page menu, plus a small badge on marked
album cards.

Automatic cover recalculation (`coverworker`) still runs over all members and stores the
unfiltered cover. Filtering happens when the cover is presented, so opening a safe workspace never
changes stored covers.

### Favorites (`itemservice.cpp`)

- `PAGEDATA /favorites`, favorite suggestions and `favorites/lookup` use `safeOnly`.
- Removals and undo previews only target and show visible items.

### Media gate (`media/`, `MediaImageProvider`)

- `i:<itemId>`: in a safe workspace the media service checks the item's rating (cached per item id,
  cleared on `changed("items")`) and refuses unsafe items. This is the backstop for anything missed
  above. An item purged from the library, still named by a post in Explore, is judged like an `r:`
  ref: by the rating its post was handed out with.
- `r:` refs: see §5.

### Exports and bulk actions (`jobs/exportservice.cpp`, `selection`)

- A whole-query export resolves its descriptor with `safeOnly` when the job is created and stores
  the resolved ids. An explicit-id export, or a bulk album change, drops unsafe ids in a safe
  workspace.
- Backup and restore cover the whole library and are never filtered.

## 5. Explore (`source/sourceservice.cpp`)

- **Query rewrite.** In a safe workspace, `stripRatingTerms` removes every term that mentions
  `rating:`, including `-rating:`, `~rating:` and terms inside `{ … ~ … }` OR groups. The rating
  selection becomes `["general"] ∩ requested`. If that is empty, the service returns an empty result
  without calling Gelbooru. Otherwise `compileRatingTags` adds `rating:general`, so Gelbooru does
  the filtering and pages stay full.
- **Post-filter.** After normalizing, drop any post that isn't safe. This catches query syntax we
  didn't think of; a page can come back short, which the gallery already handles (the reply's
  `fetched` is the page's size before the drops). A post whose file is saved, from any booru, under
  a stricter rating than General is dropped too, also when it is General on Gelbooru by now.
- **Single post** (`GET /api/source/gelbooru/posts/:id`, used for deep links and workspace
  restore): an unsafe post returns `404`.
- **Remote media refs.** `SourceService` records the rating of every `r:` ref it hands out, in a
  bounded LRU. In a safe workspace the media service only serves refs recorded as safe and refuses
  unknown ones.
- **Autocomplete** leaves out mostly explicit tags. Gelbooru has no per-tag rating, so a tag's
  General count (the post count of `<tag> rating:general`) stands in for one: a tag with no
  General posts, or with fewer than 10% of its total, isn't suggested, and a suggestion shows its
  General count. A tag whose check failed or took longer than 1.5 s, and a name Gelbooru would read
  as query syntax (`-_-`, `~`, `*`), is left out. So is an alias: Gelbooru searches it as its
  target (`yuri_sex` finds `yuri`'s posts), which the check sees when the post it got lacks the tag.
  Checks are stored in `tag_safety` and reused until the tag's total changes by more than 20% or the
  check is 90 days old. A background walk checks Gelbooru's 20,000 most-used tags at about one
  request a second from startup on, whatever the workspace's safe mode is, so most suggestions need
  no extra request. It waits while Gelbooru is switched off or has no complete credentials. While it
  can run, it shows in the background tasks as "Checking tags for safe mode" with its progress, and
  has no controls ([design](superpowers/specs/2026-12-13-safe-mode-tag-suggestions-design.md)). Tag
  lookup for a post's tag list isn't filtered: those posts are General already.
- **Saved searches**: opening one, its previews (`loadPreview`) and `matchSaved` all go through the
  same rewrite. Saving a saved-search cover records `saved_searches.cover_unsafe` unless every slot
  is a remote post the registry knows to be General or a General library item. In a safe
  workspace such a cover is shown empty, and saving one is refused.
  The cover the app stores by itself (the first results' pictures, when the search is saved or first
  shown) is neither stored in a safe workspace nor shown there: the page samples the search instead.

## 6. QML

- **Workspace create dialog** (`WorkspacePicker.qml`): the name prompt gains a "Safe mode" switch,
  pre-set from `Prefs` "Create new workspaces in safe mode". Rename keeps only the name.
- **Workspace picker rows** show a shield for safe workspaces. A safe workspace shows a shield next
  to its name in the sidebar. These are indicators, not buttons.
- **Settings page**: one switch, "Create new workspaces in safe mode", with one line of
  explanation ("Safe workspaces show only General-rated posts and albums marked *Show in safe
  mode*. A workspace's mode is chosen when it is created and can't be changed.").
- **Rating popovers** (`SearchRow.qml`, `CollectionView.qml`): in a safe workspace only General is
  enabled and checked; the others are disabled with the tooltip "Safe workspace". Typed `rating:x`
  tokens are absorbed but do nothing.
- **Album menus**: in a safe workspace the "Show in safe mode" toggle and badge don't appear.
- **Cover editor**: only offers visible items. On save, the backend keeps stored slots the editor
  didn't touch, so hidden slots aren't wiped.
- **Empty states**: neutral copy. The only safe-mode message is when the view's own rating filter
  leaves out General: "This filter has no General ratings, and this is a safe workspace."

## 7. Phases

1. **Foundation**: the core predicate and `stripRatingTerms` with tests; migration *N+1*; the
   workspace `safeMode` field (set at create, rejected on PATCH); `SafeMode` in `Backend`, set on
   claim and failing closed before it; the create-dialog switch and the `Prefs` default.
2. **Library enforcement**: `SearchSpec.safeOnly`, counts, suggestions, album visibility through
   `show_in_safe_mode`, covers, lookups, favorites, the `i:` media gate, exports and bulk actions,
   the `showInSafeMode` PATCH, and the rating-is-stored tests from §2.1.
3. **Source enforcement**: query rewrite, post-filter, single post, the `r:` ref registry and media
   gate, saved-search previews and covers.
4. **UI**: picker and sidebar shields, the Settings switch, locked rating popovers, the album menu
   toggle and badge, the cover-editor merge, workspace-switch cache clearing, empty-state copy.
5. **Hardening**: a sweep test that claims a safe workspace on a fixture library, calls every GET
   and PAGEDATA route, and checks that no unsafe item id, remote id, mediaRef or unmarked album id
   appears in any reply.

Phases 2 and 3 are independent and can run in parallel after phase 1.

## 8. Testing

- Core: `isSafeRating` (`general`, `General`, `""`, `sensitive`, `questionable`, `explicit`) and
  `stripRatingTerms` (plain, negated, `~`, OR groups, mixed case, whitespace).
- Workspaces: create with and without `safeMode`; PATCH with `safeMode` returns 400; claiming sets
  `backend.safeMode()`; requests before a claim fail closed.
- Library, on a fixture with mixed ratings and marked and unmarked albums: page totals and offsets,
  album counts, unmarked albums missing from the list, sidebar, lookup and picker, 404 on an
  unmarked album page, a marked empty album still listed, covers with unsafe stored slots, tag
  suggestions, export descriptors.
- Source, with a canned Gelbooru response containing every rating: the rewritten tag string, the
  post-filter, single-post 404, ref-registry refusal.
- Media: `i:` and `r:` refused in a safe workspace and served in a normal one.
- The route sweep from phase 5.
- No vector changes: this is native behaviour, not ported TypeScript. Existing vectors run in a
  normal workspace and must still pass.

## 10. Differences from the first draft

- The album flag is set with `POST …/show-in-safe-mode`, matching the other album routes
  (`/name`, `/pin`), instead of a `PATCH`.
- Fail-closed before the first claim is done by the app at boot, not by the `Backend` default.
- The delete-album dialog doesn't show a count of hidden members (that would hint at hidden
  content); it carries one generic sentence instead.
- The legacy importer accepts a legacy database without the columns added since the legacy schema
  (migration 1); copied rows take the defaults.
