# Related posts and reading mode

A quiet strip in the viewer shows a post's parent and children when Gelbooru has linked them, and
a reading mode lets the owner read a sequence (a pool, or a parent with its children) as pages,
either scrolling vertically or turning pages. The strip only appears when there are relations,
and it uses API fields Panbooru already receives. Pools need more work, because Gelbooru has no
pool API, so they come in a later phase.

## What the owner asked for

> "Potentially useful if Gelbooru properly tags this. I don't know if it does. But either way,
> come up with a good UI for that."

The owner wants a parent/child strip and a reading mode for pools and comics. The reading mode
needs vertical-scroll and page-turn variants, a page indicator, loading ahead of time, a
remembered stopping point, and a clear way in.

## What Gelbooru actually provides

| Data | Where | Reliability |
|---|---|---|
| `parent_id` (0 = none), `has_children` (`"true"`/`"false"` as a string) | Every post in `dapi` post search (see `tests/fixtures/gelbooru/posts.json`, `docs/features/research/boorus.md`) | Fields are always present. **Panbooru drops both today** (`gelboorunormalize.cpp`). |
| Children of a post | Search `parent:<id>` | Standard Gelbooru 0.2 metatag, the target of the site's "child posts" link. Not on the current cheatsheet. **Unverified, check with one API call.** |
| Pools | Site HTML only: `page=pool&s=list`, `page=pool&s=show&id=N`. The list paginates to `pid=15675`, about 15.7k pools; most hold fewer than 35 posts, a few hold hundreds. | No pool endpoint in `dapi`. |
| Posts of a pool | `pool:<id>` metatag (on the cheatsheet; "search limit around 50k") | Works through the normal post API. The pool page listed its posts in ascending id. **Whether `pool:` results follow the pool's manual order is unverified**, so Panbooru sorts them `sort:id:asc`. |
| Which pools a post is in | Only the post's HTML page (`page=post&s=view&id=N`) | No API. Needs scraping, which is fragile. |
| `comic`, `4koma`, `multiple_views`, `translated` tags | Ordinary tags | Say what kind of image it is, not the order. They cannot build a sequence. |

**How reliable is it?** Parent/child links are **sparse and uneven**: most posts have neither.
Where links exist, they mostly join *variants* (alternate versions, edits, color or censor
variants, size duplicates), not ordered pages. Many Gelbooru posts are imported from Danbooru
(`owner: "danbooru"` in the fixture), and whether those imports keep Danbooru's parent links is
**unverified**. Pools are the real comic structure, but they are only reachable through HTML.
So the design:

- treats a parent and its children as a **family** (an unordered set, shown in id order),
- treats a **pool** as the true reading sequence,
- shows nothing when neither exists, which will be most of the time.

Before Phase 1 ships, measure with the owner's key: run counts for `parent:>0` (or `has_children`)
on a few typical searches. If fewer than about 1% of the owner's usual results have relations,
build only the strip and leave reading mode to pools.

## Design

### 1. Related strip (viewer, bottom edge)

![Viewer with the related strip: parent set apart on the left, current post ringed, position and Read on the right](img/related-posts-and-reading-viewer-strip.png)

- **Where:** a glass strip centered at the bottom edge, 20 px from the bottom, with the same glass
  and 16 px radius as `VideoBar`. It floats over the image and never resizes it: the family
  arrives after the image is on screen, so reserving space would make the image jump. It fades with the other controls (`controlsShown`). Like the
  icon bar, it stays visible while the right panel is open.
- **Only when relations exist:** shown when `parentId` is set or `hasChildren` is true, and only
  once the family has loaded. A post with no relations shows nothing: no empty state and no
  placeholder. While the family loads (one API call), nothing shows; the strip fades in when the
  result arrives, and only if the user is still on that post.
- **Contents:** 62 px tall squircle thumbnails (radius 12) in id order. The **parent** comes first,
  captioned "Parent" in 10 px muted text, with a hairline gap separating it from the children.
  The **current post** has a 2 px white ring. Other thumbnails sit at 82% opacity. On the right:
  the position, "3 of 5", and a **Read** button (book-image icon) that opens reading mode at the
  current post.
- **Many children:** the strip shows at most 9 thumbnails, which scroll horizontally to keep the
  current post centered. Above 9, the count reads "3 of 41".
- **Interaction:** clicking a thumbnail opens that post in the viewer, inserted after the current
  result as a detour: Back returns to the post you came from, and the gallery's result list is
  unchanged. Hovering shows the usual tooltip ("Parent", "Child 2", with the post id). The keys
  **[** and **]** step to the previous and next family member (customizable). **R** opens Read.
- **A child whose parent is deleted or hidden by the rating filter:** the parent slot is left out
  and the children still show. A rating-filtered member is left out silently, just as the gallery
  never shows it.

### 2. Side panel variant (when the panel is open)

![Side panel with a Related card between details and tags: family thumbnails and the pool row with Read](img/related-posts-and-reading-panel.png)

When the right panel is open, the same information moves into a **Related** card between
Details and Tags, and the bottom strip hides. Details live in one place; the bottom edge stays
for the image and video. The card has:

- the family as 56x76 thumbnails, captioned "Parent" and "3 children",
- a **Pool** row (Phase 3) with the pool name, the position "4 of 12", and **Read**. The pool row
  and family row appear independently; the card is absent when both are empty.

**Recommendation:** ship both. The strip is the quiet default; the card is the richer view for
people who already keep the panel open. Strip only was considered: it hides the pool name, which
needs width. Panel only hides relations from anyone who keeps the panel closed, and that is the
default.

### 3. Reading mode: vertical scroll

![Reading mode, vertical scroll: pages stacked in one column, a sized placeholder loading below, position rail on the right](img/related-posts-and-reading-reading-vertical.png)

- A full-window layer over the viewer with the near-black app background (`Theme.background`), not
  the blurred backdrop: pages are read side by side, and the backdrop would change colour on
  every page.
- Pages stack edge to edge with a 6 px gap in one column, 680 px wide by default; Cmd/Ctrl +/-
  changes the width (remembered globally). Every page's height is known up front from the post's
  `width`/`height`, so the column never jumps while images arrive. A page still loading is a
  `Theme.tileBg` box of the right size with a small spinner.
- **Top center pill:** the sequence name ("Rainy day short comic", or the parent's first
  character/copyright tag for a family) and "4 / 12" (the page that covers the window's middle).
- **Top right glass bar:** a **Scroll / Pages** switch, fullscreen, and the details panel toggle
  (the panel shows the current page's details and tags, unchanged).
- **Right rail:** a 3 px hairline: the track, the loaded range (lighter), and the visible window
  (white). Dragging it scrubs.
- **Keys:** Space / Shift+Space scrolls one screen, Down/Up scrolls smoothly, Left/Right jumps a
  page, Home/End, Escape leaves (topmost-layer rule).
- Chrome fades on inactivity as in the viewer. The rail stays visible.

### 4. Reading mode: page turn

![Reading mode, page turn: one page fitted, edge buttons, segmented page bar with a hover label](img/related-posts-and-reading-reading-pages.png)

- One page fitted to the window (the viewer's fit rules and zoom work unchanged), with the
  viewer's own edge buttons. Left/Right, A/D, and clicking the right or left third turn pages.
  There is no slide animation, matching the viewer; the held-still rule avoids flashes.
- **Page bar:** a glass pill with one 26x4 segment per page: white is the current page, light
  means ready, faint means not loaded. Hovering a segment shows "Page 9"; clicking jumps there.
  Above 30 pages, it becomes a continuous hairline with a thumb.
- No two-page spreads in v1. Most Gelbooru comics are single tall pages. Spreads are an open
  question.

### Entry points

1. **Read** in the strip or the side panel card opens at the current post.
2. **R** in the viewer when a sequence exists.
3. A gallery whose query is exactly `pool:<id>` shows a **Read** button at the end of the search
   row. This also covers a pool URL the owner pastes in as a query.
4. Leaving reading mode returns to the viewer on the page you were reading, so stepping
   continues from there.

### Remember where you stopped

- The stored position is per sequence (`pool:<id>`, or `family:<rootId>`) and holds the page's
  post id plus the scroll offset within the page. It is written 1 s after scrolling stops and on
  exit.
- **Read** opens at the remembered page when you entered from the first page or from the pool
  row. When you entered from a specific post, it opens there. The Read tooltip says "Continue at
  page 4" when a position exists.
- Positions older than 180 days are pruned.
- At the last page, the page bar shows "End". Pressing Right once more does nothing; there is no
  auto-advance into another pool.

## Behavior and rules

- The family is fetched **only** when the current post has `parentId` or `hasChildren`, and only
  after the viewer has rested on it for 300 ms. Fast stepping costs no API calls.
- The family takes one call, `parent:<rootId>` (plus the root post itself when it is not in the
  loaded results), and is cached per session by root id. Siblings reuse the cache.
- The usual rating filter and blacklist apply to family and pool members.
- Reading mode loads ahead: in Scroll mode, samples for the next 4 pages and previews for the
  next 12; in Pages mode, the next 2 samples. Originals load only on zoom or with "Prefer quality".
  It uses the smart-prefetch scheduler (see `smart-prefetch.md`) with a known direction, so the
  window is simple.
- In albums and Favorites, saved items carry `parentId` and `hasChildren` in their snapshot.
  Online, the family is fetched as above. Offline, the strip shows only the family members that
  are saved.
- Video pages are rare in sequences. They show their poster and play inline in Pages mode; in
  Scroll mode they are posters with a play badge that open in the viewer.

## Architecture fit

- **Source:** `gelboorunormalize.cpp` adds `parentId` (string, omitted when 0) and `hasChildren`
  (bool) to the post JSON. If normalization is a port, add a vector case first (AGENTS.md).
  `SourceService::family(rootId)` runs `parent:<id>` through the existing search path, so it
  uses `SafeFetcher`, the rate limiter and the credential append.
- **Pools (Phase 3):** `SourceService::poolPosts(poolId)` uses `pool:<id> sort:id:asc` through the
  API. Membership (`postPools(postId)`) needs the HTML post page from the API host. That means a
  narrow addition to the destination policy (path `index.php`, `page=post&s=view`, numeric `id`
  only) and a tolerant parser that returns `{poolId, name}` or nothing. It runs only when the side
  panel shows the post, and results are cached in a new `source_post_pools(post_id, pool_id, name,
  fetched_at)` table, refreshed after 7 days.
- **Reading positions:** a migration adds `reading_positions(sequence_key TEXT PRIMARY KEY, post_id,
  offset REAL, updated_at)`. Reads and writes go through a small `ReadingService` on `DbThread`.
  The GUI never waits for it: Read opens at page 1 and jumps once the position arrives (normally
  under a frame).
- **QML never sees upstream URLs:** thumbnails go through `/api/media/<ref>?recipe=thumb` as in
  the gallery; pool names and ids are plain data.
- **Files:** `src/backend/source/{gelboorunormalize,sourceservice}.*`,
  `src/backend/net/destinationpolicy.*` (Phase 3), a new `src/backend/library/readingservice.*`, a
  migration in `src/store/`, `src/app/viewersupport.*` (`family()`, `readingPosition()`), new QML
  `viewer/RelatedStrip.qml`, `viewer/RelatedCard.qml`, `viewer/ReaderView.qml` (a `ListView` with
  `cacheBuffer` for Scroll, `ViewerStage` reuse for Pages), plus `Viewer.qml` and `SidePanel.qml`
  edits.

## Alternatives considered

- **Infer sequences from tags** (`comic` + same artist + adjacent ids): too many false
  positives, and the order would be guesswork. Rejected.
- **Danbooru's pool API via the post's md5:** a second source, a different account, and a
  different set of terms. Out of scope while Panbooru is Gelbooru-only. It could follow a
  multi-booru adapter (`research/boorus.md`).
- **A strip that is always on**, with "No related posts": noise on 95%+ of posts. Rejected.
- **Webtoon-style infinite reading across pools:** no reliable "next pool". Rejected.

## Risks and open questions

1. `parent:` metatag support and how common relations are are **unverified**. Measure before
   building reading mode for families.
2. Pool membership depends on scraping HTML. Is the owner fine with one HTML fetch per opened
   post (with the panel open), or should pools start only from a pasted `pool:<id>` query?
3. Pool order: `sort:id:asc` matches most pools but not reordered ones. HTML would give the true
   order at the cost of another scrape.
4. Two-page spreads and right-to-left reading (manga): needed?
5. Is reading mode for a *family* (variants) useful, or should Read appear only for pools?

## Phases and effort

Sizes, owner time and risk flags as defined in [Effort](README.md#effort). Qn is open question n above.

| Phase | Scope | Agent | Owner | Risk |
|---|---|---|---|---|
| 1. Families | Normalize `parent_id` and `has_children`, `family()`, strip, card, [ and ] keys | S | Q1 (measure first); light feel | `live` |
| 2. Reading mode | `ReaderView` Scroll and Pages for families and `pool:` queries, positions table, Read in the search row | M | Q4, Q5; heavy feel | `migration` |
| 3. Pool discovery | HTML fetch of the post page, parser, cache table, pool row in the card | M | Q2, Q3 | `network`, `live`, `migration` |
