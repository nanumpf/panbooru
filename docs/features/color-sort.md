# Color sort and color filter

Arrange a gallery by hue or brightness, and narrow it to a color. Colors come from Panbooru's own
thumbnails, never from Gelbooru, so this works on what Panbooru has: the whole library in
Favorites and albums, and only the loaded results in Explore.

## What the owner asked for

> "Yeah why not. Of course this only works on posts in the gallery. Sort by hue/brightness would be
> interesting."

So: hue and brightness sorts, a minimal color filter, and an honest UI about the Explore limit
(Gelbooru cannot sort by color, so Explore only rearranges what is loaded).

## Design

Everything lives in the existing sort popover in the search field. No new toolbar button.

### Explore: arrange loaded posts

![Explore with the sort popover open: Gelbooru sorts as radios, a Color section marked "loaded posts" with Hue / Brightness chips and the swatch row; the gallery arranged by hue](img/color-sort-popover.png)

- The **Sorting** radios stay Gelbooru's sorts (Newest, Oldest, Highest score, Random). They
  still need Search, as now.
- Below a separator, **Color · loaded posts**. The muted "loaded posts" is the whole explanation;
  no dialog, no tooltip needed.
- **Hue** and **Brightness** are toggle chips (the Posted popover's chip style). Clicking one
  arranges the loaded posts at once, without Search and without refetching; clicking it again
  returns to fetch order. They are local, so they never mark the search dirty.
- While arranged, infinite scroll pauses: the gallery ends with the existing bottom slot showing
  "240 loaded posts" and a quiet **Load more** button. Loading more fetches the next batch in
  Gelbooru order and merges it into the arrangement, keeping the top visible tile anchored.
- The sort button shows its normal icon with the active state while an arrangement or color
  filter is on, so a rearranged gallery is never mistaken for Gelbooru's order.

### Favorites and albums: real sorts

![Favorites sorted by brightness, dark to light, over the whole collection](img/color-sort-brightness.png)

In collections Hue and Brightness are simply two more radios after Random, with the same
Search-to-apply rule as the other sorts. They order the whole collection in SQL, so scrolling and
paging behave exactly like "Date added".

### Color filter

![Favorites filtered to blue and sorted by hue: the active color sits as a swatch inside the search field](img/color-sort-filter.png)

- One row of eleven swatches: red, orange, yellow, green, teal, blue, violet, pink, then white,
  gray, black. One color at a time; clicking the selected swatch clears it.
- The active color shows inside the search field as a small swatch with an ×, next to the filter
  icons, so it is visible after the popover closes (search tags stay plain text; this is a filter,
  like rating). × clears it.
- **Collections:** the filter is part of the applied search (Search to apply), whole library.
- **Explore:** like the chips, it applies at once to loaded posts and pauses infinite scroll; the
  bottom slot reads "23 of 400 loaded match · Load more".
- Empty result: the usual **No results**; in Explore "No loaded posts match" with Load more.

### Look of the sorted gallery

- **Hue** starts at red and walks the wheel (red, orange, yellow, green, teal, blue, violet,
  pink). Within a narrow hue band, lighter first. Nearly gray images go last, ordered light to
  dark, so the rainbow is not broken by a gray tile in the middle.
- **Brightness** goes dark to light (perceived lightness, L*). The sort-direction choice is not
  offered; Oldest/Newest-style reversal adds a control for little gain.

## Behavior and rules

- **Dominant color** of an image: decode the 320 px thumb (already in memory or on disk when the
  thumb is made), downsample to 48x48, convert to CIELAB, k-means with k = 5 (fixed seed, 6
  iterations), drop clusters under 4 % of pixels. Store up to four swatches as Lab + weight, sorted
  by weight. A near-uniform border (more than 60 % of edge pixels within ΔE 6) is down-weighted so
  white or black letterboxing does not become the dominant color.
- **Sort keys** from the swatches: `lightness` = weighted mean L*; `chroma` = weighted mean C*;
  `hue` = hue angle of the most weighted swatch with C* ≥ 15, or null when none (achromatic).
- **Filter bins:** each swatch with weight ≥ 12 % sets one bit of an 11-bit mask: achromatic
  swatches (C* < 12) go to white/gray/black by L* (> 80, 30..80, < 30); others to one of eight hue
  bins. A post matches a color when its bit is set. Bins are coarse on purpose: "blue" should
  mean blue to a person, not ΔE < 10.
- Videos use their poster thumb, animated images their first frame (the thumb already is).
- Posts without colors yet (thumb never made, decode failed) sort after colored ones in hue and
  brightness and never match a color filter.
- The algorithm version is stored with the colors. A version change recomputes in the background.

## Architecture fit

- **Library (Favorites, albums):** new table `item_colors(item_id primary key references
  saved_items, version, hue real, chroma real, lightness real, bins integer, swatches blob)` with
  indexes on `(hue, lightness)`, `(lightness)` and `(bins)`, added by a migration in
  `src/store/migrations.cpp`. Colors are computed by `DerivativeService` right after it writes the
  `thumb` recipe (it already holds the decoded image; about 0.3 ms extra per thumb at 48 px) and
  written on `DbThread`. A low-priority backfill job fills existing items in batches and
  stops when nothing is missing.
- **Queries:** `collectionOrder` is a port of `collection-sort.ts` and must keep matching its
  vectors, so Hue and Brightness are a native extension next to it (`colorOrder(sort)` in
  `src/core/collectionsort` or a new `src/core/colorsort.*`), joined by `left join item_colors`.
  Hue order: `hue is null, hue_bucket, lightness desc` with achromatic items ordered by lightness
  after. The filter adds `(bins & ?) != 0`. Reads go through the read-only reader connection.
- **Explore:** thumbs of remote posts already pass through the backend image path. The same
  palette function runs there and caches results in memory by post id (and alongside the cached
  thumb on disk), never on the GUI thread. To arrange, the page asks the backend for the colors of
  all loaded posts; thumbs not fetched yet (off-screen) are fetched at thumb size only, with the
  existing prefetch limits. The order itself is a pure function in `src/core` (`colorArrange(posts,
  colors, mode)`), tested with Qt Test. While thumbs are still coming in, the bottom slot shows
  "Arranging 240 posts…" with the small spinner; the gallery reflows once, not per post.
- **Workspace persistence:** `CheckpointView` gains native-only `arrange` ("", "Hue",
  "Brightness") and `color` (bin name or ""), like `lastViewedId`; collections keep sort and color
  in their saved query state.
- **QML:** `explore/SearchRow.qml` sort popover gains the Color section (chips in Explore, extra
  radios via `sorts` in collections), the swatch row and the in-field swatch.
  `collections/CollectionData.qml` gains the two sort names. QML never sees pixels or Lab values,
  only the order and the active color name.
- Files: `src/store/migrations.cpp`, `src/backend/media/derivativeservice.*`, a palette helper in
  `src/backend/media/`, `src/backend/library/search.cpp` / `collectionsql.h`, new
  `src/core/colorsort.*`, `SearchRow.qml`, `CollectionData.qml`, the Explore page, tests
  (`tst_colorsort`, a bench case for palette cost in `bench_library`).

## Alternatives considered

- **A separate Color button in the search field.** One more icon for a secondary feature; the
  sort popover is where people look for order.
- **A hue slider or a color picker for the filter.** Precise but fiddly, and precision is false:
  "dominant color" is fuzzy. Eleven named bins are faster and predictable.
- **`color:blue` as a typed search token.** Fits "text over pills", but invents syntax Gelbooru
  does not have, and in Explore it would look like a remote tag. Could be added later as an alias.
- **Average color instead of clusters.** Cheap but wrong: a red character on a blue sky averages to
  purple.
- **Computing colors in QML from the thumbnail.** Forbidden by the threading rule and repeated
  every session.

## Risks and open questions

1. Arranging a large Explore result (1,000+ loaded posts) fetches many thumbs at once. Cap at the
   loaded count, but is a hard cap (say 2,000) needed?
2. Should Explore remember an arrangement across Search (new query, same view)? Proposed: yes,
   like the target album, until the chip is turned off.
3. Hue order is circular; starting at red is a choice. Pink sits at the end, next to red at the
   start, which reads fine in practice.
4. Anime art has large flat white backgrounds. Border down-weighting helps; a fixture set of real
   thumbnails (kept out of the repo) is needed to tune the 12 % bin threshold.

## Phases and effort

Sizes, owner time and risk flags as defined in [Effort](README.md#effort). Qn is open question n above.

| Phase | Scope | Agent | Owner | Risk |
|---|---|---|---|---|
| 1. Palette core | Lab k-means, keys and bins in `src/core`, unit tests and a bench | S | Q3, Q4 | None |
| 2. Library colors | Migration, compute on thumb creation, backfill job | M | None | `migration` |
| 3. Collection sorts and filter | SQL order and filter, popover radios, swatch row, in-field swatch | S | Light feel | None |
| 4. Explore arrangement and filter | Remote palette cache, arrange call, paused infinite scroll with Load more, checkpoint fields | M | Q1, Q2; light feel | `live` (thumb fetch load) |
