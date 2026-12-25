# Library reply shapes

The JSON that `ItemService` and `AlbumService` (`src/backend/library/`) hand to the controllers and
QML. Errors come back as `Result::code` (`BAD_REQUEST`, `NOT_FOUND`, `CONFLICT` with `matchId` in
`extra`, `SAFE_MODE`, `UNAVAILABLE` during a backup or restore).

## Library post (favorites list and album contents)

```
{ id,            // library item id
  remoteId,      // post key, string: the bare id on Gelbooru ("123"), "<booru>:<id>" elsewhere
  rating, score, postedAt, addedAt,
  tags,          // ONE space-separated string
  src,           // media path for Api.image / Api.download; thumbnails: src + "?recipe=thumb"
  width, height, // 0 when unknown
  availability,  // "ready" | "queued" (original still downloading) | "unavailable"
  kind,          // "image" | "video" | ...
  mediaType }    // "" for images
```

Queued posts are hidden from the gallery until their original is stored (web client does the
same); galleries convert with `CollectionData.toPost` (tags to array, `mediaRef = id`).

## Pages

| Call | Reply |
|---|---|
| `ItemService::favoritesPage(query, sort, seed)` | `{favorites: [post], query, searched, explanation, sort}` |
| `AlbumService::albumPage(id, query, sort, seed)` | `{album, posts: [post], query, searched, explanation, sort}`; unknown id: `NOT_FOUND` |
| `AlbumService::albumsPage()` | `{albums, albumSidebar: {temporary, pinned}, albumPosts: {<albumId>: [post]}}` (albumPosts feeds the cover editor candidates) |
| `AlbumService::listSavedSearches(q, type)` | `{savedSearches: [saved]}` |

`query` is free text (tag terms); `sort` is one of Date added / Newest / Oldest / Highest score /
Random. Newest and Oldest go by upload date, then id (ids of different boorus are not comparable).
`seed` picks the Random order: the same seed is the same order; the other sorts ignore it.
`explanation` is a non-empty string when the query could not be applied (show it instead of
results).

## Posts by key

Every `remoteId` a call takes or returns is a post key. The database keeps the booru and its bare id
apart (`saved_items.source`, `remote_id`). A post counts as saved when the item of exactly that post
is, or else an item of the same file (same md5) from another booru: the oldest one. Two posts of
one booru with one file stay two posts. Saving such a post uses that item and adds none. Only
Gelbooru names its files by md5; other boorus' md5 comes from the source service or from hashing
the original.

| Call | Reply |
|---|---|
| `ItemService::lookupFavorites(keys)` | `{favorites: [{remoteId, itemId}]}`, `remoteId` as asked |
| `AlbumService::albumLookup(albumId, keys)` | `{members: [remoteId]}` |
| `AlbumService::albumMemberships(itemId, key)` | `{memberships: [{albumId, itemId}]}` |

Several keys can name one item: a favorite removed by item id is gone for all of them.

## Album

`{id, name, createdAt, updatedAt, itemCount, pinned, pinOrder, temporary, temporaryOpenedAt,
cover}`. Cover: `{saved, fallback: "first-items"|null, fallbackSource: "album-membership"|"applied-query",
primaryIndex: 0, slots: [face|null x4], firstItems: [face]}`, face = `{itemId, available, src,
blacklisted}`. A slot whose post left the library has `available: false` and as `src` its kept preview
(`/api/library/cover-previews/<itemId>`), or null when there is none.
Fan slots: if `saved` or no fallback use `slots`, else the first four distinct `firstItems`
(saved searches with `applied-query` take faces from a live search, see below).

## Removals

`removeFavorites(itemIds)` and `removeAlbumItems(albumId, itemIds)` reply `{removed: true, itemIds}`
with the items that were in it; `removeFavorite` and `removeAlbumItem` are the same for one item. Each
call is one removal, so a selection goes in one call. The removal they opened is read with
`ItemService::currentRemoval()` (`{removalId}`, empty when none; a removal can be undone for 60 s,
not counting the time a backup runs, when undo is refused) and restored with `undoRemoval(id)`
(`NOT_FOUND` once expired).

`takeBackAlbumItem(albumId, itemId)` (the undo of a quick add) and `discardAlbum(id)` (the album of a
refused import) are no removals: they leave an open one alone and release at once what nothing keeps.

Suggestions (`favoriteSuggestions`, `albumSuggestions`) reply `{suggestions: [{name, count}]}` for
patterns of 2 or more characters.
