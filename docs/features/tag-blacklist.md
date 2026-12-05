# Tag blacklist

A global list of tag rules that hides matching posts in searches and blurs them in the owner's
own collections, plus a list of extra rules per workspace and a per-workspace switch for the
global list. It is a preference, not a safety boundary: safe
mode stays the hard guarantee, the blacklist is taste.

## What the owner asked for

> Yes. Global tag blacklist with a workspace override is something I need.

## Design

### Settings > Blacklist

There are two lists: a **global** one shared by all workspaces, and one **per workspace**. The
rules that apply in a workspace are the global list (if that workspace uses it) plus the
workspace's own list.

```
Blacklist
  Use global blacklist                          [on]
  [ Edit global blacklist…     12 rules ]
  [ Edit blacklist for Main…    2 rules ]  [ Clear ]
  In searches               Hide | Blur
  In albums and favorites   Blur | Hide | Show
```

- **Use global blacklist** is a per-workspace switch, on by default and on for new workspaces.
  Off = this workspace ignores the global list. To drop a single global rule in one workspace,
  turn the switch off and put the rules you want into the workspace's list.
- **Edit global blacklist…** opens the rule editor on the global list. It stays enabled while
  the switch is off (the list still applies to other workspaces); only the switch decides whether
  it applies here. The dialog title says "Global blacklist" with "Applies to all workspaces".
- **Edit blacklist for <workspace>…** opens the same editor on the current workspace's list.
- Both buttons show the number of rules in their list as faint right-aligned text ("12 rules"),
  so what applies is visible without opening anything.
- **Clear** empties the workspace's list at once, without a confirmation dialog, and shows a toast
  "Cleared blacklist for Main" with an Undo action button. Disabled when the list is empty. There is no Clear for the
  global list (it can be emptied in the editor).
- **In searches**: Hide (default) or Blur. **In albums and favorites**: Blur (default), Hide, Show.
  One setting per surface, not per rule: per-rule modes were considered and dropped (see below).
- A safe workspace's lists cannot loosen safe mode, because safe mode filters first.

### Rule editor

A dialog with one field, shared by the global and the workspace list:

- **Plain text, one rule per line**, in a field styled like the search field (not list rows or
  pills: "text over pills"). Tags are colored by category as you type, `-` and `rating:` muted.
  Autocomplete is the search field's (same popover, same keys: Up/Down, Tab/Enter inserts).
- **Rule syntax** (Gelbooru's own blacklist syntax, so it can be pasted from there):
  - `tag_a tag_b` matches posts with both.
  - `-tag` inside a rule is an exception: `blood -comic` matches posts with blood that are not
    comics. Kept on purpose: it expresses "hide X, except when Y" (`gore -chibi`), and lists
    pasted from Gelbooru keep working.
  - `rating:general|sensitive|questionable|explicit` (or `g s q e`) is allowed as a term.
  - No OR, wildcards, or grouping. A rule made only of negations is invalid (it would hide
    almost everything) and is underlined with a red one-line explanation below the field.
  - Blank lines and lines starting with `#` are ignored (comments).
- **Unknown tags** (not known to autocomplete and on no saved post) get a faint underline and an
  "unknown tag" note: typos and alias names would otherwise never match. The line still saves.
- **Saved as you type** (debounced 600 ms), "Saved" flashes in the header like other settings.
  Done closes the dialog.
- No per-rule hit counts: the "N hidden" / "N blurred" label in the search field already shows
  the blacklist at work where it matters, an unused rule costs nothing, and the usual cause of a
  dead rule (a typo or alias) is caught by the unknown-tag underline as it is typed.

### Explore: hide, with a quiet count

![Explore with 6 hidden posts](img/tag-blacklist-gallery-hidden.png)

- Hidden posts leave **no gap**: the justified rows are built from visible posts only.
- The search field shows the `eye` icon and **6 hidden** in faint text before the filter buttons.
  It counts hidden posts among the results loaded so far and updates as pages load. Nothing
  shows when the count is 0.
- Clicking it **reveals for this view**: hidden posts return in place, blurred (as below), and
  the label reads "6 shown" in normal text. Clicking again hides them. The reveal is per view,
  not saved in the workspace checkpoint, and resets on a new search.
- Viewer navigation skips hidden posts unless revealed.

### Albums and Favorites: blur

![Favorites with blurred posts](img/tag-blacklist-gallery-blurred.png)

Decision: the owner's own saved posts are **blurred, not hidden**, by default. They were saved
on purpose; hiding them would make album counts, covers, and selection ranges disagree with
what's on screen, and a rule added later would make posts "vanish" from an album. Blurred tiles
keep their size and position, show a small glass eye, widen to "Show" on hover, and a click
shows that post for as long as the page stays open. The search field shows "3 blurred".
Selection, drag, album and favorite actions work on blurred tiles as usual. Covers: a blurred
post used as a cover is drawn blurred on album cards and the sidebar thumbnail.

### Viewer

![Viewer on a blacklisted post](img/tag-blacklist-viewer.png)

A blacklisted post opened in the viewer (blur mode, a revealed search, or a deep link) shows the
image and its backdrop blurred, with one glass card: eye, **Blacklisted**, the matching rule in
tag colors, **Show** and **Next**. Show reveals it until the viewer leaves this post. Keyboard
navigation works; video does not autoplay while blurred. The details and tag panel stay
readable, so the owner can see why it matched.

## Behavior and rules

- **Matching** uses the post's tag list and rating: the current snapshot for saved posts, the
  normalized upstream post for Explore. Case-insensitive, exact tag names (underscores).
- **Local filtering, not query rewriting.** Gelbooru search is not modified with `-tag` terms:
  - Reveal needs the hidden posts to have been fetched.
  - Combinations (`a b`) and rating terms can't be expressed as simple negations, and Gelbooru
    has no grouping; per-rule `-{a b}` doesn't exist.
  - Long queries hit Gelbooru's tag-count and URL limits (limit unverified) and change random
    ordering and totals.
  - The cost: pages shrink (Gelbooru returns 20 per page). The gallery already loads several
    batches ahead; with hiding on, the lookahead counts *visible* posts, fetching up to 5 extra
    pages per scroll step before showing "Many posts here are hidden by your blacklist" in place
    of the end-of-results line. Totals from Gelbooru are shown as "about N" because hidden posts
    are in them.
- **Library searches** in Hide mode filter before offset/limit (like `safeOnly`), so pages and
  `total` stay right; Blur mode keeps posts and marks them.
- **Safe mode is applied first** and is unaffected. In a safe workspace "N hidden" only counts
  posts that passed safe mode (it never hints at unsafe content).
- **Saved searches and collection imports** ignore the blacklist: an import adds what the query
  matches; the added posts then show blurred in the album. (Open question below.)
- Export and download actions are not filtered; they act on what the owner selected.

## Architecture fit

- **core/** `blacklist.{h,cpp}` (QtCore, unit-tested): `parseRules(text) -> {rules, errors}`,
  `Rule::matches(tags, rating)`, `effectiveRules(global, useGlobal, workspace)`. Pre-indexed by the rule's
  rarest positive tag so matching a 20-post page against 100 rules is a hash lookup per tag.
- **Storage**: rules are library data shared by workspaces, so they live in SQLite, not `Prefs`:
  the next migration (the schema is at v5 today) adds `blacklist_lists (scope text primary key,
  text text not null)` where scope is `global` or a workspace id and `text` is the editor's text
  as typed (comments and blank lines included), plus `workspaces.blacklist_global integer not
  null default 1`. Rules are parsed from the text; there are no per-rule rows or ids. Deleting a
  workspace deletes its list.
- **backend**: a `Blacklist` object owned by `Backend` next to `SafeMode`, holding the active
  workspace's compiled rules (swapped atomically on claim and on edit, like the safe-mode flag).
  - `SourceService::annotate`: right after the safe-mode backstop, set `blacklist: "hide" |
    "blur"` and `blacklistRule` on each post; hidden posts stay in the reply so the view can
    reveal them. (Unlike safe mode, the blacklist is not a security boundary, so the view filters.)
  - `library/search.cpp`: `SearchSpec.blacklist` with mode. `searchItems` already loads the
    rows and filters in C++ before paging (next to the `safeOnly` check), so Hide is one more
    check in that loop and Blur marks the row. `countItems` (album and favorites counts) is SQL
    and does not apply the blacklist: in Hide mode album counts include hidden posts.
  - Media is not gated: blurred thumbnails load normally and are blurred in QML.
- **App/QML**: `SettingsPage.qml` (Blacklist section: switch, the two edit buttons with rule
  counts, Clear with an undo toast), new `BlacklistEditorDialog.qml` (rule editor with tag
  coloring, unknown-tag underline and the search autocomplete, used for both lists), `JustifiedRowsModel` skips hidden posts unless revealed, `GalleryTile.qml`
  blur layer (one `MultiEffect` blur on the decoded thumbnail, cached), `SearchRow.qml` hidden
  count, `ViewerStage.qml` blurred state, `explore/Gallery.qml` lookahead counting visible posts.
- GUI never blocks: rules compile on save in the backend; matching on a page is microseconds.

## Alternatives considered

- **Append `-tag` to Gelbooru queries.** Full pages, but no reveal, no combos, query-length
  limits; see above. Could be added later for single-tag Hide rules only, as an optimization.
- **Per-rule mode** (this rule hides, that one blurs). More power, a column of selectors on
  every line, and the text field stops being plain text. Two surface-level settings cover the
  real need.
- **List rows with pills.** Against the text-over-pills principle and slower to edit than text.
- **Per-rule checkboxes in a workspace override dialog** (turn single global rules off in one
  workspace). Rules have no ids in a plain-text list, so they were tracked by their text: fixing
  a typo in a global rule silently turned it back on everywhere, a long global list became a long
  checkbox list, and what applied in a workspace had to be worked out from three places. The
  switch plus the workspace's own list covers the same cases.
- **Per-rule hit counts** ("12 this week") next to each line, to spot dead rules. Needed a
  rolling table, a definition of a hit, and hiding in safe workspaces, for a question that rarely
  matters; see Rule editor.
- **Dim instead of blur.** Dimming still shows the image; it fails the purpose.
- **Hide in collections by default.** Breaks counts and covers and surprises the owner (above).

## Risks and open questions

1. Should collection imports skip blacklisted posts (an import-time "Skip blacklisted" option)?
2. Does Gelbooru apply the account's own blacklist to API results? If so the two could double up
   or confuse counts; needs a live check.
3. Very aggressive lists on narrow queries can make Explore fetch many pages; the 5-page cap and
   the message keep it bounded, but the cap needs tuning.

## Phases and effort

1. Core parser/matcher with tests, schema, backend `Blacklist`, Explore hide + count (≈3 days).
2. Settings section (switch, edit buttons, Clear with undo), rule editor dialog with coloring,
   autocomplete and unknown-tag underline (≈2-3 days).
3. Blur mode in collections, reveal in Explore, viewer blurred state (≈3 days).
4. Lookahead tuning, cover blurring (≈1 day).
