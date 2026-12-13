# Explore hidden count — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: superpowers:executing-plans. Steps use `- [ ]`.

**Goal:** "Blacklist on, N hidden" in Explore, N = Gelbooru total without the blacklist minus with it.

**Architecture:** `SourceService::count` (one post, no blacklist) → `SourceController::countPosts`
→ `ExploreSearch` asks after an "on" view's first page and keeps N per view and upstream tags;
`blacklistIndicator(view)` gains `hidden`. QML shows it.

**Spec:** `docs/superpowers/specs/2026-12-13-blacklist-hidden-count-design.md`

## Global Constraints

- All network through `SourceService` / `SafeFetcher`; GUI thread never blocks.
- Do not touch `src/app/workspacecontroller.*` (another session is editing them).
- No middle dot in UI text. Commit only this change's files, with the Co-Authored-By line.

## Review Focus

- A count reply arriving after the user started another search must not label the new one.
  Test in Task 2 (keyed by view and upstream tags).
- A page with no total (Gelbooru omits `count`) gives no number. Covered by the "total > 0" guard.
- Safe workspace: the count uses the same rating rewrite. Test in Task 1.

---

### Task 1: Count request

**Files:** `src/backend/source/sourceservice.{h,cpp}`, `src/app/sourcecontroller.{h,cpp}`,
test `tests/tst_blacklistupstream.cpp`.

- Produces: `void SourceService::count(const QString &query, const QStringList &ratings, Reply)`
  → `{total}` (0 when absent), request `limit=1&pid=0`, tags = search tags without blacklist terms.
  `int SourceController::countPosts(const QString &query, const QVariant &ratings)`;
  signal `countFinished(int token, bool ok, double total)`.
- [ ] Test `countSendsNoBlacklistAndOnePost`: blacklist `gore`, `count("cat", {})` sends
  `tags=cat`, `limit=1`, reply total 45; safe workspace `count("cat rating:explicit", {})` sends
  `cat rating:general`.
- [ ] Run, see it fail; implement (share the tag building with `searchWith`); run, pass.

### Task 2: ExploreSearch asks and keeps the number

**Files:** `src/app/exploresearch.{h,cpp}`, test `tests/tst_blacklistupstream.cpp`.

- Produces: `blacklistIndicator(view)["hidden"]` int, -1 unknown.
- [ ] Fixture server answers total 40 when the tags contain `-gore`, else 45; page helpers ignore
  `limit=1` requests (`lastTags`, request counts).
- [ ] Test `hiddenCountIsTheDifferenceOfTotals`: blacklist `gore`, `run("cat")` → `hidden` 5,
  exactly one `limit=1` request with tags `cat`; `loadMore` sends no second count; an "off" view
  has `hidden` -1; empty blacklist → no count request.
- [ ] Run, fail; implement; run all blacklist and explore tests, pass.

### Task 3: Label, tooltip, sheet, doc

**Files:** `src/app/qml/pages/ExplorePage.qml`, `src/app/qml/explore/SearchRow.qml`,
`src/app/qml/explore/FiltersSheet.qml`, `docs/features/tag-blacklist.md`.

- [ ] `SearchRow.blacklistHidden` (int); label `qsTr("Blacklist on, %1 hidden")` when > 0;
  tooltip first line `qsTr("%1 posts left out of this search")`; sheet label the same.
- [ ] Doc: Explore section replaces "There is no N hidden count"; Decisions gets the benchmark.
- [ ] Build, `ctest --preset dev` (or the affected tests if unrelated files break the build),
  `tools/dev/reload`, commit.
