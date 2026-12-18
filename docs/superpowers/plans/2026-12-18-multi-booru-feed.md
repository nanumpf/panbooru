# Multi-Booru Feed Implementation Plan (Multi-Booru, part 2 of 2)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** One search asks every usable booru at once and shows a single feed without duplicates, with a toggle in the search bar, marks for boorus that failed, and tag names matched per booru.

**Architecture:** A pure `core::FeedMerge` decides which buffered post is placed next and never moves a placed one. An app-side `MultiFeed` per view feeds it: one page stream per booru through `SourceController`, a first-screen deadline, per-booru failure and retry. `ExploreSearch` hands a view to `MultiFeed` when the view's `multi` flag is set, so the gallery, viewer and workspace storage keep reading one post list. Tag matching is a pure `core::tagmatch` plus a backend `TagMatcher` with a stored cache; a matched search holds a booru's posts until its tags are known.

**Tech Stack:** C++20, Qt 6 (Core, Network, Sql, Quick, Test), SQLite, QML.

**Spec:** `docs/superpowers/specs/2026-12-17-multi-booru-design.md` (sections "Search bar", "Which boorus a search uses", "The feed", "One search text, many boorus", "Whole-search actions"). Part 1: `docs/superpowers/plans/2026-12-17-booru-support.md`.

**Scope:** steps 3 and 4 of the spec's build order. Phase A (Tasks 1 to 6) is the feed and ships on its own: tags are sent as typed. Phase B (Tasks 7 to 11) is tag matching. Task 12 checks the real sites and documents.

## Global Constraints

- UI says **Booru**, code and database say `source`. Never use the middle dot character in UI, docs or mockups. No animations: everything appears and changes instantly.
- No status text, hints, footnotes or per-booru chips in the search bar. The only new texts are listed in the tasks.
- Posts already handed to the gallery never move, and nothing is inserted above or between them.
- A booru never returns broader results than asked: an OR group is never flattened, a required tag is never dropped.
- Gelbooru-only use is unchanged: a view with `multi` off takes exactly today's code path and sends exactly today's requests.
- A safe workspace searches Gelbooru only (owner's decision, 18 December 2026). There the layers icon is hidden, and a Multi-Booru view runs with Gelbooru alone.
- Only `DbThread` touches the database. All network access goes through `SafeFetcher`. URLs and keys never reach QML or logs.
- Posts are addressed by post key outside `src/backend/source/`. QML never parses or builds keys.
- Migrations are append-only. The schema is at version 13; this plan adds version 14 only (Task 8). Try it on a copy: `tools/dev/worktree-data <dir>`.
- No test uses the network. Sites are `FakeHttpServer` instances with `GelbooruFetcher::setTestHostOverride`.
- Build and test: `cmake --build --preset dev && ctest --preset dev -R '^<name>$' --output-on-failure`. New `tests/tst_<name>.cpp` files are picked up after `cmake --preset dev`.
- Work in a worktree on branch `multi-booru-feed` off `native`. End commit messages with the session's `Co-Authored-By` line. `clang-format` is not installed on the owner's machine: match the surrounding style by hand.

## Facts this plan relies on

- `SourceController::search(tags, page, ratings, blacklist, booru)` answers `searchFinished(token, ok, posts, total, message, code, fetched)`. Other boorus' replies are checked locally (`boorusearch::requestedPosts`) and report `fetched`, the page size before posts were dropped.
- Post maps carry `id` (the post key), `tags`, `rating`, `score?`, `postedAt?` (ms), `mediaRef`. They do not carry the md5 yet; it only goes to `Backend::postHashes()`.
- A view's result paging (`resultPage`, `resultsFilled`, `resultTags`) is kept per view for the session only. The posts are in the checkpoint.
- `SearchFilters::fromId` / `toId` are post ids of one booru (`filtersOnBooru` drops them on another).
- Other boorus answer one tag per request (`name=`), at most 4 at once per booru, and their API requests are spaced: 8 at once, then one every 250 ms.
- `SourceService::lookupTagsOn` answers a tag of another booru from Gelbooru's cached category without asking, with count -1. That is not proof the tag exists there.
- `autocomplete.php?q=` on the other boorus returns `[{"label":"name (count)","value":"name"}]` without categories. Gelbooru's tag API takes `name_pattern=<text>%`.
- An unknown tag is answered with an empty result, not an error.
- safebooru.org, tbib.org and xbooru.com write General as `q` in XML; such boorus (`BooruProfile::jsonRatings`) cost two requests per page.

## Review Focus

1. **A booru that answers after the deadline with posts newer than those on screen:** its posts go below what is shown; nothing above moves. Task 3.
2. **The same file on two boorus where one copy is blacklisted or outside the rating filter:** left out when the failing copy is known before the tile is placed, kept when it arrives later. Task 3.
3. **A booru failing on its first page, in the middle, and all of them failing:** the feed goes on without it, Retry resumes from its own position, and only all failing is an error. Tasks 3 and 4.
4. **Changing the query, the booru set or the view while replies are out:** a reply of an older feed never lands in the new one. Task 4.
5. **A tag one booru doesn't have:** required marks the booru failed, excluded is left out, an OR group loses only that alternative and fails when none remain. Tasks 7 and 9.

## File structure

| File | Responsibility |
|---|---|
| `src/core/feedmerge.{h,cpp}` (new) | Which post is placed next; duplicates; late, failed and exhausted boorus |
| `src/core/tagmatch.{h,cpp}` (new) | Tag name matching steps 2 to 4; a query rewritten with matches |
| `src/app/multifeed.{h,cpp}` (new) | One view's Multi-Booru feed: requests per booru, deadline, retry, resume |
| `src/backend/source/tagmatcher.{h,cpp}` (new) | Stored matches, lookups, corrections, learning from duplicates |
| `src/app/qml/explore/TagMatchCard.qml` (new) | The hover card of a tag |
| `src/core/navigation`, `src/core/workspace`, `src/app/workspacecontroller` | `multi` and `leftOut` per view |
| `src/app/exploresearch` | Hands Multi-Booru views to `MultiFeed` |
| `src/backend/source/sourceservice`, `boorusearch`, `src/app/sourcecontroller` | md5 and dropped md5s in replies; matched searches |
| `src/app/qml/explore/SearchRow.qml`, `BooruMenu.qml`, `src/app/qml/components/BooruIcon.qml`, `src/app/qml/pages/ExplorePage.qml` | Toggle, menu, failed icons |

---

## Phase A: the feed

### Task 1: Posts carry their md5, replies name what was dropped

**Files:**
- Modify: `src/backend/source/sourceservice.cpp` (`annotate`, `searchOn`), `src/app/sourcecontroller.{h,cpp}`, `src/core/workspace.cpp` (checkpoint post fields, if posts are written field by field)
- Test: `tests/tst_source.cpp`, `tests/tst_sourcecontroller.cpp`, `tests/tst_workspace.cpp`

**Interfaces (produces):**
- Every post map of a search and of `postById` carries `md5` (32 lower-case hex digits) when the booru gave a valid one; absent otherwise.
- `searchOn` on another booru adds `dropped: [md5]` to its data: the md5 of every post `requestedPosts` removed (posts without a valid md5 are not listed). Gelbooru's reply has no `dropped`.
- `SourceController::searchFinished` gains a trailing `const QVariantMap &extra` (`{dropped: [md5]}`; later tasks add keys). Existing connections with fewer arguments keep working.
- `md5`, and the `copies` and `actId` fields of Task 5, survive a checkpoint round trip.

- [ ] **Step 1: Failing tests.** `tst_source`: a Safebooru page of three posts, one with a blacklisted tag: the two kept posts have `md5`, `data.dropped` is the third's md5. A Gelbooru page: posts have `md5`, no `dropped`. `tst_sourcecontroller`: `searchFinished`'s `extra.dropped` carries it. `tst_workspace`: a post with `md5`, `copies` and `actId` reads back equal from a checkpoint.
- [ ] **Step 2: Run** `ctest --preset dev -R '^(source|sourcecontroller|workspace)$'`: the new cases fail.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the same tests, then the whole suite: all pass.
- [ ] **Step 5: Commit** `Source: posts carry their md5`.

### Task 2: A view's Multi-Booru state

**Files:**
- Modify: `src/core/navigation.{h,cpp}`, `src/core/exploresearch.{h,cpp}`, `src/app/workspacecontroller.{h,cpp}`, `src/app/savedsearchescontroller.cpp` and the saved-search backend it calls, `src/app/qml/pages/SavedPage.qml`
- Test: `tests/tst_navigation.cpp`, `tests/tst_exploresearch.cpp` (it also holds the tests of `core/exploresearch.h`), `tests/tst_workspacecontroller.cpp`, `tests/tst_savedsearchescontroller.cpp`

**Interfaces (produces):**

```cpp
// core::ExplorationView
bool multi = false;      ///< JSON `multi: true`, written only when true
QStringList leftOut;     ///< booru ids left out of this view's Multi-Booru search; JSON `leftOut`, written only when not empty

// WorkspaceController (view maps gain `multi` and `leftOut`)
Q_INVOKABLE void setViewMulti(const QString &viewId, bool multi);
Q_INVOKABLE void setViewLeftOut(const QString &viewId, const QStringList &boorus);
signals: void viewMultiChanged(const QString &viewId);   // either setter, when something changed

// core
QVariantMap savedSearchPayload(const QString &query, const SearchFilters &filters,
                               bool multi = false, const QStringList &leftOut = {});
QVariantMap searchScope(const QString &query, const SearchFilters &filters, bool multi = false); // adds `multi: true`
```

Rules:
- Both setters behave like `setViewBooru`: query, filters and posted days stay; posts, viewer post, scroll anchor, progress and result paging go. They start no search. `leftOut` entries are normalized with `core::normalizedBooru`; unknown text is dropped.
- A new view is `multi: false`. `branchTag` copies `multi` and `leftOut` from its view, as it copies `booru`.
- A saved search stores `multi` and `leftOut` next to `booru` and restores them when opened. Old saved searches and old checkpoints load with Multi-Booru off.
- Saved-search matching (`matchSaved`) treats `multi` and `leftOut` as part of the search.

- [ ] **Step 1: Failing tests:** JSON round trip with and without the fields; `viewFromJson` of a view without them; `setViewMulti` clears posts and paging and emits once; `branchTag` copies both; saved search round trip; opening a saved Multi-Booru search gives a `multi` view.
- [ ] **Step 2: Run** them: they fail.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the tests and the whole suite.
- [ ] **Step 5: Commit** `Workspace: a view's Multi-Booru state`.

### Task 3: The merge

**Files:**
- Create: `src/core/feedmerge.h`, `src/core/feedmerge.cpp` (sources are globbed: run `cmake --preset dev` after adding files)
- Test: `tests/tst_feedmerge.cpp`

**Interfaces (produces, namespace `panbooru::core`):**

```cpp
enum class FeedOrder { Newest, Oldest, Turns };
/// "Newest", "Oldest": by upload date. "Highest score", "Random" and anything else: Turns.
FeedOrder feedOrder(const QString &sort);

struct FeedPost {
    QString key;                     ///< post key; its booru is PostKey::parse(key).booru
    QString md5;                     ///< "" when unknown: never a duplicate of anything
    std::optional<qint64> postedAt;  ///< ms
    bool operator==(const FeedPost &) const = default;
};
struct FeedTile {
    QString key;         ///< the key the tile is shown with, for as long as the feed lives
    QStringList copies;  ///< every known copy's key, `key` included, best booru first
    QString actKey;      ///< copies.first(): the copy tags, details, links, notes and saving use
    bool operator==(const FeedTile &) const = default;
};

class FeedMerge {
public:
    enum class State { Waiting, OnTime, Late, Exhausted, Failed };
    /// `boorus`: the participants, best first (the default booru, then Settings order).
    FeedMerge(const QStringList &boorus, FeedOrder order, int pageSize = explorePageSize);
    /// A feed restored from stored posts: `shown` are on screen already, `md5ByKey` their md5s.
    void seed(const QList<FeedTile> &shown, const QHash<QString, QString> &md5ByKey);
    void pageArrived(const QString &booru, const QList<FeedPost> &posts,
                     const QStringList &droppedMd5, bool last);
    void failed(const QString &booru);
    void retry(const QString &booru);   ///< Failed -> Late (it joins when its page arrives)
    void deadlinePassed();
    struct Step {
        QList<FeedTile> placed;   ///< new tiles, in feed order
        QList<FeedTile> updated;  ///< tiles already placed that gained a copy
    };
    Step take();                  ///< everything that can be placed now
    QStringList wanted() const;   ///< boorus holding fewer than `pageSize` posts that can still give more
    State state(const QString &booru) const;
    bool ended() const;           ///< every booru Exhausted or Failed, nothing buffered
    bool allFailed() const;
};
```

Rules (each one is a test):
- **States.** A booru starts `Waiting`. Its first page makes it `OnTime`; `last` or an empty page makes it `Exhausted` once its buffer is empty. `failed` keeps what is buffered and placed.
- **Blocking.** `take` places nothing while a `Waiting` booru exists, or an `OnTime` booru has an empty buffer and can still give more. `Late`, `Exhausted` and `Failed` boorus never block.
- **Deadline.** `deadlinePassed` turns every blocking booru `Late`, but only when some other booru has a post buffered; otherwise it does nothing (the feed waits for the next answer). A `Late` booru becomes `OnTime` when a page of it arrives.
- **Date orders.** `take` places the newest (Oldest: the oldest) head among the buffers, repeatedly, each booru in its own page order. A post without `postedAt` takes the date of the post before it from the same booru. Equal dates: the better booru first, then the smaller key.
- **Turns.** The boorus take turns in `boorus` order, one post each; a booru with nothing to give and no more to come is skipped.
- **Late joiners.** Posts of a booru that arrives late are placed by the same rules from then on: after everything placed, even when newer.
- **Duplicates.** A post whose md5 equals a placed tile's is not placed: it joins that tile's `copies` (re-sorted by booru rank; `actKey` follows) and the tile is reported in `updated`. `key` never changes. When a post is placed, buffered posts of other boorus with the same md5 are taken out of their buffers and become its copies; the tile's `key` is then the best booru's copy.
- **Dropped copies.** A `droppedMd5` removes buffered posts with that md5 and keeps later ones out. A tile already placed is not touched, and a dropped copy never joins `copies`.
- **Repeats.** A key already placed or buffered is ignored.
- **Seed.** Seeded tiles count as placed (their keys and md5s), so pages fetched again add nothing.

- [ ] **Step 1: Write `tests/tst_feedmerge.cpp`** with one test per rule, and these scenarios with exact expected orders:

```cpp
// g = gelbooru, s = safebooru.org; post(key, md5, postedAt)
void newestMergesByDate() {
    FeedMerge m({"gelbooru", "safebooru.org"}, FeedOrder::Newest, 2);
    m.pageArrived("gelbooru", {post("9", "a", 900), post("7", "b", 700)}, {}, false);
    QVERIFY(m.take().placed.isEmpty());                    // safebooru.org still Waiting
    m.pageArrived("safebooru.org", {post("safebooru.org:5", "c", 800)}, {}, true);
    QCOMPARE(keys(m.take().placed), (QStringList{"9", "safebooru.org:5", "7"}));
}
void lateBooruJoinsBelow() {
    FeedMerge m({"gelbooru", "safebooru.org"}, FeedOrder::Newest, 2);
    m.pageArrived("gelbooru", {post("9", "a", 900), post("7", "b", 700)}, {}, true);
    m.deadlinePassed();
    QCOMPARE(keys(m.take().placed), (QStringList{"9", "7"}));
    m.pageArrived("safebooru.org", {post("safebooru.org:5", "c", 950)}, {}, true);
    QCOMPARE(keys(m.take().placed), (QStringList{"safebooru.org:5"}));   // below, although newer
}
void duplicateShowsOnceBestBooruWins() {
    FeedMerge m({"gelbooru", "safebooru.org"}, FeedOrder::Newest, 2);
    m.pageArrived("safebooru.org", {post("safebooru.org:5", "a", 900)}, {}, true);
    m.pageArrived("gelbooru", {post("9", "a", 800)}, {}, true);
    const auto placed = m.take().placed;
    QCOMPARE(placed.size(), 1);
    QCOMPARE(placed.first().key, QString("9"));
    QCOMPARE(placed.first().copies, (QStringList{"9", "safebooru.org:5"}));
}
void betterCopyArrivingLaterKeepsTheTile() {
    FeedMerge m({"gelbooru", "safebooru.org"}, FeedOrder::Newest, 2);
    m.pageArrived("safebooru.org", {post("safebooru.org:5", "a", 900)}, {}, true);
    m.deadlinePassed();
    QCOMPARE(keys(m.take().placed), (QStringList{"safebooru.org:5"}));
    m.pageArrived("gelbooru", {post("9", "a", 800)}, {}, true);
    const auto step = m.take();
    QVERIFY(step.placed.isEmpty());
    QCOMPARE(step.updated.first().key, QString("safebooru.org:5"));
    QCOMPARE(step.updated.first().actKey, QString("9"));
}
void droppedCopyLeavesThePostOut();        // dropped before placing: nothing placed; after: tile stays
void deadlineWithoutPostsWaits();          // no buffered post anywhere: deadlinePassed changes nothing
void turnsAlternate();                     // g1 s1 g2 s2, then the rest of the longer one
void failedBooruDoesNotBlockAndRetryRejoins();
void allFailed();
void endedWhenAllExhausted();
void seedKeepsRefetchedPostsOut();
```

- [ ] **Step 2: Run** `ctest --preset dev -R '^feedmerge$'`: fails to build.
- [ ] **Step 3: Implement `FeedMerge`.** One struct per booru (state, `std::deque<FeedPost>`, last date, the turn pointer is the merge's). Keep md5 to tile index and the excluded md5 set in hashes.
- [ ] **Step 4: Run** it: passes.
- [ ] **Step 5: Commit** `Core: the Multi-Booru merge`.

### Task 4: The feed of a view

**Files:**
- Create: `src/app/multifeed.h`, `src/app/multifeed.cpp`
- Modify: `src/app/exploresearch.{h,cpp}`
- Test: `tests/tst_multifeed.cpp`, `tests/tst_exploresearch.cpp`

**Interfaces:**
- Consumes: Task 1 (`md5`, `extra.dropped`), Task 2 (`multi`, `leftOut`), Task 3 (`FeedMerge`).
- Produces:

```cpp
class MultiFeed : public QObject {
    Q_OBJECT
public:
    struct Config {
        QString query;                       ///< the view's visible query
        panbooru::core::SearchFilters filters;
        panbooru::core::BlacklistList blacklist;   ///< the list the view was applied with
        QStringList boorus;                  ///< participants, best first
        QVariantList shown;                  ///< stored posts when the feed is restored, else empty
    };
    MultiFeed(SourceController *source, const Config &config, QObject *parent = nullptr);
    void start();                            ///< first pages of every booru
    void more();                             ///< the gallery wants more posts
    void retry(const QString &booru);
    void cancel();                           ///< nothing is emitted afterwards
    /// [{id, state: "loading" | "ok" | "failed" | "ended", code, count}]: `count` is the site's
    /// total for this search, -1 when it gave none.
    QVariantList booruStates() const;
    bool firstScreenDone() const;
    bool ended() const;
    static constexpr int kFirstScreenWaitMs = 300;
signals:
    void placed(const QVariantList &posts);   ///< new posts, in feed order
    void updated(const QVariantList &posts);  ///< shown posts that gained a copy (same `id`)
    void changed();                           ///< booruStates, firstScreenDone or ended changed
    void failedAll(const QString &code);      ///< every booru failed: the code of the best booru
};

// ExploreSearch
Q_PROPERTY(QVariantList booruStates READ booruStates NOTIFY booruStatesChanged)  // [] for a single-booru view
Q_INVOKABLE void retryBooru(const QString &booru);
```

Rules:
- **Participants.** `ExploreSearch` builds `Config::boorus` when a search starts: the default booru first, then `BoorusController.usable` in order, without the view's `leftOut`. A booru enabled later joins on the next search. If none is left, the search fails with BOORU_UNAVAILABLE.
- **Per booru.** Tags are `upstreamQuery(query, filtersOnBooru(filters, booru))`. Posted days are resolved per booru through the existing window lookup (`resolveWindow`); a failed lookup fails that booru. Pages are asked with `SourceController::search(..., booru)`, one at a time per booru, at least `explorePageGapMs` apart, the next page as soon as `FeedMerge::wanted()` names the booru.
- **Posts.** A reply's posts are kept by key; `FeedMerge` gets `{key, md5, postedAt}`. A placed tile's post map is the map of `actKey`'s copy with `id` set to the tile's `key`, plus `actId` (when it differs from `id`) and `copies: [{id, booru}]` (when there is more than one). `updated` carries the same shape.
- **First screen.** A timer of `kFirstScreenWaitMs` starts with the first reply that has posts and calls `deadlinePassed()`. `more()` restarts it when `take()` placed nothing, so a slow later page of one booru does not hold up the others.
- **Failure.** A reply with `ok == false` fails that booru with its code. BOORU_UNSUPPORTED and BOORU_UNAVAILABLE are failures like any other here. `retry` asks that booru's failed page again.
- **Totals.** `ExploreSearch::total` is -1 for a Multi-Booru view, `rememberTotal` is not called, and the hidden-by-blacklist count is not asked (`blacklistIndicator().hidden` stays -1).
- **In `ExploreSearch`.** `restart`, `load`, `loadMore`, `retry`, `cancel`, `adopt` and `viewBooruChanged` go to the view's `MultiFeed` when the view is `multi`; single-booru views keep today's path untouched. One `MultiFeed` per view is kept for the session, so switching views and back continues exactly. `viewMultiChanged` drops the view's feed and empties the list, like `viewBooruChanged`. `loading` is true until `firstScreenDone`; `exhausted` is `ended`; `error` is set only by `failedAll` ("No booru answered" for transient codes, the booru's own message when a single booru took part). `settledKey` is set at the first screen.
- **Restored view.** After an app start a Multi-Booru view has posts but no feed. `adopt` shows the posts; the first `loadMore` builds a feed with `Config::shown`, seeds the merge, and starts every booru at page `count of shown posts whose key is that booru's / 20`. Its posts then join by the late rule.
- **Stale replies.** Every request carries the feed's generation; `cancel`, a new search, or the feed's destruction makes older replies do nothing.

- [ ] **Step 1: Write `tests/tst_multifeed.cpp`** against two fake sites (helpers as in `tests/tst_exploresearch.cpp`): merged order by date; a site that answers after 600 ms joins below; a site answering HTTP 500 is `failed` while the other's posts show, and `retry` brings its posts; both failing emits `failedAll`; duplicates show once with `copies`; a blacklisted copy on one site leaves the post out; `cancel` then a late reply emits nothing; dated search asks each site's window; `booruStates` counts.
- [ ] **Step 2: Add to `tests/tst_exploresearch.cpp`:** a `multi` view goes through the feed and stores posts in the workspace; a single-booru view sends exactly the requests it sent before (compare the fake server's request list with the existing expectation); switching views and back continues without refetching page 0; `setViewLeftOut` empties the list; a restored view continues without repeating a post.
- [ ] **Step 3: Run** `ctest --preset dev -R '^(multifeed|exploresearch)$'`: the new cases fail.
- [ ] **Step 4: Implement `MultiFeed`, then the delegation in `ExploreSearch`.**
- [ ] **Step 5: Run** both tests and the whole suite, then `ctest --preset asan -R '^(multifeed|exploresearch|feedmerge)$'`.
- [ ] **Step 6: Commit** `Explore: the Multi-Booru feed`.

### Task 5: The copy a tile acts on

**Files:**
- Modify: the QML and controllers that take a post's id for a backend action. Find them with `grep -rn "\.id\b" src/app/qml/explore src/app/qml/viewer src/app/qml/pages/ExplorePage.qml` and follow each use that reaches `FavoritesController`, `AlbumMembershipController`, `QuickAlbum`, `SourceController.post`, notes, the tag panel, the post link, a single download, or drag-and-drop.
- Test: `tests/tst_viewersupport.cpp`, `tests/tst_boorumenu.cpp` (its QML harness, for the gallery actions and the details), `tests/tst_exploresearch.cpp`

**Interfaces:**
- Consumes: Task 4 (`actId`, `copies` on post maps).
- Produces: `Q_INVOKABLE QString ViewerSupport::actId(const QVariantMap &post) const` (the existing QML singleton `ViewerSupport`), returning the post's `actId`, else its `id`. Identity (selection, progress, the open viewer post, scroll anchor, `indexOf`) keeps using `post.id`. Every action that reads or writes the post on a booru uses `actId(post)`: saving and removing, album membership, notes, tags and details, the post page link, a single download.
- The post details list the other copies: one link per entry of `copies` other than the acted one, labelled with the booru's name (`BoorusController.entry(booru).name`), opening `core::postPageUrl` of that copy through the existing "open post page" path.

- [ ] **Step 1: Failing tests:** favoriting a tile whose `actId` differs saves the `actId` post; the "is saved" mark of such a tile follows the saved state of `actId`; the details list one link per other copy; a tile without `actId` behaves as before.
- [ ] **Step 2: Run** them: they fail.
- [ ] **Step 3: Implement.** Keep the change mechanical: one helper, one call per action site. Do not rename `id`.
- [ ] **Step 4: Run** the tests, the whole suite and `tools/dev/reload` (exit 0, no QML warnings in `build/dev/dev-reload/app.log`).
- [ ] **Step 5: Commit** `Explore: a tile acts on its best copy`.

### Task 6: Toggle, menu and failed boorus

**Files:**
- Modify: `src/app/qml/explore/SearchRow.qml`, `src/app/qml/explore/BooruMenu.qml`, `src/app/qml/components/BooruIcon.qml`, `src/app/qml/pages/ExplorePage.qml`, `src/app/qml/explore/FiltersSheet.qml` (compact layout's Booru row), `src/app/qml/sidebar/Sidebar.qml`, `src/app/qml/explore/Gallery.qml`
- Test: `tests/tst_boorumenu.cpp` (it holds the search row's QML tests too)

**Interfaces:**
- Consumes: `Workspace.setViewMulti`, `Workspace.setViewLeftOut`, view map `multi` / `leftOut`, `ExploreSearch.booruStates`, `ExploreSearch.retryBooru`.
- Produces (QML):

```qml
// BooruIcon
property bool failed: false   // grey image or tile, one red diagonal slash with a clear gap around it

// BooruMenu
property bool multi: false
property var leftOut: []        // booru ids
property var states: []         // ExploreSearch.booruStates
signal multiToggled(bool on)
signal leftOutToggled(string id, bool leftOut)
signal retried(string id)

// SearchRow
property bool multi: false
property var booruStates: []
signal multiToggled(bool on)
```

Rules:
- **Layers icon.** A click toggles Multi-Booru for the view and searches at once. A right-click, or press and hold on touch, opens the menu. Its tooltip is "Multi-Booru (right-click for boorus)". It is drawn active while Multi-Booru is on. It stays hidden while fewer than two boorus are usable.
- **Field's left.** Multi-Booru on: no booru icon or name there. Off: as today.
- **Failed boorus.** One `BooruIcon { failed: true }` per booru whose state is `failed`, in `boorus` order, to the left of the layers icon, so the layers icon never moves. A booru left out, or one that found nothing, is not shown. A click opens the menu.
- **Menu.** First row: a switch labelled "Multi-Booru". A separator. Then one row per usable booru.
  - Off: the rows are a single choice, as today.
  - On: each row has a check mark (ticked unless left out). A click toggles it and searches again. At the row's right: the booru's result count (`count`, formatted with the app's number formatter; nothing while -1 or loading), or for a failed booru the slashed icon and a "Retry" button.
- **Switch control.** Use the app's existing switch without its knob animation in this menu (the owner wants no animations).
- **Suggestions and tag colours** of a Multi-Booru view come from the default booru (`BoorusController.defaultBooru`).
- **Whole-search actions** are not offered in a Multi-Booru view: the sidebar's "Download all…", adding a whole search to an album or favorites, and the gallery's "select the whole search". Selecting loaded posts works as usual.
- **Empty states.** Every booru failed: the normal error state. All found nothing: the normal "No results".

- [ ] **Step 1: Failing QML tests:** click toggles and emits `multiToggled`; right-click opens the menu; menu rows show checks, counts and Retry by state; failed icons appear left of the layers icon in order and the layers icon's x does not change; the chip is hidden while `multi`; whole-search entries are absent in a `multi` view; with `multi` off the row's children are what they were (reuse the existing assertions).
- [ ] **Step 2: Run** them: they fail.
- [ ] **Step 3: Implement.** Wire in `ExplorePage.qml`: `multiToggled` calls `Workspace.setViewMulti` then the page's `restartSearch`; `leftOutToggled` calls `setViewLeftOut` then `restartSearch`; `retried` calls `results.retryBooru`.
- [ ] **Step 4: Run** the tests, the whole suite and `tools/dev/reload`.
- [ ] **Step 5: Commit** `Explore: Multi-Booru toggle, menu and failed boorus`.

---

## Phase B: tag matching

### Task 7: Matching rules

**Files:**
- Create: `src/core/tagmatch.h`, `src/core/tagmatch.cpp`
- Test: `tests/tst_tagmatch.cpp`

**Interfaces (produces, namespace `panbooru::core`):**

```cpp
/// Lower case, without spaces, underscores and hyphens.
QString foldTagName(const QString &name);
/// "saber_(fate)" -> "saber"; a name without a trailing `_(...)` unchanged.
QString withoutQualifier(const QString &name);

struct TagCandidate { QString name; QString category; qint64 count = -1; };
struct TagMatch {
    enum class How { User, Same, Folded, Qualifier, Learned, Missing } how = How::Missing;
    QString name;   ///< the booru's tag; empty when Missing
    bool operator==(const TagMatch &) const = default;
};
/// Steps 2 to 4 of the spec, first match wins. `sameExists`: the booru has posts for `typed`.
TagMatch pickTagMatch(const QString &typed, const QString &typedCategory, bool sameExists,
                      const QList<TagCandidate> &candidates);

/// The plain tags of a query that need a match, without repeats: with or without `-`, inside OR
/// groups too. Not metatags (`rating:`, `sort:`, `id:`...), not wildcards.
QStringList matchableTags(const QString &query);

struct MatchedQuery {
    enum class Kind { Ok, MissingRequired, Broken } kind = Kind::Ok;
    QString query;                    ///< the query with each tag replaced (Gelbooru syntax still)
    QStringList missing;              ///< MissingRequired: the tags that have no match
    QHash<QString, QString> used;     ///< typed tag -> the booru's tag ("" when left out)
};
/// A tag absent from `matches` is kept as typed.
MatchedQuery applyTagMatches(const QString &query, const QHash<QString, TagMatch> &matches);
```

Rules:
- Step 2: `sameExists` gives `Same` with the typed name.
- Step 3: candidates whose `foldTagName` equals the typed one's. One gives `Folded`. Several give the one with the most posts (builder's call: they are spellings of one tag).
- Step 4: candidates, other than the typed name, whose `withoutQualifier` equals the typed one's. Among those with `category == typedCategory` (a known category, not "" or "unknown"): exactly one gives `Qualifier`; none or several give `Missing`.
- `applyTagMatches`: a required tag that is `Missing` gives `MissingRequired`. An excluded one is left out. In an OR group missing alternatives are left out, a group left with one alternative becomes that plain tag, and a group with none gives `MissingRequired` naming all its alternatives. Broken syntax gives `Broken`. Everything else is kept as typed, in order.

- [ ] **Step 1: Write `tests/tst_tagmatch.cpp`:** data-driven cases for each function, including `re:zero` and `re_zero` (folded), `saber` with `saber_(fate)` and `saber_(weapon)` (same category twice: Missing; one in category: Qualifier), `-missing_tag` left out, `{a ~ missing}` becoming `a`, `{missing1 ~ missing2}` failing, `rating:general` and `sort:score` untouched, `blue_*` untouched.
- [ ] **Step 2: Run** `ctest --preset dev -R '^tagmatch$'`: fails to build.
- [ ] **Step 3: Implement,** reusing the query parser of `src/core/booruquery.cpp` (move its item parser into a shared internal header if needed; `translateQuery`'s tests must stay green).
- [ ] **Step 4: Run** `ctest --preset dev -R '^(tagmatch|booruquery)$'`: pass.
- [ ] **Step 5: Commit** `Core: tag name matching`.

### Task 8: Stored matches and lookups

**Files:**
- Create: `src/backend/source/tagmatcher.h`, `src/backend/source/tagmatcher.cpp`
- Modify: `src/store/migrations.cpp` (version 14), `src/backend/source/sourceservice.{h,cpp}`, `src/backend/source/sourcetags.cpp`
- Test: `tests/tst_tagmatcher.cpp`, `tests/tst_store.cpp` (migrations), `tests/tst_source.cpp`

**Interfaces (produces):**

```sql
-- version 14
CREATE TABLE tag_matches (
	source text not null,          -- booru id
	name text not null,            -- the typed tag
	match text,                    -- the booru's tag; NULL: missing
	how text not null,             -- 'user' | 'same' | 'folded' | 'qualifier' | 'learned' | 'missing'
	checked_at integer not null,
	primary key (source, name)
);
CREATE TABLE tag_evidence (
	source text not null, name text not null,
	candidate text not null,       -- '' holds the number of shared posts seen for (source, name)
	posts integer not null,
	primary key (source, name, candidate)
);
CREATE TABLE tag_evidence_posts (source text not null, md5 text not null, primary key (source, md5));
```

```cpp
// SourceService
/// The tag as `booru` itself knows it: always from a row of that booru with a known count (at
/// most 24 h old) or a `name=` request; never Gelbooru's category for another booru. nullopt:
/// the booru has no such tag. `ok` false: it could not be asked.
void tagOn(const QString &booru, const QString &name, QObject *context,
           std::function<void(bool ok, std::optional<gelbooru::Tag>)> done);
/// Names starting with `prefix` (autocomplete.php; Gelbooru: `name_pattern=<prefix>%`, limit 20).
void tagCandidatesOn(const QString &booru, const QString &prefix, QObject *context,
                     std::function<void(bool ok, QStringList names)> done);
TagMatcher &tagMatcher();

class TagMatcher : public QObject {
public:
    using Matches = QHash<QString, core::TagMatch>;
    static constexpr qint64 kMatchTtlMs = 7LL * 24 * 60 * 60 * 1000;
    static constexpr qint64 kMissTtlMs = 24LL * 60 * 60 * 1000;
    /// Stored, fresh matches only; nothing is asked. `unknown`: the names without one.
    void cached(const QString &booru, const QStringList &names, QObject *context,
                std::function<void(Matches known, QStringList unknown)> done);
    /// `cached`, then a lookup of each unknown name; the results are stored. `ok` false when
    /// the booru could not be asked (nothing is stored for those names).
    void resolve(const QString &booru, const QStringList &names, QObject *context,
                 std::function<void(bool ok, Matches matches)> done);
    /// The user's correction, never stale; an empty `match` removes it.
    void setUserMatch(const QString &booru, const QString &name, const QString &match, Reply reply);
};
```

Rules:
- A `user` row always wins and never goes stale. `missing` rows are fresh for `kMissTtlMs`, the others for `kMatchTtlMs`. A `learned` row is replaced only by a `user` row or by a lookup that finds `same`.
- Lookup of one name on one booru: `tagOn(booru, name)`; found with a count above 0 gives `Same`. Otherwise `tagCandidatesOn(booru, withoutQualifier(name))`, keep the names that are fold-equal or qualifier-equal to `name` (at most 5, most posts first when the count is in the label), ask `tagOn` for each to get category and count, then `core::pickTagMatch`. The typed tag's category comes from Gelbooru's tag cache (`lookupTags`); "unknown" when Gelbooru can't be asked.
- Lookups of the same booru and name join one another. All requests go through the existing single-tag queue (4 at once per booru).
- A booru that is not usable is not asked: `ok` false.

- [ ] **Step 1: Failing tests.** `tst_store`: version 14 creates the three tables on a version 13 database and leaves the rest untouched. `tst_tagmatcher` (fake site with `name=` and `autocomplete.php`): same name found, one request; folded name found; qualifier with one category match; two candidates in the category give Missing; a miss is stored and not asked again within 24 h; a user match wins over everything and survives `resolve`; two `resolve` calls for one name send one lookup; an unusable booru answers `ok == false` and stores nothing. `tst_source`: `tagOn` asks `name=` although Gelbooru's cache has the category.
- [ ] **Step 2: Run** them: they fail.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the tests and the whole suite.
- [ ] **Step 5: Try the migration on a copy** (`tools/dev/worktree-data <dir>`, then `PANBOORU_DATA_DIR=<dir> tools/dev/reload`): the app starts, `library.v13-backup.sqlite` is written, the three tables exist. Delete the copy.
- [ ] **Step 6: Commit** `Source: stored tag matches`.

### Task 9: Searches with matched tags

**Files:**
- Modify: `src/backend/source/sourceservice.{h,cpp}`, `src/backend/source/boorusearch.{h,cpp}`, `src/app/sourcecontroller.{h,cpp}`, `src/app/multifeed.cpp`
- Test: `tests/tst_source.cpp`, `tests/tst_boorusearch.cpp`, `tests/tst_multifeed.cpp`

**Interfaces:**
- Consumes: Tasks 7 and 8.
- Produces:

```cpp
// SourceService
/// `searchOn` with the query's tags matched for `booru` first (TagMatcher). Data gains
/// `tagsUsed: {typed: used}` ("" for a tag left out). A required tag without a match answers
/// BOORU_MISSING_TAG ("<Booru> has no tag <tag>") with `extra.missing: [tag]` and
/// `extra.tagsUsed`; nothing broader is ever searched.
void searchMatchedOn(const QString &booru, const QString &query, const QStringList &ratings,
                     qint64 page, const std::optional<core::BlacklistList> &blacklist, Reply reply);

// SourceController: same signal as `search`; `extra` gains `tagsUsed` and `missing`
Q_INVOKABLE int searchMatched(const QString &query, int page, const QVariant &ratings,
                              const panbooru::core::BlacklistList &blacklist, const QString &booru);
```

Rules:
- **Known tags.** `TagMatcher::cached` first. No unknown names: `applyTagMatches`, then `searchOn` with the matched query. No extra request.
- **Unknown tags.** The search goes out at once with the known matches applied and the unknown names as typed, while `TagMatcher::resolve` runs for the unknown ones. The reply is held until both are back. If the matched query then equals the one sent, the held answer is the reply. Otherwise the booru is searched again with the matched query and the first answer is dropped; or BOORU_MISSING_TAG is answered. If `resolve` could not ask, the held answer is the reply and nothing is stored.
- **Blacklist.** Its tags are matched from the cache only: a term whose tag is `Missing` is not sent; an unknown one is sent as typed and looked up in the background for next time (the reply does not wait). `boorusearch::requestedPosts` checks each excluded tag under the typed name and under its match.
- **Who is matched.** `MultiFeed` uses `searchMatched` for every participant except the default booru, whose names the user typed. A single-booru view keeps `search`.

- [ ] **Step 1: Failing tests.** `tst_source`: all tags cached sends one request with the matched tags; an unknown tag sends the typed search and the lookup, then a second search with the match, and replies once with the second page; an unknown tag that resolves to the same name replies with the first answer and sends no second search; a missing required tag answers BOORU_MISSING_TAG and its `missing`; a missing excluded tag is left out; `{a ~ missing}` searches `a`. `tst_boorusearch`: a post with the matched name of a blacklisted tag is dropped. `tst_multifeed`: the default booru is asked as typed, the other with matches; a booru answering BOORU_MISSING_TAG is `failed` with that code.
- [ ] **Step 2: Run** them: they fail.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the tests and the whole suite, then `ctest --preset asan -R '^(source|multifeed|tagmatcher)$'`.
- [ ] **Step 5: Commit** `Source: searches with matched tags`.

### Task 10: The tag's hover card

**Files:**
- Create: `src/app/qml/explore/TagMatchCard.qml`
- Modify: `src/app/exploresearch.{h,cpp}`, `src/app/multifeed.{h,cpp}`, `src/app/sourcecontroller.{h,cpp}`, `src/app/qml/explore/SearchRow.qml`, `src/app/qml/pages/ExplorePage.qml`
- Test: `tests/tst_multifeed.cpp`, `tests/tst_boorumenu.cpp` (the card's QML tests)

**Interfaces (produces):**

```cpp
// ExploreSearch
/// For the active Multi-Booru view: {typedTag: [{booru, name, icon, used, state}]}, one entry per
/// participant in order. `state`: "same" | "translated" | "missing" | "unknown" (not answered yet).
Q_PROPERTY(QVariantMap tagMatches READ tagMatches NOTIFY tagMatchesChanged)
// SourceController
Q_INVOKABLE void setTagMatch(const QString &booru, const QString &name, const QString &match); // tagMatchSaved(ok)
```

```qml
// TagMatchCard (a Popover without animation)
property string tag
property var rows: []          // tagMatches[tag]
signal edited(string booru, string match)
```

Rules:
- The card opens when the pointer rests on a plain tag of the query field in a Multi-Booru view, anchored below that tag, and closes when the pointer leaves the tag and the card. Find the tag under the pointer with the input's `positionAt` and the token ranges the highlighter already computes. No card for metatags, wildcards or single-booru views.
- One row per booru: icon, then the tag it used. Same as typed: muted text. Translated: highlighted text. Missing: a dash. Not answered yet: empty.
- A click on a row turns its text into a field holding the used tag. Enter saves it with `setTagMatch` and runs the view's search again; an empty field removes the correction. Escape cancels. The default booru's row is not editable.

- [ ] **Step 1: Failing tests:** `tagMatches` after a feed's first replies (same, translated, missing per booru); the card's rows by state; editing emits `edited` and the stored match is used by the next search; no card on `rating:general`.
- [ ] **Step 2: Run** them: they fail.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the tests, the whole suite and `tools/dev/reload`.
- [ ] **Step 5: Commit** `Explore: a tag's boorus on hover`.

### Task 11: Learning from duplicates

**Files:**
- Modify: `src/backend/source/tagmatcher.{h,cpp}`, `src/app/sourcecontroller.{h,cpp}`, `src/app/multifeed.cpp`
- Test: `tests/tst_tagmatcher.cpp`, `tests/tst_multifeed.cpp`

**Interfaces (produces):**

```cpp
// TagMatcher
struct Copy { QString booru; QString md5; QStringList tags; };
static constexpr int kLearnPosts = 20;        ///< shared posts needed
static constexpr double kLearnAgreement = 0.9;
/// One file seen on several boorus. `reference` is the copy whose names the user types (the
/// default booru's). Sends no request.
void learn(const Copy &reference, const QList<Copy> &others);
// SourceController
Q_INVOKABLE void learnFromCopies(const QVariantMap &reference, const QVariantList &others); // {booru, md5, tags}
```

Rules:
- `MultiFeed` calls `learnFromCopies` once per tile that has a copy on the default booru and at least one other, when it is placed or gains the copy.
- For each other copy on booru B, once per `(B, md5)` (`tag_evidence_posts`): for each reference tag T whose stored match on B is `missing`, add 1 to `tag_evidence(B, T, '')`, and add 1 to `tag_evidence(B, T, U)` for each tag U of B's copy that the reference copy does not have.
- After counting, for each such T with at least `kLearnPosts` shared posts: if exactly one candidate U has `posts >= kLearnAgreement * shared`, store `tag_matches(B, T, U, 'learned')`. Several or none: nothing.
- Tags that are not `missing` on B gather no evidence, so the tables stay small.

- [ ] **Step 1: Failing tests:** 19 shared posts learn nothing, the 20th learns; 17 of 20 agreeing learns nothing, 18 of 20 learns; two candidates at 90 percent learn nothing; the same md5 twice counts once; a learned match is used by `cached`; a `user` row is not overwritten; no request is sent (the fake site's request list stays empty).
- [ ] **Step 2: Run** them: they fail.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the tests and the whole suite.
- [ ] **Step 5: Commit** `Source: tag matches learned from duplicates`.

---

### Task 12: Check the real sites and document

**Files:**
- Modify: `docs/superpowers/specs/2026-12-17-multi-booru-design.md` (status, anything measured differently), `docs/features/README.md`, `docs/NATIVE-PLAN.md`, `AGENTS.md` (invariants below), `docs/features/search-downloads.md` (whole-search actions in a Multi-Booru view)

- [ ] **Step 1: Whole suite, sanitizers, benchmarks.** `ctest --preset dev`, `cmake --preset asan && cmake --build --preset asan && ctest --preset asan`, `ctest --preset bench`: all pass, budgets held.
- [ ] **Step 2: Live check with a throwaway test** (not committed, as in part 1): a Multi-Booru search of one common tag on Gelbooru, safebooru.org and tbib.org returns a merged first screen; a tag that exists under another spelling on one site is matched; no site answers 404 for the burst. Keep requests few: the sites limit bursts.
- [ ] **Step 3: Tune `MultiFeed::kFirstScreenWaitMs`** only if the live check shows the first screen regularly missing a booru that answers within half a second; record the number chosen and why in the spec.
- [ ] **Step 4: Add the invariants to `AGENTS.md`:**
  - A post placed in a feed never moves, and its tile keeps the key it was first shown with.
  - A Multi-Booru search never sends a broader query than typed: a booru that lacks a required tag fails for that search.
  - Tag matches are stored per booru; a user's correction is never overwritten by a lookup.
- [ ] **Step 5: Tell the owner what only the running app can show:** the toggle and the menu; a failed booru's slashed icon (switch a booru's key to a wrong one); posts not jumping when a slow booru joins; a duplicate showing once with its other boorus in the details; the hover card and a correction; Gelbooru-only views unchanged.
- [ ] **Step 6: Commit** `Docs: Multi-Booru search`.

## Decisions taken in this plan (the spec left them to the builder)

- The merge lives in `src/core`, the per-view feed in `src/app` next to `ExploreSearch`, because paging and the per-view post list already live there.
- A later page that is slow is treated like a slow first page: after 300 ms without anything placeable the slow booru counts as late.
- A restored view continues by the late rule, since buffered positions are kept for the session only.
- A tile's acted copy is a field of the post (`actId`); `id` stays the tile's identity.
- Several spellings that fold to the same name: the one with the most posts.
- Learning gathers evidence only for tags stored as missing on a booru, and counts each file once per booru.
- The default booru is asked as typed and is never matched.
