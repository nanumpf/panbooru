# Server API reference (verified)

Verified against a running server (dev instance, pinned commit in `tools/server/PINNED_COMMIT`).
Every endpoint below has a captured request/response in `docs/api/<area>/<name>.json`
(regenerate with `tools/capture-fixtures/capture.sh`; secrets and mediaRefs are redacted, post
arrays truncated to 2). Fixture format: `{request:{method,path,body}, status, headers, response}`.

## Envelope and errors

- Success: `{"data": ..., "requestId": "<uuid>"}`. `ApiResult.data` is the inner `data`.
- Error: `{"code","message","retryable","requestId"}` (+ extras, e.g. `matchId` on 409).
  Codes seen: `BAD_REQUEST` 400, `UNAUTHORIZED` 401, `FORBIDDEN` 403, `NOT_FOUND` 404,
  `CONFLICT` 409, `WORKSPACE_NOT_HELD` 409, `RATE_LIMITED` 429, `UPSTREAM_INVALID` 502.
- Unhandled server errors are **not** an envelope: `500 {"status":500,"message":"Internal Error"}`
  (seen on `POST /api/library/removals/:id/undo` of a just-deleted album). The client maps these to
  `HTTP_500`, retryable.
- CSRF rejections are **plain text**, not JSON (see below).
- All API responses carry `cache-control: private, no-store` except thumbnails.

## Rules the client must follow

1. **Never send `Origin`.** Any `Origin` on a mutation is `403 FORBIDDEN "Cross-origin request
   rejected"`, even one equal to the server's own address; media reads with an `Origin` are 403 too.
   GET JSON calls tolerate it, but do not rely on that.
2. **Every mutation (POST/PUT/PATCH/DELETE) must declare `Content-Type: application/json`, even
   without a body.** Without an Origin header SvelteKit's CSRF guard answers `403` with the plain
   text `Cross-site <METHOD> form submissions are forbidden` (`errors/csrf-form-post`). `ApiClient`
   sends `application/json` and the body `{}` for bodyless mutations; the dedicated download/proxy
   helpers do the same.
3. **Login/setup rate limit: 5 attempts per server process lifetime, never decaying,** counted
   per action (`login`, `setup`, `password`, `validate`), successful attempts included. After that
   every attempt is `429 RATE_LIMITED` until the server restarts. Log in once, persist the cookie,
   never retry in a loop. (Contract tests spend two logins; see `tests/tst_contract.cpp`.)
4. **Logout does not clear the cookie** (no expiring `Set-Cookie`); the client drops it itself
   (`ApiClient` does so after `POST /api/auth/logout`). Logout is per session.
5. Session cookie `panbooru_session`: `Path=/; HttpOnly; SameSite=Lax`, a session cookie (no
   expiry). Persisted by `PersistentCookieJar` (file mode 0600).
6. **`mediaRef` is not stable per post**: the same post returns a different `mediaRef` in each search
   or `posts/:id` call (they are ~270-400 char opaque tokens). A URL-keyed cache only hits for refs
   from the same response. Cache keys that must survive a re-search should use the post id plus
   recipe, not the URL.
7. Polling, not push: jobs are polled; workspaces heartbeat.

## Auth and setup

| Endpoint | Request | Response / notes |
|---|---|---|
| `GET /health` | - | `{ok:true}`; no session needed |
| `POST /api/auth/login` | `{password}` | `200 {authenticated:true}` + cookie; `401 UNAUTHORIZED "Login failed"`; `429` |
| `GET /api/auth/session` | - | `{authenticated:true}`; no session: `401 UNAUTHORIZED "Session required"` |
| `POST /api/auth/logout` | `{}` | `200 {authenticated:false}`; cookie not cleared |
| `GET /api/ready` | - | `{database:"ok", key:"ok", storage:"ok"}` (needs session) |
| `POST /api/setup/owner` | `{token, password}` | `403 FORBIDDEN "Owner already exists"` once claimed (not exercised otherwise) |
| `POST /api/auth/password` | not exercised (changes the password) | |
| `GET /api/settings/gelbooru` | - | `{configured, validated, userId}`; the key is never returned. `userId` is a secret in practice: never log it |
| `POST /api/settings/gelbooru/validate` | not exercised (talks to the user's Gelbooru account) | |

## Source (Gelbooru through the server)

- `POST /api/source/gelbooru/search` `{query, page (0-based), ratings?: ["general",...]}` ->
  `{posts:[Post], total}`. 20 posts per page. `Post`: `{id (string), tags: string[], width, height,
  rating: "general"|"sensitive"|"questionable"|"explicit", score, postedAt (ms), mediaRef,
  kind: "image"|"video", mediaType}`. `kind` is absent/empty for plain images in some results;
  treat missing as image. Invalid `ratings` values are ignored (200).
- `POST .../date-bounds` `{from?, to?, timeZone?, stream?}` with `YYYY-MM-DD` -> `{fromId}` or
  `{toId}` (Gelbooru post ids bounding the date). With both bounds it answered
  `502 UPSTREAM_INVALID "The posted date could not be resolved"`. With `stream:true` the body is
  NDJSON: `{"type":"progress",...}` lines then a result or `{"type":"error","message"}` line (not an
  envelope; read it as a stream).
- `POST .../tags` `{names}` -> `{tags:[{name,category,count}]}`.
- `POST .../autocomplete` `{pattern}` -> `{suggestions:[{name,category,count}]}`.
- `GET .../posts/:id` -> `{post: Post}`.

## Media and originals

- `GET|HEAD /api/media/<mediaRef>` returns the full file; `?recipe=thumb` a WebP thumbnail;
  `?download=1` adds `content-disposition: attachment; filename="<hash>.<ext>"`.
  Headers: `accept-ranges: bytes`, `content-type`, `content-length`, `x-content-type-options`.
  Single `Range`: `206` with `content-range: bytes a-b/size`; unsatisfiable `416` with
  `content-range: bytes */size` and an empty chunked body; unknown ref `404 NOT_FOUND`.
- **Caching:** originals and ranges are `cache-control: private, no-store`; thumbnails are
  `private, max-age=86400` with no ETag/Last-Modified. `QNetworkDiskCache` caches thumbnails
  (verified: second request has `SourceIsFromCacheAttribute`).
- `GET|HEAD /api/library/originals/:itemId` (locally stored original, same range/download semantics,
  `404` JSON for unknown ids). A freshly added item is `original:"queued"` until its job finishes;
  poll `GET /api/library/jobs`.

## Library

Album object: `{id, name, createdAt, updatedAt, itemCount, pinned, pinOrder, temporary,
temporaryOpenedAt, cover:{saved, fallback, fallbackSource, primaryIndex, slots:[null|{itemId,
available, src}] (4), firstItems:[{itemId,available,src}]}}`. Timestamps are ms.

| Endpoint | Request | Response |
|---|---|---|
| `GET /api/library/albums` | - | `{albums:[Album], albumSidebar:{temporary:[id],pinned:[id]}}` |
| `POST /api/library/albums` | `{name}` | `Album`; empty/invalid name `400 "Album name is invalid"` |
| `GET /api/library/albums/:id` | - | `Album`; `404 "Album was not found"` |
| `POST .../:id/name` | `{name}` | `Album` |
| `POST .../:id/pin` | `{pinned:true}` or `{pinned:false, keepOpen:true}` | `{album, albumSidebar}` |
| `POST .../:id/open`, `DELETE .../:id/open` | none | `{album, albumSidebar}` (temporary open / close) |
| `PUT .../:id/cover` | `{slots:[itemId\|null x4]}` | `Album`; all-null `400 "Cover is invalid"` |
| `POST .../:id/items` | post body (below) or `{itemId}` | `{itemId, membership:"album", original:"queued"\|"ready"}` |
| `DELETE .../:id/items/:itemId` | none | `{removed:true}` |
| `DELETE .../:id` | none | `{removed:true}`; second delete `404`. Records an undoable removal whose id appears as `removalId` in the layout page data |
| `GET .../:id/suggestions?pattern=` | - | `{suggestions:[{name,count}]}` |
| `GET .../albums/membership?remoteId=\|itemId=` | - | `{memberships:[{albumId,itemId}]}` |
| `GET /api/library/album-lookup?albumId=&remoteId=...` | repeat `remoteId` | `{members:[remoteId]}` |
| `POST /api/library/favorites` | post body | `{itemId, membership:"favorite", original}` |
| `DELETE /api/library/favorites/:itemId` | none | `{removed:true}`; unknown `404 "Not found"` |
| `GET .../favorites/lookup?remoteId=...` | repeat | `{favorites:[{remoteId,itemId}]}` |
| `GET .../favorites/suggestions?pattern=` | - | `{suggestions:[{name,count}]}` |
| `POST /api/library/removals/:id/undo` | none | unknown id `404 "Removal can no longer be undone"`; undo of an album removal returned a 500 on the dev server (FOREIGN KEY failure) |

Post body (favorites/album items): `{remoteId (string), tags[], width, height, mediaRef, rating?, score?,
fileSize?, postedAt?}`; **the key is `remoteId`, not `id`**. Invalid -> `400 "Post metadata is invalid"`.
A library item id is shared between the favorite and every album membership of the same post.

Saved searches: `POST /api/library/saved-searches {query, type:"search"|"artist"|"character", name,
rating?, media?, sort?, postedFrom?, postedTo?}` -> `{id,name,type,bookmarkLabel,query,rating[],media[],
sort,postedFrom,postedTo,createdAt,updatedAt,cover,exploration:{...}}`; duplicate `409 CONFLICT` with
`matchId`. `GET` list `{savedSearches:[...]}`. `POST .../match {query,...}` -> saved search or `data:null`.
`POST .../:id/open`, `PUT .../:id/cover {slots}`, `DELETE .../:id` -> `{removed:true}`.

Jobs and imports: `GET /api/library/jobs` -> `{jobs:[{id,state:"queued"|"leased"|"retry"|...,progress,
error,itemId}], transfer:null|{loaded,total,bytesPerSecond}, imports:[...]}`. `POST .../jobs/:id/(retry|
dismiss|cancel)` and `.../imports/:id/(pause|resume|cancel|retry|dismiss)` answer `404` for unknown ids.
`GET .../imports/:id` -> `{import}`. There is **no** `GET /api/library/imports` list (404). Bulk
`POST /api/library/imports`, `pause-all`, `resume-all` and `gelbooru-favorite-imports` were deliberately
not exercised (they affect shared state / the user's Gelbooru account).

**Exports:** `POST /api/library/exports {itemIds:[...]}` (or a selection-query descriptor) answers
**directly with the ZIP** (`200 application/zip`, `content-disposition: ...filename="panbooru.zip"`,
`content-length`, `x-panbooru-export-included`, `x-panbooru-export-omitted`). There is no job and no
polling. Empty selection `400 "Export selection is invalid"`; the web client treats `413` as "too
large". Stream it to disk (`Downloader::exportItems`).

## Workspaces

`instanceId` must match `^[A-Za-z0-9_-]{16,128}$` (else `400 "instanceId is invalid"`). The checkpoint is
**plain JSON** (`{version:1,views[],activeId,temporaryAlbums[],closed[]}`), not devalue.

| Endpoint | Request | Response |
|---|---|---|
| `GET /api/workspaces?instanceId=` | - | `{workspaces:[{id,name,updatedAt,lastAccessedAt,heldByOther}]}` |
| `POST /api/workspaces` | `{name, instanceId}` | `201 {id,name,updatedAt,lastAccessedAt,checkpoint,leaseUntil}` (creator holds the lease) |
| `GET /api/workspaces/:id?instanceId=` | - | workspace; `404 "Workspace not found"` |
| `PATCH /api/workspaces/:id` | `{name}` | `{id,name}` |
| `DELETE /api/workspaces/:id?instanceId=` | none | `{id,deleted:true}` |
| `POST .../:id/claim` | `{instanceId, takeover}` | workspace + `leaseUntil`; held elsewhere `409 WORKSPACE_NOT_HELD` |
| `POST .../:id/heartbeat` | `{instanceId}` | `{leaseUntil}` (lease about 45 s) |
| `PUT .../:id/checkpoint` | `{instanceId, updatedAt, checkpoint, release?}` | `{applied, updatedAt}`; `413` when too large |
| `POST .../:id/release` | `{instanceId}` | `{released:true}` |

## Page-data channel

Routes without a JSON endpoint are read from SvelteKit: `GET <route>/__data.json[?query]`
(`ApiClient::pageData`). The server needs a proper JSON endpoint for each of these later.

- Shape: `{"type":"data","nodes":[layoutNode, pageNode], "uses":{...}}`; each node
  `{"type":"data","data":<devalue flat array>}` (decode with `core::devalueUnflatten`).
- Layout node (all pages): `{authenticated, removalId, albums:[Album], albumSidebar:{temporary,pinned},
  savedSearches:[...]}`. `removalId` is the id for `POST /api/library/removals/:id/undo` (or null).
- Pages: `/setup` -> `{claimed}`; `/favorites?q=&sort=newest` -> `{favorites:[{id,remoteId,rating,score,postedAt,
  addedAt,tags (space string),tagList:[{name,category}],src,width,height,availability,kind,mediaType}],
  query,searched,explanation,sort:"Date added"}`; `/albums` -> `{albums}`; `/albums/<id>` -> `{album,posts
  (same item shape),query,searched,explanation,sort}`; `/saved` -> `{savedSearches}`; `/settings` ->
  `{configured, userId(secret), ...}`.
- Errors: unauthenticated -> **HTTP 200** `{"type":"redirect","status":303,"location":"/login"}` (client
  maps to `UNAUTHORIZED` and drops the session). A failing load (unknown album) is **HTTP 200** with
  the page node `{"type":"error","error":{"status":404,"message":"Album was not found"}}`
  (mapped to `NOT_FOUND`); a root `{"type":"error"}` is possible too.
- Always `cache-control: private, no-store`.

## Client-side helpers in `src/net`

- `ApiClient`: JSON calls, `pageData`, cookie jar, 401 handling; the single source of truth for the
  rules above.
- `StreamProxy` (`Api.streamUrl(path)`): loopback proxy so `QMediaPlayer` can play `/api/media/` and
  `/api/library/originals/` paths with the session cookie. Verified with `tools/stream-probe` against
  the real server: load, play, seek to 60/20/90 %, FFmpeg backend issues `Range` requests that the
  proxy forwards (206).
- `Downloader` (`Api.download`, `Api.exportItems`, `Downloads` singleton): streamed to `~/Downloads`.
