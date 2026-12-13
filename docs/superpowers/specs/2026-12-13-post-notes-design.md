# Viewer: Gelbooru notes (translations)

## Why

The owner wants to read translated pages and comics in the viewer without opening Gelbooru.
Gelbooru calls these **notes**: boxes over parts of the image, each with text (translations are
notes on posts tagged `translated`). Saved posts must keep their notes, so they work offline and
survive the post being edited or deleted upstream.

## Goals and non-goals

- Goal: note boxes over the image in the viewer, text on hover (tap on touch), for Explore posts
  and saved posts.
- Goal: saved posts keep the notes they had when saved; shown offline.
- Non-goal: writing or editing notes; refreshing stored notes (spec section 10: no automatic
  changes to saved notes; a manual refresh can come later).
- Anti-goal: a request per opened post when the post has no notes; upstream URLs or the API key
  reaching QML; notes changing a saved item's metadata hash.

## What the API does (checked against the live API, 2026-12-13)

- `index.php?page=dapi&s=note&q=index&post_id=N` (with credentials; 401 without) always answers
  XML, also with `json=1`: `<notes type="array"><note id x y width height body is_active
  version post_id created_at updated_at creator_id/>...</notes>`; no notes is `<notes
  type="array"/>`.
- `x y width height` are in original-image pixels. `body` is entity-escaped inline HTML: `<i>`,
  `<b>`, sometimes `<br>` and `<tn>` (translator's note).
- The post API carries `has_notes: "true" | "false"`.

## Approaches

- **A. Notes inside the post snapshot.** Rejected: the snapshot is a fixed shape that feeds the
  metadata hash (byte-identical with the legacy server for dedupe); adding notes would change it.
- **B. Separate `post_notes` table keyed by saved item (picked).** Notes of a saved item are
  stored once as JSON next to the snapshot; remote posts fetch on view and keep an in-memory
  cache only.
- **C. Always fetch live.** Rejected by the owner: saved posts must work offline.

## Design

- Normalized posts gain `hasNotes` (bool) from `has_notes`. It is not part of `PostMetadata`
  or the hash.
- New migration: `post_notes (item_id primary key references saved_items(id), notes text not null,
  fetched_at integer not null)`. `notes` is a JSON array of `{id, x, y, width, height, body}`
  (active notes only; body decoded from the XML attribute, markup kept). An empty array is stored
  too: it means "asked, none". Item removal deletes the row with the item.
- `GelbooruClient` gets an XML request path (same credentials, fetcher, error mapping); a pure
  parser turns the XML into the note list.
- Backend `notes(post)` call: for a saved item, the stored row if present; otherwise, if the post
  may have notes (`hasNotes` true, or unknown for items saved before this change), fetch upstream,
  store the result for a saved item, and return it. For a remote post with `hasNotes` false: empty
  list, no request. Remote results are cached in memory per post id for the session.
- Favoriting a post or adding it to an album starts a notes fetch after the save succeeds when
  the post is known to have notes (stores `[]` without a request when known not to); a failure
  never fails the save, and the first view tries again. Imports don't fetch notes (thousands of
  requests against the rate limit); imported items get theirs on first view.
- Viewer: once the artwork is ready, faint outlined boxes mark each note, positioned from the
  stage's image rect so they follow zoom and pan. Hovering a box (tapping on touch) shows its
  text in a bubble beside it, rendered as styled text from a whitelist (`b i u s br`; `tn` shown
  as small italic; everything else stripped).
- A notes button in the viewer chrome and the `N` key show or hide all boxes; the choice is a
  remembered preference, on by default. The button appears only when the post has notes.
- No notes on videos or on blacklist-blurred posts.

## Left to the builder

- Names, the exact chrome placement and icon, bubble styling within the existing viewer theme.
- Whether a stored row is written for an unknown-`hasNotes` item when the fetch fails (it must
  not: only successful answers are stored).
