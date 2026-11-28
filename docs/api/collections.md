# Collections: page-data shapes and endpoints

Captured from the dev server (`Api.pageData` returns `{layout, page}`; devalue is decoded already).
Every page-data response carries the layout load: `layout = {authenticated, removalId, albums,
albumSidebar, savedSearches}`. Pass it to `Library.noteLayout(r.data.layout)` so the global Undo
knows `removalId` (the last removal that can still be undone, 60 s).

## Library post (favorites list and album contents)

```
{ id,            // library item id (use with /api/library/originals/<id>)
  remoteId,      // Gelbooru id, string
  rating, score, postedAt, addedAt,
  tags,          // ONE space-separated string
  tagList,       // [{name, category}]
  src,           // "/api/library/originals/<id>"; thumbnails: src + "?recipe=thumb"
  width, height, // 0 when unknown
  availability,  // "ready" | "queued" (original still downloading) | "unavailable"
  kind,          // "image" | "video" | ...
  mediaType }    // "" for images
```

Queued posts are hidden from the gallery until their original is stored (web client does the
same); galleries convert with `CollectionData.toPost` (tags to array, `mediaRef = id`).

## Routes

| Call | Query | `page` |
|---|---|---|
| `pageData("/favorites", "q=<q>&sort=<sort>")` | q free text (tag terms), sort one of Date added / Newest / Oldest / Highest score / Random | `{favorites: [post], query, searched, explanation, sort}` |
| `pageData("/albums/<id>", "q=&sort=")` | same | `{album, posts: [post], query, searched, explanation, sort}`; unknown id: `NOT_FOUND` |
| `pageData("/albums")` | | `{albums, albumSidebar:{temporary,pinned}, albumPosts: {<albumId>: [post]}}` (albumPosts feeds the cover editor candidates) |
| `pageData("/saved")` | | `{savedSearches: [saved]}` |

`explanation` is a non-empty string when the query could not be applied (show it instead of results).

## Album

`{id, name, createdAt, updatedAt, itemCount, pinned, pinOrder, temporary, temporaryOpenedAt,
cover}`. Cover: `{saved, fallback: "first-items"|null, fallbackSource: "album-membership"|"applied-query",
primaryIndex: 0, slots: [face|null x4], firstItems: [face]}`, face = `{itemId, available, src}`.
Fan slots: if `saved` or no fallback use `slots`, else the first four distinct `firstItems`
(saved searches with `applied-query` take faces from a live search, see below).

## Mutations used (all JSON bodies; `{}` when none)

- `POST /api/library/albums {name}`; `POST .../:id/name {name}`; `DELETE .../:id`
- `POST .../:id/pin {pinned:true}` / `{pinned:false, keepOpen:true}`; `POST/DELETE .../:id/open`
- `PUT .../:id/cover {slots: [itemId|null x4]}` (slot 0 primary; ids distinct, at least one)
- `DELETE /api/library/albums/:id/items/:itemId`, `DELETE /api/library/favorites/:itemId`
  respond `{removed: true}`; the removal id is NOT in the response, read `layout.removalId` from the
  next page-data load (`Library.refreshRemoval`).
- `POST /api/library/removals/:id/undo` (404 `NOT_FOUND` when expired; album removals can 500 in the dev data)
- `GET /api/library/favorites/suggestions?pattern=` and `.../albums/:id/suggestions?pattern=` ->
  `{suggestions: [{name, count}]}` (patterns of 2+ characters)
- Saved searches: `POST /:id {name}` or `{type: "search"|"artist"|"character"}`, `PUT /:id/cover {slots}`
  (slot ids are remote post ids for applied-query covers), `POST /:id/open` -> `{...saved, exploration:
  {query, rating[], media[], sort, postedFrom, postedTo}}`, `DELETE /:id`.
- Create album from saved search: `POST /api/library/albums {name}` then `POST /api/library/imports
  {operation:"add", destination:"album", albumId, source:"saved-search", query, rating, media, sort,
  postedFrom, postedTo, timeZone}` (background job, tracked by the task bar).
- Saved-search cover faces: `POST /api/source/gelbooru/search {query, ratings: [lowercase]}`; a post
  `{id, mediaRef, tags[]}` becomes face `{itemId: id, src: "/api/media/<mediaRef>?recipe=thumb"}`.
- Downloads: `Api.download("/api/library/originals/<id>?download=1", name, cb)`; bulk
  `Api.exportItems({itemIds: [...]}, "panbooru.zip", cb)` (413 when too large).
