# Tag blacklist

A global list of tag rules that hides matching posts in searches and blurs them in the owner's
own collections, with a per-workspace override. It is a preference, not a safety boundary: safe
mode stays the hard guarantee, the blacklist is taste.

## What the owner asked for

> Yes. Global tag blacklist with a workspace override is something I need.

## Design

### Settings > Blacklist

![Settings > Blacklist](img/tag-blacklist-settings.png)

- **Plain text, one rule per line**, in a field styled like the search field (not list rows or
  pills: "text over pills"). Tags are colored by category as you type, `-` and `rating:` muted.
  Autocomplete is the search field's (same popover, same keys: Up/Down, Tab/Enter inserts).
- **Rule syntax** (Gelbooru's own blacklist syntax, so it can be pasted from there):
  - `tag_a tag_b` matches posts with both.
  - `-tag` inside a rule excludes: `blood -comic` matches posts with blood that are not comics.
  - `rating:general|sensitive|questionable|explicit` (or `g s q e`) is allowed as a term.
  - No OR, wildcards, or grouping. A rule made only of negations is invalid (it would hide
    almost everything) and is underlined with a red one-line explanation below the field.
  - Blank lines and lines starting with `#` are ignored (comments).
- **Saved as you type** (debounced 600 ms), "Saved" flashes in the header like other settings.
- Right-aligned faint **hit counts** per line ("12 this week") so dead rules are visible.
  Counted in memory per session plus a small rolling table; never shown in a safe workspace.
- **In searches**: Hide (default) or Blur. **In albums and favorites**: Blur (default), Hide, Show.
  One setting per surface, not per rule: per-rule modes were considered and dropped (see below).
- **Workspaces**: a one-line summary of the current workspace's override and **Edit for Main**.

### Workspace override

![Blacklist in Main](img/tag-blacklist-workspace.png)

A dialog opened from Settings ("Edit for <workspace>") or the workspace picker row menu
("Blacklist…"):

- **Use the global blacklist** switch. Off = the workspace ignores the global list entirely.
- When on, every global rule as a checkbox row; unchecking a rule turns it off **only here**
  ("Off in Main"). Rules are matched by their normalized text, so editing a global rule's text
  re-enables it everywhere (stated in a tooltip).
- **Only in Main**: a second rule editor with the same syntax, coloring and autocomplete.
- Saves as you go; Done closes. New workspaces start with the global list and no extras.
- A safe workspace's override cannot loosen safe mode, because safe mode filters first.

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
- **Safe mode is applied first** and is unaffected. In a safe workspace hit counts and "N hidden"
  only count posts that passed safe mode (they never hint at unsafe content).
- **Saved searches and collection imports** ignore the blacklist: an import adds what the query
  matches; the added posts then show blurred in the album. (Open question below.)
- Export and download actions are not filtered; they act on what the owner selected.

## Architecture fit

- **core/** `blacklist.{h,cpp}` (QtCore, unit-tested): `parseRules(text) -> {rules, errors}`,
  `Rule::matches(tags, rating)`, `effectiveRules(global, override)`. Pre-indexed by the rule's
  rarest positive tag so matching a 20-post page against 100 rules is a hash lookup per tag.
- **Storage**: rules are library data shared by workspaces, so they live in SQLite, not `Prefs`:
  migration 8 adds `blacklist_rules (scope text, position int, text text, primary key(scope,
  position))` where scope is `global` or a workspace id, plus `workspaces.blacklist_global
  integer not null default 1` and `blacklist_disabled (workspace_id, rule_text)`.
- **backend**: a `Blacklist` object owned by `Backend` next to `SafeMode`, holding the active
  workspace's compiled rules (swapped atomically on claim and on edit, like the safe-mode flag).
  - `SourceService::annotate`: right after the safe-mode backstop, set `blacklist: "hide" |
    "blur"` and `blacklistRule` on each post; hidden posts stay in the reply so the view can
    reveal them. (Unlike safe mode, the blacklist is not a security boundary, so the view filters.)
  - `library/search.cpp`: `SearchSpec.blacklist` with mode; Hide excludes in SQL via the
    snapshot tags (`json_each`) before paging; Blur adds a flag column.
  - Media is not gated: blurred thumbnails load normally and are blurred in QML.
- **App/QML**: `SettingsPage.qml` (Blacklist section, rule editor component with tag coloring,
  reuse of the search autocomplete), `WorkspacePicker.qml` (row menu item), new
  `BlacklistDialog.qml`, `JustifiedRowsModel` skips hidden posts unless revealed, `GalleryTile.qml`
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
- **Dim instead of blur.** Dimming still shows the image; it fails the purpose.
- **Hide in collections by default.** Breaks counts and covers and surprises the owner (above).

## Risks and open questions

1. Should collection imports skip blacklisted posts (an import-time "Skip blacklisted" option)?
2. Does Gelbooru apply the account's own blacklist to API results? If so the two could double up
   or confuse counts; needs a live check.
3. Hit counts: worth the small table, or session-only?
4. Very aggressive lists on narrow queries can make Explore fetch many pages; the 5-page cap and
   the message keep it bounded, but the cap needs tuning.

## Phases and effort

1. Core parser/matcher with tests, schema, backend `Blacklist`, Explore hide + count (≈3 days).
2. Settings editor with coloring and autocomplete, workspace override dialog (≈3 days).
3. Blur mode in collections, reveal in Explore, viewer blurred state (≈3 days).
4. Hit counts, lookahead tuning, cover blurring (≈1-2 days).
