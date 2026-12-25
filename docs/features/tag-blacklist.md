# Tag blacklist

A list of tags whose posts the owner doesn't want to see. Gelbooru searches leave them out
upstream (the tags are sent as `-tag`), and the owner's own albums and favorites blur them. There
is a global list, a list per workspace, and a per-workspace switch for the global list. It is a
preference, not a safety boundary: safe mode stays the hard guarantee, the blacklist is taste.

## What the owner asked for

> Yes. Global tag blacklist with a workspace override is something I need.

## Design

### Settings > Blacklist

There are two lists: a **global** one shared by all workspaces, and one **per workspace**. The
tags that apply in a workspace are the global list (if that workspace uses it) plus the
workspace's own list. Both are edited right in the section, so what applies is visible without
opening anything.

```
Blacklist
Gelbooru searches leave out posts with these tags. Space or a new line separates
tags; # starts a comment line.

Global                                                   Use in Main  [on]
All workspaces that use it.
┌────────────────────────────────────────────────────────────────────────┐
│ # body horror                                                          │
│ gore blood guts                                                        │
│ -comic monochrome                               Ignored: no exceptions │
└────────────────────────────────────────────────────────────────────────┘
Main
Only in Main.
┌────────────────────────────────────────────────────────────────────────┐
│ comic                                                                  │
└────────────────────────────────────────────────────────────────────────┘

In albums and favorites                                         [Blur ▾]
```

(The screenshots `img/tag-blacklist-settings*.png`, `img/tag-blacklist-editor*.png` show the
earlier design with an editor dialog, until they are retaken.)

- **Global** comes first, then the current workspace's list. Same order on phone.
- **Use in <workspace>** in the Global heading is a per-workspace switch, on by default and on
  for new workspaces. Off = this workspace ignores the global list; the global field is drawn
  faded but stays editable (the list still applies to other workspaces). To drop a single global
  tag in one workspace, turn the switch off and put the tags you want into the workspace's list.
- There are no tag counts and no Clear: the tags themselves are on screen, and select all and
  delete empties a list (Cmd+Z undoes it).
- **In albums and favorites**: Blur (default), Hide, Show. There is no setting for searches:
  Gelbooru searches always leave blacklisted posts out (see Explore).
- A safe workspace's lists cannot loosen safe mode, because safe mode filters first.

### The list fields

Both lists use the same field:

- **Plain text**, in a field styled like the search field (not list rows or pills: "text over
  pills"). Tags are colored by category as you type. Autocomplete is the search field's (same
  popover, same keys: Up/Down, Tab/Enter inserts the tag and a space).
- **Spaces and new lines both separate terms.** A term is a tag (`gore`) or a rating
  (`rating:explicit`, also `rating:e`), and each term hides every post that has it. Several tags
  on one line are not combined: `blood guro` hides every `blood` post and every `guro` post,
  unlike a line in Gelbooru's own blacklist, where it means "posts with both". Lines are only for
  grouping. Nothing else is supported, because nothing else can be sent to Gelbooru exactly (see
  Decisions).
  - A term with a leading `-` (`-comic`, an exception) gets a wavy red underline, and its line
    "Ignored: no exceptions" at the right end.
  - Wildcards (`*`) get the same treatment: "Ignored: no wildcards". A line with two different
    reasons shows both.
  - A line whose first non-space character is `#` is a comment. A `#` later in a line is part of
    a term.
  - Pasted text is inserted as it is: no splitting and no note.
  - Case-insensitive. Multi-word tags use underscores (`long_hair`), as in searches.
- **The field grows with its text**, with no inner scrolling: the Settings page is the only
  scroller, and it keeps the line being typed (and its suggestions) in view, above the on-screen
  keyboard on phone.
- **Tag check (not in the first version).** `SourceService::tags(names)` returns no alias
  data and Gelbooru's tag API has none, so the first version ships without the check: no term
  is marked as an alias or unknown. It needs an alias lookup first; the plan below stays as
  the target. After each edit, the backend looks up all tags at once with
  `SourceService::tags(names)` (one request for the whole list, cached per name), not through
  autocomplete.
  - **Aliases** get a faint underline and "alias of kneeling", with a one-click **Use kneeling**
    that replaces the term. An alias works in Gelbooru searches (Gelbooru resolves it), but saved
    posts carry canonical tags, so it would never blur anything in albums and favorites.
  - **Unknown tags** (neither a tag nor an alias on Gelbooru, and on no saved post) get a faint
    underline and "unknown tag": usually a typo. The term still saves.
  - While offline or before the lookup answers, nothing is marked.
- **Saved as you type** (debounced 600 ms) and at once when the field loses focus; "Saved"
  flashes in the page header like other settings.
- No per-tag hit counts: an unused term costs nothing, and the usual causes of a dead term (a
  typo or an alias) are caught by the tag check as it is typed.

### Explore: left out upstream

![Explore with the blacklist sent upstream](img/tag-blacklist-explore.png)

- Every Gelbooru search (Explore, saved searches, related posts and pools) sends each blacklisted
  tag as `-tag` with the query. Pages stay full (20 posts), and Gelbooru's total, the review
  progress ("165 left"), "Mark reviewed up to here", the frontier tick and paging are all exact,
  because the blacklisted posts are not in the results at all.
- **The tags are fixed when a search starts.** The view keeps the list it was searched with, for
  its next pages, back/forward and the workspace checkpoint. (Back/forward leave the switch below
  as it is in the tab.) Editing the blacklist applies from
  the next search; it never reshuffles the positions of a search that is partly reviewed.
- **The query wins.** A tag the query asks for (`gore`) or a rating the view's rating filter
  selects is not sent as `-tag` for that search, so searching for a blacklisted tag shows its
  posts instead of returning nothing. A tag the query already excludes is not sent twice. An
  exclusion or a rating that is only one alternative of an OR group (`{cat ~ -gore}`,
  `{rating:general ~ cat}`) doesn't hold for every post found, so the blacklist stays on for it.
- **A post asked for by its id is not left out** (`id:123` as a term of its own, as "Open post"
  searches). If the blacklist matches it, its tile and the viewer show it blurred, with Show. The
  tags are compared as typed: in a Multi-Booru view, a booru's own name for a tag is not known here.
- **Blacklist filter**: when the search was sent with blacklisted tags, the filter list has a
  Blacklist row with a switch, and, if pinned, the search bar has an `eye` item (no text). Their
  tooltip lists the tags that were left out, and the ones skipped because the query asks for them.
  Switching it off runs the same search again **without the blacklist**, in the same view (results
  and progress start over); the eye is then struck through, and switching it on runs the search
  with the blacklist again. The switch belongs to the tab: once off, it stays off for the tab's
  later searches, whatever their query or filters, and after a restart, until it is switched on
  again. A new tab starts with the blacklist on. There is no Blacklist filter when the list is empty.
- **"1,200/1,512 posts"**: the post count in the search bar gives the
  posts the search shows over the posts it would show without the blacklist. When the first page
  of a search that sent blacklist terms arrives, the app asks Gelbooru once more for the same
  search without the blacklist (one post, total only) and subtracts the page's total. The
  tooltip's first line says "312 posts left out of this search". The count stays "1,200 posts"
  while the second count is pending, after it failed (no retry), or when nothing was left out.
  Later pages don't count again; a new search does. The number is kept in memory with the view,
  not in the checkpoint.
- There is no reveal otherwise: hidden posts are never fetched, so they can't be shown in place. "Search
  without the blacklist" replaces reveal.

### Albums and Favorites: blur

![Favorites with blurred posts](img/tag-blacklist-gallery-blurred.png)

Decision: the owner's own saved posts are **blurred, not hidden**, by default. They were saved
on purpose; hiding them would make album counts, covers, and selection ranges disagree with
what's on screen, and a tag added later would make posts "vanish" from an album. Blurred tiles
keep their size and position and show a small glass eye. On hover the eye widens to a "Show"
pill; clicking the pill shows that post in place for as long as the page stays open. A plain
click anywhere else on the tile opens the viewer as on any tile, blurred with its card (see
Viewer). The search field shows no count of blurred posts: the blurred tiles already show it.
Selection, drag, album and favorite actions work on blurred tiles as usual. Covers: a blurred
post used as a cover is drawn blurred on album cards, the sidebar thumbnail and in the cover editor,
which also blurs blacklisted posts among the images to choose from. So is a cover image whose post left
the library, while the blacklist has any entry: its tags are gone, so nothing says it does not match.
A saved search's cover keeps the tags of its posts, so its stored pictures are blurred by them.
The thumbnails of failed original downloads in the task popover are blurred like covers.

Collections use the current lists (they are matched locally on every load, and have no upstream
positions to keep stable).

### Viewer

![Viewer on a blacklisted post](img/tag-blacklist-viewer.png)

A blacklisted post opened in the viewer (a blurred album tile, or a post opened by id) shows the
image and its backdrop blurred, with one glass card: eye, **Blacklisted**, the matching tag in
its tag color, **Show** and **Next**. Show reveals it until the viewer leaves this post.
Leaving it unshown, by a step or its removal, never draws it sharp either.
Keyboard navigation works; video does not autoplay while blurred, and Space does not play it. The
details and tag panel stay readable, so the owner can see why it matched.

**Stepping skips blurred posts.** Next and previous (arrow keys, the viewer's buttons, the
card's Next) skip posts that are blurred, so moving through an album never lands on one. The
viewer stops on a blurred post only when it was opened explicitly: a plain click on that tile,
or a post opened by id. A post already shown with Show on the page is no longer
blurred, so it is not skipped. When the open post is removed or unfavorited, the viewer moves on past
blurred posts too, and closes when only those are left. With Hide the posts are not in the list at all; with Show they
appear as usual.

## Behavior and rules

- **Gelbooru searches** add `-tag` / `-rating:x` terms for the view's fixed list, after the
  safe-mode rewrite. In a safe workspace, rating lines are not sent (safe mode already limits
  the search to General).
- **No local filtering of search results.** Posts Gelbooru returns are shown as returned. A
  local check would have to repeat the "query wins" exceptions, and every post it dropped would
  make Gelbooru's total and the progress wrong again. Aliases are resolved by Gelbooru (see Risks
  and open questions), so there is nothing left for it to catch.
- **Library searches** (albums, favorites) match locally: a post matches when its snapshot has
  one of the tags, or its rating is one of the listed ratings. In Hide mode matches are removed
  before offset/limit (like `safeOnly`), so pages and `total` stay right; Blur keeps them and
  marks them. Album and favorites counts (`countItems`) do not apply the blacklist, so in Hide
  mode those counts include hidden posts.
- **Collection imports from Gelbooru** (a search or a saved search) send the same `-tag` terms,
  fixed when the import starts, so blacklisted posts are not imported. A whole search taken from a
  view whose blacklist is switched off is taken as the view shows it, with those posts; downloads of
  a search do the same. Imports between the
  owner's own albums and favorites copy everything; the copies are blurred like any other.
  Gelbooru favorites imports fetch posts by id and import everything (they are the owner's
  favorites on Gelbooru).
- **Safe mode is applied first** and is unaffected.
- Export and download actions are not filtered; they act on what the owner selected.

## Architecture fit

- **core/** `blacklist.{h,cpp}` (QtCore, unit-tested): `parseList(text) -> {list: {tags, ratings},
  terms}` (every term with its line and position, errors included), `effectiveList(global, useGlobal, workspace)`, `upstreamTerms(list, query,
  ratings, safe) -> QStringList` (the `-term`s to send, minus the ones the query asks for), and
  `matches(list, tags, rating)` (a hash lookup per tag).
- **Storage**: lists are library data shared by workspaces, so they live in SQLite, not `Prefs`:
  the next migration (the schema is at v5 today) adds `blacklist_lists (scope text primary key,
  text text not null)` where scope is `global` or a workspace id and `text` is the editor's text
  as typed (comments and blank lines included), plus `workspaces.blacklist_global integer not
  null default 1`. Deleting a workspace deletes its list.
- **core/navigation**: `AppliedView` gains `blacklist` (the effective list when the search was
  applied, plus `false` for a view searched without it), saved with the view in the checkpoint.
- **backend**: a `Blacklist` object owned by `Backend` next to the safe-mode flag, holding the
  claimed workspace's effective list (swapped atomically on claim and on edit).
  - `SourceService::search` takes the view's list and appends `upstreamTerms(...)` to the tags
    after the safe-mode rewrite. `annotate` is unchanged.
  - `CollectionImportService::upstreamTags` does the same with the list stored on the import
    when it was queued.
  - `library/search.cpp`: `SearchSpec.blacklist` with mode; one more check in the loop next to
    `safeOnly`.
  - Media is not gated: blurred thumbnails load normally and are blurred in QML.
- **App/QML**: `SettingsPage.qml` (Blacklist section: the switch, both lists edited in place,
  the collections mode), `BlacklistField.qml` (a list field with tag coloring, ignored-term
  marks and the search autocomplete, used for both lists), `SearchRow.qml` (the Blacklist filter with its tooltip
  and action), `GalleryTile.qml` blur layer (the thumbnail decoded small and scaled up, cached),
  `ViewerStage.qml` blurred state. `exploresearch` copies the current list into the
  `AppliedView` when a new search is applied.
- GUI never blocks: lists parse on save in the backend; matching on a page is microseconds.

## Decisions

- **Sent upstream, not filtered locally.** The first design matched posts locally after loading,
  to allow a reveal and combination rules. That breaks the review progress: Gelbooru's total and
  every position include the hidden posts, so "N left" counts posts that will never be shown, a
  search whose last posts are hidden never finishes, and pages shrink so the gallery has to fetch
  extra pages. Sending `-tag` keeps all of it exact. Safe mode already rewrites queries.
- **One tag per term.** (Earlier "one tag per line"; a line may now hold several terms, each on
  its own.) Hiding posts that have *both* `a` and `b` would need "`-a` OR `-b`", and
  an exception (`blood -comic`) would need "`-blood` OR `comic`". Gelbooru's OR groups don't
  work, so neither can be sent; matching them locally would bring back the broken counts for
  those lines. Combinations and negations were therefore dropped.
  Lists saved by the earlier editor read the same, with one exception: a line like `blood guro`
  that it kept as "Ignored: one tag per line" (after Undo on a split paste) now hides every
  `blood` post and every `guro` post. Such lines are visible in Settings and can be edited there.
- **Hidden count from Gelbooru's totals, not from local filtering.** Checked on 12 saved searches
  (2026-12-13) by fetching every post without the blacklist and matching locally: total without
  minus total with the blacklist was exact on all of them, and Gelbooru's totals equalled the
  posts actually fetched. Counting locally only sees loaded pages (10 of 151 after one page), and
  scaling page 1 up was far off (283 for 151), because blacklisted posts cluster. Searches of tens
  of thousands of posts were not checked.
- **Tags fixed per search.** Applying edits to open searches would shift every position under a
  partly reviewed search.
- **The query wins.** Searching for a blacklisted tag (or selecting a blacklisted rating in the
  rating filter) shows its posts: sending `gore -gore` would only ever return nothing, and asking
  for a tag by name is a clear sign the owner wants to see it in that search.
- **Safe workspaces send no rating lines.** Safe mode already limits the search to General, so
  `-rating:explicit` would only lengthen the query. Tag lines are still sent.

## Alternatives considered

- **One term per line, enforced by the editor** (Space started a new line, pastes were split
  with a note and Undo). Shipped first; replaced because it made the lists long once both were
  edited in place, and the split note only warned about a Gelbooru paste instead of changing
  anything. Several tags on a line now simply mean several terms.
- **Editor dialogs behind "Edit…" buttons with tag counts.** What applied in a workspace was not
  visible without opening a dialog.

- **Local filtering with reveal and an "N hidden" count.** See Decisions: breaks totals,
  progress and paging.
- **Combination and exception rules matched locally, single tags sent.** Exact only while the
  owner uses single tags, and every combination line needs an explanation of why its posts
  still count. Can be added later on top of one-tag lists without breaking them.
- **Per-rule mode** (this tag hides, that one blurs). A column of selectors on every line, and the
  text field stops being plain text.
- **List rows with pills.** Against the text-over-pills principle and slower to edit than text.
- **Per-rule checkboxes in a workspace override dialog** (turn single global rules off in one
  workspace). Lines have no ids in a plain-text list, so they were tracked by their text: fixing
  a typo in a global line silently turned it back on everywhere, a long global list became a long
  checkbox list, and what applied in a workspace had to be worked out from three places. The
  switch plus the workspace's own list covers the same cases.
- **Per-tag hit counts** ("12 this week") next to each line, to spot dead lines. Needed a
  rolling table, a definition of a hit, and hiding in safe workspaces, for a question that rarely
  matters.
- **A "3 blurred" count in the search field.** Redundant: the blurred tiles are on screen.
- **Dim instead of blur.** Dimming still shows the image; it fails the purpose.
- **Hide in collections by default.** Breaks counts and covers and surprises the owner (above).

## Risks and open questions

Live checks on 2026-12-05, made against Gelbooru's HTML post list without an account or key
(the `dapi` API answers 401 without a key). They assume the API uses the same search, which is
likely but unconfirmed:

1. **Tag limit: none found.** `highres` followed by 5 to 160 real `-tag` terms (about 1,400
   characters) always returned results, and the count fell as terms were added. With
   `-highres` appended as the last term, every length returned nothing, so the last term was
   still applied at 100. Terms for tags that don't exist are dropped silently. No cap is
   planned. If the keyed API turns out to have one, the editor shows "N of M tags" and the
   search sends the first M, and the Blacklist tooltip lists the others as not applied.
2. **Aliases resolve: `-alias` excludes the canonical tag.** `kneeling -on_knees` and
   `yakitate!!_japan -yakitate_japan` both return nothing, and searching for the alias alone
   returns the canonical tag's posts. So an alias line works in searches, but not in albums
   (saved posts carry canonical tags); the editor offers the canonical name. "Query wins"
   compares the query with the list only by name, so `on_knees` in the list and `kneeling` in
   the query still send `-on_knees` and return nothing. Replacing alias lines in the editor
   makes this rare enough not to resolve aliases for it.
3. **The account's own blacklist does not apply to the API** (checked by the owner with the
   key). The site's blacklist (Account, Options) only affects the website, so Panbooru's list
   is the only one applied to its searches and nothing doubles up.

## Phases and effort

1. Core parser, `upstreamTerms`, matcher with tests; schema; backend `Blacklist`; `-tag` terms in
   Explore searches and imports with the list fixed per view (≈2-3 days).
2. Settings section (switch, edit buttons, Clear with undo), editor dialog with coloring, line
   errors, autocomplete and the alias and unknown-tag check; the Blacklist filter in the search row
   (≈2-3 days).
3. Blur mode in collections, viewer blurred state, cover blurring (≈2-3 days).
