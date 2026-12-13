# Safe mode: hide explicit tag suggestions Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** In a safe workspace, Explore autocomplete leaves out tags that are mostly explicit, judged by each tag's General post count from Gelbooru, cached in the library and warmed in the background.

**Architecture:** Pure rules in `src/core/safemode` (when a tag is shown, when a stored check is fresh, which names can be searched literally). A new `TagSafety` object owned by `SourceService` checks tags (`<tag> rating:general` post count), caches results in a new `tag_safety` table, filters `autocomplete` replies in safe mode, and runs a paced warm-up over Gelbooru's top tags.

**Tech Stack:** Qt 6 / C++20, QtSql via `DbThread`, Qt Test with `FakeHttpServer`; Kotlin only to copy the migration into `compose/`.

**Spec:** `docs/superpowers/specs/2026-12-13-safe-mode-tag-suggestions-design.md`

## Global Constraints

- Only in a safe workspace (`Backend::safeMode()`); otherwise no check requests at all and `autocomplete` replies unchanged.
- Hidden when General count is 0 or General / total < 10%.
- Stored check is reused until current total differs from stored total by more than 20%, or it is older than 90 days.
- Autocomplete reply waits for checks at most 1.5 s; unchecked or failed tags are left out (fail closed). `count` in the reply is the General count.
- Warm-up: up to 20,000 tags (200 pages of 100, `orderby=count`), about one request per second, yields to user checks, pauses while the fetcher reports rate limiting, resumes from stored progress, never reruns once done.
- All SQL on `DbThread`; all requests via `GelbooruClient` (`SafeFetcher`). Never log the API key or user id.
- No QML change. Formatting per `.clang-format`; dev preset builds with `-Werror`.

## Review Focus

1. Tag names that are query syntax (`-_-`, `~`, `*_(cosplay)`, `{`): a check would count the wrong thing; they must be hidden without a request (Task 1 rows, Task 3 test `syntaxTagHiddenWithoutRequest`).
2. A newer keystroke while checks are pending: the older reply must still finish and must not leak tags; the in-flight check for the same tag is shared, not sent twice (Task 3 test `sameTagCheckedOnce`).
3. Safe mode switched off mid-warm-up or credentials removed: warm-up stops sending (Task 4 test `warmupStopsWhenNotSafe`).
4. Existing safe-mode tests that count requests to a fake server: the warm-up must not fire inside them (initial delay 10 s, credentials required; Task 4 step runs the whole suite).
5. General count larger than the autocomplete total (counts drift): shown, share treated as ≥ 100% (Task 1 row `generalAboveTotal`).

---

### Task 1: Core rules

**Files:**
- Modify: `src/core/safemode.h`, `src/core/safemode.cpp`
- Test: `tests/tst_safemode.cpp`

**Interfaces:**
- Produces (namespace `panbooru::core`):
  - `bool isLiteralSearchTag(QStringView name)` — false when empty, starts with `-` or `~`, or contains `*`, `{`, `}` or whitespace.
  - `bool isTagShownInSafeMode(qint64 generalCount, qint64 total)` — false when `generalCount <= 0`; true when `total <= 0` or `generalCount * 10 >= total`.
  - `bool isTagCheckFresh(qint64 storedTotal, qint64 currentTotal, qint64 checkedAtMs, qint64 nowMs)` — false when `nowMs - checkedAtMs > 90 days`, or `qAbs(currentTotal - storedTotal) * 5 > storedTotal` (so stored 0 with current > 0 is stale), else true.
  - `inline constexpr qint64 kTagCheckMaxAgeMs = 90LL * 24 * 60 * 60 * 1000;`

- [ ] **Step 1: Write failing data-driven tests** in `tst_safemode.cpp`: `isLiteralSearchTag_data` rows `hat`→true, `kumi_(vtuber)`→true, `re:zero`→true, `-_-`→false, `~`→false, `*_(cosplay)`→false, `{`→false, `a b`→false, empty→false. `isTagShownInSafeMode_data` rows (general, total, shown): `zero` (0,100,false), `fivePercent` (5,100,false), `tenPercent` (10,100,true), `half` (50,100,true), `generalAboveTotal` (120,100,true), `zeroTotal` (3,0,true). `isTagCheckFresh_data` rows (stored, current, ageMs, fresh): `same` (1000,1000,0,true), `plus20` (1000,1200,0,true), `plus21` (1000,1210,0,false), `minus21` (1000,790,0,false), `storedZero` (0,5,0,false), `bothZero` (0,0,0,true), `old` (1000,1000,kTagCheckMaxAgeMs+1,false), `edgeAge` (1000,1000,kTagCheckMaxAgeMs,true).
- [ ] **Step 2: Run** `cmake --build --preset dev && ctest --preset dev -R tst_safemode` — expected: build FAIL (functions undefined).
- [ ] **Step 3: Implement** the three functions and the constant; doc comments say "Native behaviour (docs/superpowers/specs/2026-12-13-safe-mode-tag-suggestions-design.md)".
- [ ] **Step 4: Run** `ctest --preset dev -R tst_safemode` — expected: PASS.
- [ ] **Step 5: Commit** `git commit -m "Core: tag rules for safe-mode suggestions" -- src/core/safemode.h src/core/safemode.cpp tests/tst_safemode.cpp`

### Task 2: Migration v10 (and its Compose copy)

**Files:**
- Modify: `src/store/migrations.cpp`, `compose/store/src/main/kotlin/org/panbooru/store/Migrations.kt`, `compose/store/src/test/kotlin/org/panbooru/store/MigrationsTest.kt`
- Test: `tests/tst_store.cpp` (already asserts `latestVersion()`; add the table check)

**Interfaces:**
- Produces the schema later tasks use, exactly:

```sql
CREATE TABLE tag_safety (
	source text not null,
	name text not null,
	general_count integer not null,
	total integer not null,
	checked_at integer not null,
	primary key (source, name)
);
CREATE TABLE tag_safety_warmup (
	source text primary key,
	next_page integer not null,
	done integer not null default 0
);
```

- [ ] **Step 1: Write a failing test** in `tst_store.cpp`, `tagSafetyTables`: on a freshly opened store, `insert into tag_safety values ('gelbooru','hat',10,100,1)` and `insert into tag_safety_warmup (source, next_page) values ('gelbooru', 0)` succeed, and `latestVersion() == 10`.
- [ ] **Step 2: Run** `ctest --preset dev -R tst_store` — expected: FAIL (no such table).
- [ ] **Step 3: Add `kV10`** with the SQL above (comment line `// v10: safe-mode tag checks (docs/superpowers/specs/2026-12-13-safe-mode-tag-suggestions-design.md).`) and `{10, QString::fromUtf8(kV10)}`. Copy it byte for byte into Compose as `V10` / `Migration(10, V10)`; in `MigrationsTest` change `(1..9)` to `(1..10)` and `9` to `10`.
- [ ] **Step 4: Run** `ctest --preset dev -R tst_store` — PASS; and `cd compose && ./gradlew :store:testDebugUnitTest` — PASS. If the Compose toolchain isn't available here, say so in the hand-back rather than skipping silently.
- [ ] **Step 5: Commit** the five files.

### Task 3: Checking and filtering autocomplete

**Files:**
- Create: `src/backend/source/tagsafety.h`, `src/backend/source/tagsafety.cpp`
- Modify: `src/backend/source/sourceservice.h`, `src/backend/source/sourceservice.cpp`
- Create: `tests/tst_tagsafety.cpp`

**Interfaces:**
- Consumes: Task 1 functions; Task 2 `tag_safety` table; `GelbooruClient::request`; `gelbooru::totalCount`; `gelbooru::Tag {name, category, count}`.
- Produces:

```cpp
class TagSafety : public QObject {
public:
    TagSafety(Backend &backend, GelbooruClient &client, QObject *parent);
    /// Safe-mode filter for suggestions: keeps tags judged shown, in input order, with `count`
    /// replaced by the General count. Calls `done` on `context` once every check is back or after
    /// the check timeout; tags without a result by then are left out.
    void filter(const QList<gelbooru::Tag> &tags, QObject *context,
                std::function<void(QList<gelbooru::Tag>)> done);
    /// One check (stored if fresh, otherwise fetched and stored). `general` < 0 = failed.
    void check(const QString &name, qint64 total, QObject *context,
               std::function<void(qint64 general)> done);
    qint64 lastUserCheckMs() const; ///< for the warm-up's yielding (Task 4)
    void setCheckTimeoutForTesting(int ms); ///< default 1500
};
// SourceService: TagSafety &tagSafety();  member std::unique_ptr<TagSafety> or value member.
```

- Check request: `{{"s","post"},{"q","index"},{"tags", name + " rating:general"},{"limit","1"},{"pid","0"}}`; General count = `gelbooru::totalCount(json).value_or(0)`. Non-literal names (`!isLiteralSearchTag`) resolve to "hidden" with no request and nothing stored. Concurrent checks of one name share one request (a `QHash<QString, waiters>`). Results are written to `tag_safety` (upsert) with the total passed in. Failures are not stored.
- `filter` reads stored rows for all names in one `db().read`, uses those that `isTagCheckFresh(stored.total, tag.count, checked_at, now)`, checks the rest in parallel, sets `lastUserCheckMs` when it sends any check, and starts a single-shot timeout.
- `SourceService::autocomplete`: when `backend().safeMode()`, pass the normalized tags through `tagSafety().filter` before building the reply; otherwise unchanged.

- [ ] **Step 1: Write failing tests** in `tst_tagsafety.cpp` (pattern: `tst_source.cpp`'s `attach`/`saveCreds`; `tb.backend->setSafeMode(true)`). A fake server answers `s=tag` with `tests/fixtures/gelbooru/autocomplete.json` (hat 1737201, hatsune_miku 156281, hat_only 942783) and `s=post` by the `tags` param with `{"@attributes":{"limit":1,"offset":0,"count":N},"post":[]}` from a per-test map. Tests:
  - `hidesMostlyExplicit`: hat→500000, hatsune_miku→100000, hat_only→1000 ⇒ suggestions `[hat, hatsune_miku]`, counts 500000 and 100000.
  - `notSafeSendsNoChecks`: safe mode off ⇒ 3 suggestions, original counts, exactly 1 request.
  - `failedCheckHides`: hat_only's check answers 500 ⇒ hat_only absent; no `tag_safety` row for it.
  - `slowCheckHidesWithinTimeout`: timeout set to 200 ms, hat's check `hang` ⇒ reply arrives, hat absent, the others present.
  - `storedCheckReused`: run autocomplete twice ⇒ second run sends only the `s=tag` request.
  - `bigTotalChangeRechecks`: pre-insert `tag_safety` row hat (general 500000, total 1000000) ⇒ hat re-checked (total now 1737201, +73%); row for hatsune_miku with total 156281 is reused.
  - `syntaxTagHiddenWithoutRequest`: autocomplete fixture variant with a tag `-_-` ⇒ absent, no `s=post` request whose tags start with `-_-`.
  - `sameTagCheckedOnce`: two `autocomplete` calls started back to back ⇒ one `s=post` request per tag.
- [ ] **Step 2: Run** `cmake --build --preset dev && ctest --preset dev -R tst_tagsafety` — expected: FAIL (TagSafety undefined).
- [ ] **Step 3: Implement** `TagSafety` and the `autocomplete` change. Update the `autocomplete` doc comment in `sourceservice.h` to describe the safe-mode filter.
- [ ] **Step 4: Run** `ctest --preset dev -R "tst_tagsafety|tst_source|tst_safemode"` — expected: PASS.
- [ ] **Step 5: Commit** the five files.

### Task 4: Warm-up

**Files:**
- Modify: `src/backend/source/tagsafety.h`, `src/backend/source/tagsafety.cpp`, `src/backend/source/sourceservice.cpp` (start/stop wiring)
- Test: `tests/tst_tagsafety.cpp`

**Interfaces:**
- Consumes: Task 3 `TagSafety::check`, `lastUserCheckMs`; `GelbooruFetcher::rateLimit(FetchKind::Api)`; `Backend::changed("safeMode")`; `GelbooruClient::storedCredentials().isComplete()`; `tag_safety_warmup`.
- Produces on `TagSafety`:
  - `void setWarmupEnabled(bool on)` — called by `SourceService` on start and on `changed("safeMode")` with `backend().safeMode()`. On: first tick after the initial delay, then every interval. Off: timer stopped, no more requests.
  - `void setWarmupTimingForTesting(int initialDelayMs, int intervalMs, int maxPages)` — defaults 10000, 1000, 200.
  - `bool warmupDone() const`.
- Behaviour per tick (one request at most): skip if credentials incomplete, if the fetcher's API rate limit is `limited`, or if `now - lastUserCheckMs() < 2000`. Otherwise, if the current page's queue has a tag without a fresh stored check, `check` it; else fetch page `next_page` (`{{"s","tag"},{"q","index"},{"orderby","count"},{"limit","100"},{"pid", page}}`), queue its tags, store `next_page + 1`. A page with fewer than 100 tags, or `next_page == maxPages`, sets `done = 1`; the warm-up then never runs again. Progress is read from `tag_safety_warmup` when enabled.

- [ ] **Step 1: Write failing tests** (timing 0 ms / 10 ms / 2 pages; fake server serves tag pages of 100 synthetic tags `t<page>_<i>` with counts, and General counts by name):
  - `warmupChecksTopTags`: safe mode on ⇒ after `QTRY_VERIFY(warmupDone())`, 200 rows in `tag_safety`, `tag_safety_warmup.done = 1`, and no `pid=2` request.
  - `warmupResumes`: pre-insert `tag_safety_warmup` (`next_page` 1) ⇒ no `pid=0` request.
  - `warmupStopsWhenNotSafe`: enable, wait for the first `s=post` request, `setSafeMode(false)` ⇒ request count stays unchanged over 200 ms.
  - `warmupNeedsCredentials`: no credentials ⇒ no requests over 200 ms.
  - `warmupPausesWhenRateLimited`: the first tag page answers 429 ⇒ no further request while `rateLimit(Api).limited`.
- [ ] **Step 2: Run** `ctest --preset dev -R tst_tagsafety` — expected: new tests FAIL.
- [ ] **Step 3: Implement** the warm-up and the `SourceService` wiring.
- [ ] **Step 4: Run the whole suite** `ctest --preset dev` — expected: all PASS (Review Focus 4: no existing test may see warm-up traffic).
- [ ] **Step 5: Commit** the changed files.

### Task 5: Docs and the running app

**Files:**
- Modify: `docs/SAFE-MODE-PLAN.md` (§5, the "Autocomplete / tag lookup isn't filtered" bullet)

- [ ] **Step 1: Replace the bullet** with: autocomplete in a safe workspace leaves out tags whose General count is 0 or under 10% of their total, shows the General count, hides tags whose check failed or took over 1.5 s, caches checks in `tag_safety` (20% / 90 days), and warms the top 20,000 tags in the background; link the design doc.
- [ ] **Step 2: Run** `ctest --preset dev` (PASS) and `tools/dev/reload` (exit 0).
- [ ] **Step 3: Commit** `docs/SAFE-MODE-PLAN.md`.
- [ ] **Step 4: Tell the user what to check** in the running app: in a safe workspace, typing an explicit term shows no such suggestions; the first time a rare tag appears takes a little longer.
