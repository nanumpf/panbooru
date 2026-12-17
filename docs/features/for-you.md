# For you

"For you" suggests new searches built only from what the owner keeps. It compares how often each tag
shows up in favorites and albums with how common that tag is on Gelbooru as a whole. Tags kept far
more often than chance point to taste. From those it suggests artists and characters the owner saves
a lot but doesn't follow or search, tag combinations not searched yet, and "more like this album"
searches. There is no machine learning and no remote profile. It is counting, done locally, and every
suggestion states its reason in plain words ("You've saved 41 posts by wlop"). The main surface is a
shelf at the top of a blank New search view. A quieter second entry appears in the empty search
field's dropdown.

## What the owner asked for

> Suggestions built from the owner's own library, no machine learning. Compare how often each tag
> appears in favorites and albums with how common it is on Gelbooru overall (`source_tags`). Tags
> collected far more than average reveal taste: suggest artists saved a lot but not followed/searched,
> and tag combinations not searched yet. Show as an Explore panel with each reason spelled out.

Feedback: "I really like this feature. Come up with a great UI for this and send me screenshots. No
actual functionality yet."

## Design

### 1. The shelf on a blank New search view

![The For you shelf above the latest posts in a blank New search view](img/for-you-shelf.png)

A New search view loads the latest Gelbooru posts right away (UI Decisions 16), so its top already
works as a starting point. The shelf is the gallery's `header` there. It scrolls away with the
gallery and takes no permanent chrome.

- **Header.** "For you" (16 px, semibold) and a faint basis line ("From 1,284 saved posts") so the
  owner knows where the suggestions come from. On the right:
  - **Show others** (shuffle) swaps in the next two suggestions of every group. It wraps around and
    crossfades in place, so the layout doesn't move.
  - **Collapse** (up) shrinks the shelf to its header line. The icon flips, and the collapsed state
    is remembered in `Prefs`.
- **Groups.** There is one column per group, each with its category icon and color: **Artists**
  (red), **Characters** (green), **Tag combinations** (blue), and **From your albums** (muted, album
  icon). Each column shows two suggestions. A group with nothing worth suggesting is left out, and
  the remaining groups share the width. Below about 1,000 px of content width the columns wrap 2×2.
- **Card.** A card has three parts:
  - **Previews.** Three small thumbnails from the search the card opens, which are new posts the
    owner hasn't saved, in the gallery's squircle.
  - **Query.** The query in tag colors, written exactly as it will appear in the search field and
    the view title (underscores kept).
  - **Reason.** One muted line. Reason lines are fixed templates:
    - Artist: "You've saved 41 posts by wlop"
    - Character: "You've saved 19 posts with rem_(re:zero)", or "In 27 saved posts, never searched"
      when that is true and is the stronger signal
    - Combination: "Together in 23 saved posts"
    - Album: "Like Wallpapers: 22 of its 64 posts"
- **Below the shelf** a thin rule and the label "Latest on Gelbooru" separate the suggestions from
  the view's ordinary results.

The shelf shows only in a view whose applied query is empty and whose filters are the New search
defaults. As soon as the owner searches, the view is a normal exploration view and the shelf is gone.
Settings > Gallery gets one switch, "Show For you on new searches" (on by default).

### 2. Hover, actions and "Why"

![Hovering a card shows its actions; resting on the reason opens the Why popover](img/for-you-why.png)

- **Hover** lifts the card onto a faint panel (`#141820`, 15 px radius). Three glass actions appear
  over the previews (`Theme.viewerGlass`, as over media): **Open in background** (plus), **Save
  search** (bookmark), and **Not interested** (x). Each has a tooltip.
- **Click** anywhere on the card turns this blank view into that search, with New search defaults.
  To the owner this is "open as a new exploration view", without leaving an empty view behind. Back
  returns to the blank view with the shelf.
- **Cmd/Ctrl-click, middle-click, or the plus action** opens the search in a background view, using
  the existing branch behavior and its "Opened in background" toast. The shelf stays put.
- **Save search** is "follow". It creates a saved search of type artist, character or search with
  New search defaults, and the suggestion leaves the shelf because saved searches are excluded.
- **Why.** Resting on the reason line for 600 ms (or Space on a focused card) opens the Why popover:
  `PopupSurface` and `radiusPopup`, under the card. It holds five label/value rows:
  - Saved: how many posts, split into favorites and albums
  - On Gelbooru: the tag's post count and the share the owner kept
  - Compared: the lift in words ("38× more often than Gelbooru overall")
  - Last saved
  - Searched
  
  It ends with Not interested (quiet), Save search, and Open (primary). The numbers are the inputs
  to the score, so the popover doubles as an honest debugging view.
- **Right-click** opens the shared `ContextMenu`: Open, Open in background (⌘↩), Save search, Why
  this?, Not interested.
- **Keyboard.** Tab from the search field enters the shelf. Arrow keys move between cards, Enter
  opens, Cmd/Ctrl+Enter opens in background, Space toggles Why, and Delete is Not interested. Escape
  closes the popover first, then returns focus to the search field.

### 3. Card states (close-up, 1:1)

![Card states: resting, hover, loading previews, offline, dismissed, and the context menu](img/for-you-states.png)

- **Loading previews.** The query and reason show at once, because they come from the local cache.
  The three slots are plain `tileBg` squircles until each thumbnail arrives, with no spinner on
  every card.
- **Offline, or no Gelbooru credentials.** The previews fall back to the owner's own saved posts
  that drove the suggestion. They are drawn with the normal favorite outline, so they are
  recognizably "yours". Opening still works whenever the network does.
- **Not interested.** The slot keeps its size and shows "Won't suggest mika_pikazo again · Undo"
  for 6 seconds. Then the next suggestion of that group fades in. For a combination, the menu
  offers "Not interested in this combination" (the default) and, in the Why popover, per-tag "Never
  suggest scenery".
- **Preview error.** A failed preview stays an empty squircle. The card is still usable, and the
  failure is never shown as an error on the card.

### 4. Early library

![Too few saved posts: the shelf becomes one quiet line with progress](img/for-you-early.png)

Below 30 saved posts the counts are noise, so the shelf shrinks to one outlined line instead of
guessing: "Suggestions start once you've saved about 30 posts". A faint second line says "Favorite
posts or add them to albums. They're based on what you keep, nothing else." Then comes "12 of 30"
with a thin `PbProgressBar`, and a Hide (x) button, which turns the setting off. The latest posts
move up.

Related one-liners use the same outline:
- Enough posts but nothing stands out: "Nothing stands out yet. Suggestions appear when some artists
  or tags show up much more often in what you save."
- No tag counts yet (no API key, first run): "Suggestions need tag counts from Gelbooru." with a
  "Settings" button.
- Computing for the first time: "Looking through 1,284 saved posts…" with an indeterminate bar.
  This is rare, because results are cached.

### 5. Quiet second entry: the empty search field

![An empty, focused search field lists the top suggestions where autocomplete would be](img/for-you-dropdown.png)

In any exploration view, clearing the field while it has focus shows up to five top suggestions,
across groups, in the autocomplete dropdown's place, under a "For you" title. Each row has the
category icon, the colored query, and the reason in faint 11 px text on the right, the same layout
as autocomplete's name and count. To match the autocomplete rules, Up/Down select a row and
Enter/Tab/click **insert** the query with a trailing space without searching. Cmd/Ctrl+Enter opens
the row in background. "All suggestions" opens a New search view, which has the shelf. The dropdown
disappears on the first typed character, when autocomplete takes over. It never shows in album or
Favorites search.

## Behavior and rules

### Scoring

The scoring runs per source and is pure arithmetic over local data.

**Corpus.** The distinct saved items in favorites ∪ albums. In a safe workspace only posts rated
General count, and only albums marked for safe mode feed the album group.

**Recency weight.** Each item gets `w = 0.5^(age_days / 180)`, where age is measured from its most
recent favorite or album addition. Taste drifts, and old saves fade without being forgotten.
`N = Σ w` over the corpus.

**Per tag t:**

- `c_t`: the raw saved count (used in reason lines, always exact)
- `C_t = Σ w` over the saved items carrying t
- `n_t`: the Gelbooru post count, from `source_tags.count`. `G` is the total Gelbooru post count,
  from the count of an empty query, cached daily.
- Expected saves at chance: `E_t = N · n_t / G`
- Smoothed lift: `L_t = (C_t + α) / (E_t + α)`, with `α = 3`. The pseudo-count keeps tags with only
  a few saves from dominating.
- Score: `S_t = C_t · ln(L_t)`. This is TF-IDF-like: it rewards both "saved a lot" and "much more
  than chance". It is the tag's contribution to KL divergence, so a tag saved 40 times at 30× lift
  beats one saved 6 times at 200× lift.

**Eligibility, singles (artist and character):**

- `c_t ≥ max(5, ⌈0.003·N⌉)`
- `L_t ≥ 5`
- `n_t − c_t ≥ 30`, so there is something left to discover
- category known from `source_tags`

**Exclusions (all groups):**

- tags in any open view of the current workspace
- tags in its closed-view history and the search log of the last 90 days (see Architecture)
- tags in any saved search query
- dismissed keys
- `metadata` category tags (highres, translated…), and general tags with `n_t > 2% of G` (1girl,
  solo) as standalone suggestions

**Combinations:**

1. Candidates are general and copyright tags with `L ≥ 3` and `c ≥ 5`.
2. Pairs come from local co-occurrence, with `c_ab ≥ 4` and
   `c_ab / min(c_a, c_b) ≥ 0.35` (the two really go together).
3. Pairs are ranked first with an independence estimate.
4. Only the top 20 get a real Gelbooru count `n_ab` (one count request each, cached 7 days), and
   then `S_ab = C_ab · ln((C_ab+α)/(N·n_ab/G + α))`.
5. A pair is dropped if `n_ab < 30` or if either tag is already a single suggestion.

Triples are out of scope for v1.

**Albums.** For each album with at least 15 posts (not temporary), run the same formula with the
album as the corpus. Take the top two general or copyright tags whose pair covers at least 30% of
the album. The reason uses the coverage. The previews skip posts already in that album.

**Ranking and diversity.**

- Each group is sorted by S. A tag appears in at most one suggestion across all groups.
- Each group keeps a pool of 8 for Show others.
- Characters whose only lift comes from an already-suggested artist (more than 80% of their saves
  share that artist) are pushed down.

**"Never searched"** is claimed only if the query is absent from the search log entirely.
Otherwise the template without it is used.

### Freshness and dismissals

- Results are cached and shown instantly. They are recomputed 30 s after a library change
  (debounced, at most every 10 minutes), when `source_tags` counts refresh, or when Show others
  runs out of the pool.
- A dismissal is permanent per key (kind + normalized query) until Settings > Gallery > "Reset
  hidden suggestions". Dismissals are global, not per workspace, because taste is the owner's, not
  the workspace's.

### Previews (lazy and cheap)

- Only cards that are on screen request previews, two requests at a time, at a lower priority than
  any user search, and paused while a user search is in flight.
- A preview is the **first page of exactly the search the card opens** (New search defaults, plus
  `rating:general` in safe mode). The first three posts not already saved become the thumbnails.
  The page is kept in memory for 30 minutes and handed to the new view when the card is opened, so
  opening a suggestion shows results immediately. The preview request is the opened view's own
  first request, made ahead of time, which is why it costs nothing extra.
- Thumbnails use the existing remote media refs (`r:<hash>`) and the small derivative recipe. The
  card never sees a URL.
- In total, one shelf costs at most 8 search requests, plus up to 20 cached count requests a week
  for combinations.

## How it fits the architecture

- **Pure logic in `src/core/taste.{h,cpp}`** (QtCore only). It takes tag counts, weights and
  exclusions and returns ranked suggestions with their reason data. Qt Test covers it with
  hand-built fixtures (lift math, smoothing, thresholds, diversity). There is no TypeScript
  original, so there are no vectors.
- **`SuggestionService` in `src/backend/library/`.**
  - On `DbThread` it reads per-item tags, dates, `source_tags` counts, saved-search queries,
    dismissals and the search log as plain data, in batches of 2,000 items so other DB work
    interleaves.
  - Scoring runs off the DB and GUI threads (QtConcurrent) on that copied data.
  - Results go back to `DbThread` to be cached, and the service signals when they are ready.
  - Count and preview requests go through `SourceService` (and thus `SafeFetcher` and its
    destination policy, rate limiting and backoff).
  - It never runs while a backup or restore holds `refuseWrite`.
- **`ForYouController` in `src/app`** takes its `BackendClient` explicitly (no singleton). It
  exposes `state` (`early` / `needsCounts` / `ready` / `nothing`), groups, preview refs per card,
  `open(id, background)`, `dismiss(id)`, `undo(id)`, `save(id)` and `why(id)`.
- **QML:** `explore/ForYouShelf.qml`, `explore/SuggestionCard.qml` and `explore/WhyPopover.qml`,
  set as the `Gallery.header` in `ExplorePage` when the view is blank. `SearchRow` gets an optional
  `emptySuggestions` list for the dropdown. Opening reuses `Workspace.replaceTag`/`branchTag`, and
  `ExploreSearch` gains an `adoptPrefetched(page)` path for the handed-over first page.
- **Schema (one migration, append-only):**
  - `suggestion_dismissals (kind text, key text, dismissed_at integer, primary key (kind, key))`
  - `suggestion_cache (workspace_mode text, rank integer, kind text, key text, query text, reason
    text /* JSON: counts for the Why popover */, score real, computed_at integer)`
  - `source_query_counts (source text, query text, count integer, fetched_at integer, primary key
    (source, query))` for combination counts
  - `search_log (query text primary key, last_at integer, runs integer)`. This is the normalized
    applied queries of exploration views. It stays local, is cleared with "Reset hidden
    suggestions", and is never exported.
  - Optional, measure first (NATIVE-PLAN section 14): `item_tags (item_id, tag)`, filled on save and
    backfilled, if parsing `post_snapshots` JSON for 50k items is over a 300 ms budget. Album and
    Favorites search would benefit as well.
- `refreshSavedTags` already keeps `source_tags.count` fresh for every saved tag, which is the
  denominator this needs. Nothing new is fetched for singles.
- Invariants hold:
  - no SQL on the GUI thread
  - no blocking: the first paint uses the cache, and the state line covers a cold start
  - QML gets refs and strings only
  - no new log fields beyond tag names (no ids or keys)

## Alternatives considered

- **A "For you" sidebar destination or page.** Rejected: it adds a permanent row to a sidebar the
  owner keeps minimal, and it duplicates New search, which is already the "where do I start" place.
- **One mixed horizontal carousel.** Rejected: it loses the grouping that makes reasons scannable,
  and horizontal scrolling is awkward with a mouse wheel on desktop.
- **Raw frequency ("your top tags").** Rejected: it only surfaces 1girl, long_hair and the owner's
  open searches. Lift against Gelbooru is the whole point.
- **Collaborative filtering or embeddings.** Rejected by the owner's brief: they are opaque,
  external, and can't explain themselves in a sentence.
- **Big preview cards (one large image each).** Rejected: three small previews show the *range* of
  a search better than one hero image, and they keep the shelf under about 430 px.
- **Suggestions inside Favorites or album pages.** Rejected: those pages are about what the owner
  already has, while discovery belongs in exploration.

## Risks and open questions for the owner

1. **Search log.** "Never searched" and the exclusion of past searches need a small local log of
   applied queries (`search_log`). Is a local history acceptable, or should exclusions use only open
   views, closed-view history and saved searches, and drop the "never searched" wording?
2. **Album suggestions arming the album.** Opening "Like Wallpapers" could arm Wallpapers as the
   quick target (the album button, plus review progress), so keepers go straight in. That would be
   a strong workflow, but it is surprising if unwanted. Should that be the default?
3. **Where else, if anywhere.** The shelf lives only on blank New search views, plus the empty-field
   dropdown. Is that discoverable enough, or does the owner want the dropdown dropped to stay even
   quieter?
4. **Thresholds.** The 30-post start, `L ≥ 5`, and `c ≥ 5` are starting values. They should be
   tuned against the real library before shipping.
5. **Tag aliases and implications.** These are risks rather than questions:
   - An artist with alias tags splits its counts.
   - Character tags imply copyright, so copyrights always look lifted. That is why copyright only
     appears inside combinations.
6. **Stale `post_count`.** Counts can be up to 24 h old, which is harmless for ratios.

## Phases and effort

Sizes, owner time and risk flags as defined in [Effort](README.md#effort). Qn is open question n above.

| Phase | Scope | Agent | Owner | Risk |
|---|---|---|---|---|
| 1. Scoring core | `core/taste` with unit tests and a bench on 50k synthetic items | S | Q4 (tuned later) | None |
| 2. Service | Service, migration, cache, dismissals, search log, count cache | M | Q1 | `migration` |
| 3. Shelf UI | Cards, groups, Show others, collapse, early and empty states, Settings switch; lazy previews and the prefetch handover to `ExploreSearch` | M | Q2, Q3; heavy feel | None |
| 4. Extras | Why popover, context menu, keyboard navigation, empty-field dropdown | S | Light feel | None |

Phases 1–3 alone are a shippable v1.
