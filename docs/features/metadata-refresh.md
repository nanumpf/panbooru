# Metadata refresh

Saved posts keep the tags, rating and file they had on the day they were saved. Gelbooru keeps
improving its tags, and now and then deletes or replaces posts. This feature checks saved posts
against Gelbooru again, keeps every version, applies small changes without bothering the owner,
holds risky ones (ratings, replaced files, big removals) for review, and says
**Deleted on Gelbooru** when a post is gone. It never deletes anything locally.

## What the owner asked for

> Partly agree. We have to be thoughtful where and how we show this information. "Only you have
> this now" is excessively long; "Deleted on Gelbooru" would also work. [...] over time you
> expect tagging and metadata on the booru to improve, not get worse. So automatic metadata
> updates would maybe be something we could look into, as well as a per-post manual metadata
> refresh. But there could be downsides I'm not aware of yet. Let's consider our options.

What the spec already says (section 7.2, D): refresh is optional, manual or bulk, shows a diff,
keeps a revision history, is non-destructive (the original snapshot, local annotations and ready
originals stay), and a remote deletion never becomes a local deletion. F15 and F19 agree: saved
content outlives the upstream post, and tag *category* refresh never rewrites saved tag
membership. The spec does not allow silent automatic rewriting of saved tags. Option D below
stays inside that rule: every change is a new revision with a diff, and anything with a downside
waits for the owner.

## Options

| | What happens | Good | Bad |
|---|---|---|---|
| **A. Manual only** | Refresh button per post, plus "Refresh" on an album or the whole library. Each refresh makes a revision. | Simple. Nothing changes unless asked. Matches the spec word for word. | Tags go stale, and in practice nobody refreshes 10k posts by hand. Deletions are found only by accident. |
| **B. Automatic, with history** | A background job checks posts slowly and saves every change as the new current revision. | Tags improve without effort. Deletions get noticed. | Rating changes silently move posts in and out of safe workspaces. Vandalism lands silently. Collection searches change under you. |
| **C. Automatic, silent, revertible** | B, but the UI never mentions it; history exists only for revert. | Zero noise. | Same risks as B, and the owner can't notice them in time to revert. |
| **D. Hybrid (recommended)** | Automatic slow checks plus manual refresh. Small, additive changes apply as a new revision. Rating changes, replaced files and large removals are **held** for review. Deletions are marked, never acted on. | Most of B's benefit; the risky cases need one click. | More states to build (held change, review list). |

### Downsides, honestly

- **Tag vandalism and edit wars.** Gelbooru edits are mostly good but not always. A vandal
  typically removes many tags or swaps them. A cap on removals (more than 3 tags, or more than
  15% of the post's tags, is "large") catches that; additions are almost never harmful.
- **Ratings and safe workspaces.** This is the serious one. Safe mode reads the rating from the
  current snapshot (`safesql.h`, `safeSnapshotSql`). A change to General would *reveal* a post
  in safe workspaces; a change away from General hides it. Rule: a rating change is never applied
  automatically, but safe mode uses the **stricter** of the current snapshot rating and any
  held upstream rating. So a post Gelbooru now calls Sensitive disappears from safe workspaces
  at once (fails closed), while Questionable → General waits for the owner.
- **Local search, counts and covers shift.** A refreshed tag list changes which album searches
  match, the tag counts in suggestions, and possibly the automatic cover candidates. That is the
  point of the feature, but it must not happen mid-scroll: changes land through the existing
  `postsUpdated` patch path and searches re-run only on the next query. Stored covers are never
  changed by a refresh.
- **Metadata-hash deduplication.** `metadataHash` (itemstore.cpp) includes the tags, so it changes
  when they do. A save therefore looks for the exact hash first and then for `(source, remote_id)`,
  and reuses that item with the hash and tags it was saved with. (Before, saving a post again after
  its tags changed made a *second* item; libraries may still hold such pairs, which nothing merges.)
  Only when both md5s are known and differ is it a new item, since the file was replaced. A refresh
  must keep the item's `metadata_hash` as the save-time identity and attach revisions to it.
- **Rate limits and cost.** 10k posts at one request each is 10k requests. Batch by id: one
  `post&q=index` call with up to 100 ids (`id:1 ~ id:2 ~ …` OR-groups, limit 100) turns a full
  pass into about 100 requests. Background pace: one batch per minute, at most 2,000 posts a day,
  paused while the owner is searching (search wins the fetcher). A manual full refresh runs at
  one batch every 2 s (~3-4 minutes for 10k).
- **Deleted vs failed.** A missing post is only "deleted" when Gelbooru answered with a valid,
  well-formed empty result for that id, with valid credentials, on **two checks at least 24 h
  apart**. Network errors, 429/5xx, HTML instead of JSON, or an auth failure mark the check as
  failed and change nothing (spec section 13). A batch query that returns 99 of 100 ids is
  followed by a single-id lookup for the missing one before it counts.
- **Replaced files (md5 change) and parents.** If the upstream md5 or file URL changes, the
  local original is not touched. The review offers "Download" for the new file, which becomes a
  new media object; the old one is kept as an older version until the item is removed. Parent and
  child changes are stored in the revision but never shown as a change on their own.
- **Staleness.** Even with D, a post is checked at most every ~90 days in the background, so the
  UI always says when it was last checked instead of implying it's live.

### Recommendation

**D, hybrid.** Automatic checking is on by default; small tag changes apply as revisions; the
owner reviews ratings, replaced files and large removals; deletions are a quiet label. A setting
switches to "Ask for every change" for anyone who wants A-like control.

## Design

### Viewer details panel

![Details panel with the metadata row](img/metadata-refresh-viewer.png)

The details card (viewer/DetailsPanel.qml) gains one row under a hairline:

- **Metadata** label, then one status line: "Checked 3 days ago" / "Updated 2 Nov 2026" /
  "Last seen on Gelbooru 12 Oct 2026" / "Never checked".
- If the current revision came from a refresh, a link-colored summary: "4 tags added, 1 removed".
  Clicking it opens the change card below.
- If a change is held, a yellow line: "Rating change waiting" / "New file on Gelbooru".
- A refresh icon button (`retry` icon, tooltip "Refresh metadata") on the right. While it runs
  it becomes a `Spinner`; on failure the status line turns red for that session ("Couldn't reach
  Gelbooru") and the old values stay.
- Nothing else in the viewer changes. The tag panel always shows the current revision, without
  "new" badges; the diff lives behind the link.

### Deleted on Gelbooru

![A saved post that Gelbooru deleted](img/metadata-refresh-deleted.png)

The "Original post" field reads **Deleted on Gelbooru** in `Theme.red` instead of the Gelbooru
link, and the metadata line says when it was last seen. The local original shows as always.
The icon bar's "Open booru page" button stays (the page may still say why it was deleted).
Tag counts that Gelbooru no longer reports show blank, not 0.

### Change card and history

![Diff, held rating change and history](img/metadata-refresh-revisions.png)

Opens between the details and tag cards in the same scrolling region (spec: details scroll with
tags), closes with the same link or on the next post.

- **Rating** (only when held): `General › Sensitive`, one line of consequence ("Safe workspaces
  already hide this post." / "Would show in safe workspaces."), **Apply** and **Keep General**.
  Keep remembers the upstream value it refused, so the same change is not offered again; a
  different later change is.
- **Tags**: `+` added and `−` removed (struck through, dimmed), in category colors, sorted like
  the tag panel. Held large removals show here with Apply / Keep too.
- **History**: newest first, one row per revision ("2 Nov 2026 · Refreshed · +4 −1", "14 Mar
  2025 · Saved"), the current one marked with a filled dot. **Use** makes an older revision
  current again (it pins: automatic refresh stops applying tag changes to this post until the
  owner refreshes it by hand).

### Gallery: no badge, a hover chip

![Hover chip on a deleted post](img/metadata-refresh-gallery.png)

I argue against a permanent tile badge. A deleted post needs no action, the owner can't fix it,
and in an old library a few percent of tiles would carry a badge forever: noise that competes
with the favorite outline and selection check. Instead, hovering a deleted post's tile shows one
glass chip, "Deleted on Gelbooru", in the bottom-left slot the video badge uses (a video shows
its play badge and the chip only on hover). The album info panel counts them ("6 deleted on
Gelbooru", a link that filters the album to those posts), so they can be found on purpose.

### Settings > Library and the library-wide refresh

![Settings > Library](img/metadata-refresh-settings.png)

A new **Library** section (also home of Storage, see library-stats-and-jobs.md):

- **Keep saved posts up to date** (switch, on): background checks, oldest-checked first, plus a
  check when the owner opens a post last checked over 30 days ago.
- **Tag changes**: "Apply small changes" (default) or "Ask for every change".
- **Refresh all saved posts** → **Refresh now** starts a library refresh task.
- **Waiting for review** (shown only when something is held) → **Review…**.

Per album: the album info panel's refresh button starts the same task scoped to that album.
Progress is a normal task in the sidebar strip and the Tasks page ("Refresh metadata ·
Library", "1,312 of 9,842 checked · 41 updated · 2 deleted on Gelbooru"), with Pause and Cancel.
The finished card stays in Tasks > Finished with "37 updated · 1 deleted on Gelbooru · 3 to
review" and a **Review** button. Background (automatic) checks never appear in the task strip;
they only show up as held changes and status lines.

### Review

![Review dialog](img/metadata-refresh-review.png)

One dialog listing every held change: thumbnail, what changed, where the post lives, and
**Apply** / **Keep** (for a replaced file, **Download** / **Keep**). Apply all, Keep all, Done.
Empty state: "Nothing to review." In a safe workspace the list only contains safe posts and
rows that would *reveal* a post (→ General) are omitted; they wait for a normal workspace.

## Behavior and rules

- A refresh never deletes an item, a membership, an original, a cover or a snapshot.
- Every applied change is a new `post_snapshots` row; `saved_items.snapshot_id` points at the
  current one. The first (save-time) snapshot is never modified.
- Automatic apply: only when the rating, md5 and file URL are unchanged and removals are within
  the cap. Otherwise the new snapshot is stored as **pending** and the current one stays.
- Safe mode reads `min(current rating, pending rating)` (General only if both are General).
- Deleted: two confirmed empty answers ≥ 24 h apart. A later successful fetch clears it.
- Refresh never sends secrets into stored payloads (spec 7.2): store normalized fields and the
  bounded raw post JSON without request URLs.
- Opening a stale post triggers at most one check per post per day, debounced 2 s so arrow-key
  browsing doesn't fire a request per post.

## Architecture fit

- **Schema (migration 6, append-only)**:
  ```sql
  ALTER TABLE post_snapshots ADD COLUMN kind text not null default 'saved'; -- saved|refresh|pending
  ALTER TABLE post_snapshots ADD COLUMN parent_id text;
  CREATE TABLE remote_checks (
  	item_id text primary key references saved_items(id),
  	checked_at integer, status text not null,      -- ok|missing|deleted|failed
  	missing_since integer, last_seen_at integer,
  	upstream_md5 text, pinned integer not null default 0,
  	declined text                                  -- JSON of refused upstream values
  );
  CREATE INDEX remote_checks_due ON remote_checks (status, checked_at);
  ```
- **core/** `metadatadiff.{h,cpp}` (QtCore, tested): diff two snapshots, classify small vs held.
- **backend/library/** `refreshservice.{h,cpp}`: picks due items on `DbThread`, fetches batches
  through `SourceService` (so `SafeFetcher`, rate limiting and redaction apply), writes revisions
  in one transaction per batch, emits `postsUpdated` with the changed rows.
- **backend/jobs/**: the manual refresh is a third job kind in the task model (`metadata_refresh`
  rows in a small `refresh_runs` table: scope, cursor, counts, state) with pause/cancel like
  imports. The background trickle is a timer in `RefreshService`, not a job.
- **safesql.h**: `safeSnapshotSql` also requires any pending snapshot to be General.
- **QML**: `DetailsPanel.qml` (metadata row), new `viewer/ChangesCard.qml`, `GalleryTile.qml`
  (hover chip from a `deletedUpstream` flag on the post), `SettingsPage.qml` (Library section),
  `ReviewDialog.qml`, `TaskList.qml`. QML only sees normalized fields and flags, never URLs.
- No vectors change: this is native behavior.

## Alternatives considered

- **Show the diff inline in the tag panel** (green/red markers). Rejected: the tag panel is read
  constantly; markers would linger until dismissed, adding a "mark as seen" chore.
- **"Only you have this now"** wording: too long, per the owner. "Deleted on Gelbooru" everywhere.
- **Detect deletion via the `deleted:` search or the md5 search.** Unverified on Gelbooru's API;
  kept as a later confirmation step, not the primary signal.

## Risks and open questions

1. Does Gelbooru's API accept `id:` OR-groups of 100 in one query, and does it return deleted
   posts at all (or always an empty result)? Needs a live check before batching is relied on.
2. Settled (25 December 2026): the save path looks for `(source, remote_id)` when no item has the
   exact metadata hash. The owner approved this departure from the ported behavior; the hash function
   and its vectors are unchanged. Existing duplicates are not merged.
3. Large-removal cap (3 tags / 15%) is a guess; tune on a real refresh of the owner's library.
4. Should "Use" on an old revision pin forever, or until the next manual refresh (proposed)?
5. Notes/translations: out of scope until Gelbooru support is verified (spec 7.2).

## Phases and effort

Sizes, owner time and risk flags as defined in [Effort](README.md#effort). Qn is open question n above.

| Phase | Scope | Agent | Owner | Risk |
|---|---|---|---|---|
| 1. Single post | Schema, `metadatadiff`, manual refresh of one post in the viewer, deleted detection | M | None | `migration`, `live` (Q1) |
| 2. Review | Change card, history, Use, held changes and review dialog, safe-mode stricter rating | M | Q4; light feel | `invariant` (safe mode) |
| 3. Batched refresh | Library and album refresh task, Tasks integration, Settings > Library | M | Q3 (tuned on the real library) | `live` |
| 4. Background | Background trickle, on-open checks, hover chip, album-info count and filter | S | Light feel | None |
