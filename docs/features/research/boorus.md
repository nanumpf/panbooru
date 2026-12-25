# Booru sources: research for additional adapters

Research date: 2026-12-01. Panbooru read from Gelbooru only when this was written; since December 2026 it also reads Gelbooru-engine boorus (section 1.1; read-only: search, tags,
autocomplete, posts, favorites import). This note lists other image boorus that could become
sources, grouped by engine, with API facts, size, restrictions and a recommendation.

**How facts were gathered.** Three kinds of evidence, marked inline:

- **[doc]**: the site's or project's own API documentation, linked.
- **[probe]**: a single anonymous read request made on 2026-12-01 with a plain `curl`
  (custom User-Agent, no cookies, no key). Shows what an anonymous client gets *today*, which
  is often not what the docs say.
- **[3rd]**: third-party client libraries or wrappers; weaker, treat as unverified.

Anything not covered by one of these is marked **unverified**. Traffic figures are
[Similarweb](https://www.similarweb.com/) estimates for October 2026 (fetched 2026-12-01) and are
**estimates**; they also count HTML page views, not API use. Post counts are from the APIs where
they return one, otherwise from the newest post id (an upper bound, since ids include deleted posts).

---

## 1. Summary table

| Site | Engine | Content | Size (posts) | Traffic (SW, Oct 2026, est.) | Anonymous API today [probe] |
|---|---|---|---|---|---|
| gelbooru.com | Gelbooru 0.2.x (modified) | anime, all ratings | ~15.4M newest id | #2,634 global, 7.9M visits | **No**: HTTP 401 without `api_key`/`user_id` |
| rule34.xxx | Gelbooru 0.2.x | all fandoms, NSFW | unverified (no anon count) | **#115 global, 112M visits** | **No**: "Missing authentication" |
| safebooru.org | Gelbooru 0.2.x | anime, SFW-leaning | 7.13M (API count) | #27,009, 1.2M | Yes |
| tbib.org | Gelbooru 0.2.x | aggregator/mirror of other boorus | 19.8M (API count) | not measured | Yes |
| xbooru.com | Gelbooru 0.2.x | western/hentai, NSFW | 893K (API count) | not measured | Yes |
| hypnohub.net | Gelbooru 0.2.x | hypnosis niche, NSFW | 254K (API count) | not measured | Yes |
| realbooru.com | Gelbooru 0.2.x | real-life photos, NSFW | unverified | not measured | **API switched off** by the operator |
| rule34.us | Gelbooru-style (unverified engine) | NSFW | 13.8M ("Serving 13,783,711 posts") | #5,193, 5.2M | unverified |
| danbooru.donmai.us | Danbooru 2 | anime, all ratings | 12.62M (`/counts/posts.json`) | #1,421 (donmai.us), 14.1M | Yes, 2-tag limit |
| safebooru.donmai.us | Danbooru 2 (same DB, rating:g filter) | anime, SFW | subset of Danbooru | (in donmai.us) | **Cloudflare challenge** to curl |
| aibooru.online | Danbooru 2 fork | AI-generated images | 187K (`/counts/posts.json`) | not measured | Yes |
| e621.net | e621ng (Danbooru 2 fork) | furry, all ratings | ~6.9M newest id | #1,149, 17.6M | Yes, but **explicit file URLs are `null`** anonymously |
| e926.net | e621ng | furry, SFW mirror of e621 | subset | (in e621) | **Cloudflare challenge** to curl |
| yande.re | Moebooru | anime, high-res scans | 1.09M (API count) | #19,143, 1.5M | Yes |
| konachan.com / .net | Moebooru | anime wallpapers | 337K / 214K (.net = SFW) | #41,685, 608K | Yes |
| derpibooru.org | Philomena | MLP, all ratings | 3.52M (`total`, "everything" filter) | #15,546, 1.9M | Yes (docs page behind Anubis bot wall) |
| furbooru.org | Philomena | furry | 408K (`total`, default filter) | not measured | Yes |
| ponybooru.org | Philomena | MLP | 2.87M (`total`) | not measured | Yes |
| twibooru.org | Philomena fork (API v3) | MLP | 3.15M (`total`) | not measured | Yes |
| manebooru.art | Philomena | MLP | unverified | not measured | HTTP 500 at probe time |
| rule34.paheal.net | Shimmie2 2.12 | all fandoms, NSFW | 6.61M (API count) | #5,143 (paheal.net), 5.6M | Yes |
| chan.sankakucomplex.com | proprietary (Sankaku) | anime + NSFW, AI | unverified | #8,262 (sankakucomplex.com), 2.9M | Yes via `sankakuapi.com` |
| zerochan.net | proprietary | anime, SFW wallpapers/scans | ~4.74M newest id | #21,392, 1.8M | Yes, needs User-Agent with username |
| anime-pictures.net | proprietary | anime, high quality | unverified | #59,190, 444K | **Cloudflare challenge** to curl |
| szurubooru instances | szurubooru | self-hosted | per instance | n/a | depends on instance rank config |
| Hydrus (adjacent) | not a booru | local client | n/a | n/a | local Client API only |

Skipped on purpose: sites focused on sexualised depictions of minors (e.g. Lolibooru,
allthefallen); they are a legal liability for any client that ships a default source list.

### 1.1 Checked on 17 December 2026 (for the booru support in Panbooru)

These facts come from live requests while building support for Gelbooru-engine boorus. They
replace the earlier probes where they differ.

- `safebooru.org`, `tbib.org`, `xbooru.com` and `hypnohub.net` answer without a key. `rule34.xxx`
  needs one. Its API host is `api.rule34.xxx`, but `https://api.rule34.xxx/autocomplete.php?q=`
  answers without one.
- XML posts carry `created_at`, `md5` and `<posts count="N">`. JSON lacks `created_at` and the
  count. Empty numbers come as `score=""`.
- The tag API honors `name=` and **ignores `names=` and `orderby`, returning unrelated tags**.
  `autocomplete.php?q=` returns `[{"label":"hatsune_miku (115182)","value":"hatsune_miku"}]`,
  without categories.
- OR is written `( a ~ b )`. TBIB returns 0 for every OR form. `rating:general` exists on
  safebooru.org and tbib.org, not on xbooru.com or hypnohub.net.
- Media directories are numbers on most sites (`/images/4449/<file>`) and two hex pairs on
  hypnohub.net (`/images/b1/2e/<file>`). TBIB's file names are not the md5. xbooru.com serves from
  `img.xbooru.com` too.
- A missing key answers `<error>Missing authentication. ...</error>` (XML) or a bare JSON string,
  with HTTP 200.
- All of them serve `/favicon.ico` as `image/x-icon`.
- `rule34.xxx`, checked with a key: XML has the same attributes as the others (`created_at`,
  `md5`, `count`). `( a ~ b )` works (an exact union) and `{a ~ b}` returns 0. `-tag`, wildcards,
  `id:<n`, `sort:id`, `sort:score`, `id=`, `name=` and notes work. A wrong key gives the same
  `<error>` as a missing one. Media comes from `api-cdn.rule34.xxx` and `api-cdn-mp4.rule34.xxx`,
  in numbered directories, with or without a Referer. About a sixth of the file names are not the
  md5.
- `rule34.xxx` rates posts only questionable or explicit: `rating:safe`, `rating:general` and
  `rating:sensitive` all return 0. Its search index lags behind the posts: excluding questionable
  and explicit returned 31 posts whose own rating is `q`. Panbooru therefore checks ratings on the
  reply, and rule34.xxx is not available in safe workspaces.
- `sort:random:<n>` repeated its order on every site, except once on rule34.xxx, where two
  identical requests differed. Plain `sort:random` usually differs. Panbooru always sends the seed
  and drops posts by key instead of relying on the order.

---

## 2. Engines and what one adapter unlocks

### 2.1 Gelbooru 0.2.x ("dapi") — already implemented

**One adapter → many sites.** Every site in this group answers the same
`index.php?page=dapi&s=post&q=index` request shape [doc: Gelbooru API wiki
id 18780](https://gelbooru.com/index.php?page=wiki&s=view&id=18780), [doc: rule34.xxx
api](https://api.rule34.xxx/), [doc: safebooru.org help](https://safebooru.org/index.php?page=help&topic=dapi).
Panbooru's `GelbooruClient` hardcodes `https://gelbooru.com/index.php`; making the base URL and a
small per-site quirk table configurable is the cheapest win of this whole document.

| Aspect | Facts |
|---|---|
| Endpoints | posts `s=post&q=index` (`tags`, `limit`, `pid`, `id`, `cid`, `json=1`); deleted `deleted=show&last_id=`; tags `s=tag&q=index` (`name`, `names`, `name_pattern`, `orderby`, `order`, `after_id`); comments `s=comment&q=index&post_id=`; users [doc Gelbooru] |
| Format | XML default, JSON with `json=1` [doc] |
| Auth | `api_key` + `user_id` query params from the account options page [doc]. **Gelbooru and rule34.xxx now reject anonymous requests** [probe: 401 / "Missing authentication"]. rule34.xxx: one key per person, keys can be revoked [doc] |
| Rate limits | Gelbooru: throttled, no numbers; past Patreon supporters unlimited [doc]. rule34.xxx: "may be changed at any time", unlimited keys only for large public projects [doc]; measured 2026-12-21 with a key: 60 API requests (posts and tags alike, not `autocomplete.php` or media) per 60 s window, then 429 without `Retry-After` until the window ends; refused requests don't lengthen it [probe]. Panbooru stays at 90 % of that and waits a whole minute after a 429 (`BooruProfile::apiPerMinute`). Others: none documented |
| Page size | `limit` hard max 1000 on rule34.xxx and safebooru.org [doc]; Gelbooru default 100 |
| Total count | Yes in XML `<posts count="…">`; Gelbooru JSON wraps it as `@attributes.count` (Panbooru already parses this). **safebooru.org JSON is a bare array without a count** [probe]; use XML there |
| Tag categories | Tag API `type`: 0 general, 1 artist, 3 copyright, 4 character, 5 metadata (Panbooru's `tagCategory()`); 6 deprecated on Gelbooru. rule34.xxx adds `fields=tag_info` to inline tag types per post [doc], in JSON only (`tag_info: [{tag, count, type}]`, `type` spelled out: `tag`, `artist`, `copyright`, `character`, `metadata`); JSON has no total count and no `created_at`, so Panbooru keeps XML for searches and asks `fields=tag_info` for a post's (viewer) or a download batch's tags; `id:` inside an OR group returns only that post, so posts can't be batched by id [probe 2026-12-21]. Posts otherwise carry a flat `tags` string |
| Autocomplete | Gelbooru: tag API with `name_pattern` + `orderby=count` (what Panbooru does). rule34.xxx/safebooru.org: unofficial `autocomplete.php?q=` returning `[{label,value}]` [doc rule34.xxx; probe safebooru]. The tag API on safebooru.org **ignored `json=1` and `orderby`** [probe] |
| Ratings | Gelbooru: `general/sensitive/questionable/explicit`. Older forks: `s/q/e` in XML. safebooru.org returned `rating="q"` in XML but `"general"` in JSON for the same post [probe], so normalise per site and per format |
| Hashes / files | `md5` (XML) or `hash` (JSON), `file_url`, `sample_url`, `preview_url`, `directory`/`image` [probe] |
| Parent/child, pools | `parent_id`, `has_children` [probe]. No pool API in dapi |
| Score / source | `score` (often empty on safebooru.org), `source` [probe] |

Sites: gelbooru.com, rule34.xxx, safebooru.org, tbib.org, xbooru.com, hypnohub.net, realbooru.com
(API offline: "API offline because apparently it is broken… shut off indefinitely" [probe]),
plus the free-hosted booru.org network (old Gelbooru 0.1 fork; the dapi path returned 404 on
`safe.booru.org` [probe], so treat booru.org as **not** covered). rule34.us looks Gelbooru-like but
its API is **unverified**.

### 2.2 Danbooru 2 (and the e621ng fork)

**One adapter → Danbooru, Safebooru (donmai), AIBooru, other Danbooru 2 instances; e621/e926 need a
sub-variant** because e621ng changed the post JSON.

| Aspect | Danbooru [doc: help:api](https://danbooru.donmai.us/wiki_pages/help:api), [api:posts](https://danbooru.donmai.us/wiki_pages/api:posts) | e621 / e926 |
|---|---|---|
| Endpoints | `/posts.json`, `/tags.json`, `/pools.json`, `/autocomplete.json`, `/counts/posts.json`; `.json` or `.xml` suffix | `/posts.json`, `/tags.json`, `/tags/autocomplete.json`, `/pools.json` [probe for posts and autocomplete] |
| Auth | `login` + `api_key` params or HTTP Basic [doc]; optional for reads | username + API key via HTTP Basic [3rd: rs621, ZestyAPI]; optional for reads |
| User-Agent | not required | **required**, descriptive, include your e621 username; missing UA → 403 [3rd quoting e621 help] |
| Rate limits | reads 10 req/s global, ~1 req/s recommended for long sessions; shared per IP; `x-rate-limit` header [doc] | hard 2 req/s, sustain ≤1 req/s; 429/503 on excess [3rd quoting e621 help; official page returned 402 to our fetcher] |
| Search limits | anonymous 2 tags, Member 3, Gold/Platinum unlimited; max page 1,000 (5,000 for Gold+); deeper paging via `page=b<id>`/`a<id>`; over the limit → HTTP 410 [doc: help:users](https://danbooru.donmai.us/wiki_pages/help:users); 3-tag anonymous search → HTTP 422 `TagLimitError` [probe] | unverified tag limit (historically 40) |
| Page size | `limit` max 200 on posts [doc] | max 320 [3rd] |
| Total count | not in `/posts.json`; separate `/counts/posts.json?tags=` returns `{"counts":{"posts":N}}` [probe] | not in `/posts.json` [probe]; unverified elsewhere |
| Ratings | `g/s/q/e` [doc] | `s/q/e` [probe] |
| Tag categories | `tag_string_general/artist/copyright/character/meta` on each post; category ids 0 general, 1 artist, 3 copyright, 4 character, 5 meta [doc; probe autocomplete returned `category:4` for hatsune_miku] | probe on 2026-12-01 returned **a flat `tags` array** on posts (older e621 API grouped tags by category; this changed or varies, **verify before building**). Tag/autocomplete category ids seen: 0 general, 1 artist, 4 character, 5 species [probe]; 3 copyright, 7 meta, 8 lore from memory, **unverified** |
| Autocomplete | `/autocomplete.json?search[query]=…&search[type]=tag_query` returns label, value, category, post_count, antecedent (alias) [probe] | `/tags/autocomplete.json?search[name_matches]=…` with category, post_count, antecedent_name [probe] |
| Parent/child, pools | `parent_id`, `has_children`, `has_active_children` [doc]; `/pools.json` | `relationships.parent_id/children`, `pools` array on post [probe] |
| Hash / files | `md5`, `file_url`, `large_file_url`, `preview_file_url`, plus `media_asset.variants` (180/360/720/sample/original) — "only shown if visible to user" [doc, probe] | `files.meta.md5`, `files.original.url`, `files.sample.jpg/webp`, `files.preview.jpg/webp` [probe]. **Anonymous: `url` is `null` for rating:e posts** while md5 is given [probe]; login (with the account's blacklist settings) is needed to see them |
| Score / source | `score`, `up_score`, `down_score`, `fav_count`, `source` (single string), `pixiv_id` [doc] | `stats.score.{up,down,total}`, `fav_count`, `sources` (array) [probe] |
| Restrictions | Cloudflare in front; `danbooru.donmai.us` passed a plain curl, `safebooru.donmai.us` served a Cloudflare JS challenge [probe] | Cloudflare; e621.net passed, e926.net served a challenge [probe] |

Danbooru's Safebooru is the same database restricted to `rating:g`; in a Danbooru adapter it is
just a different host or an implicit `rating:g` filter.

### 2.3 Moebooru (Danbooru 1 lineage)

**One adapter → yande.re, konachan.com, konachan.net** (and other Moebooru instances, e.g.
unverified: sakugabooru.com).

| Aspect | Facts [doc: yande.re/help/api](https://yande.re/help/api) unless marked |
|---|---|
| Endpoints | `/post.json|xml` (`tags`, `limit` ≤100, `page`), `/tag.json` (`name`, `name_pattern`, `order=count`, `limit`), `/pool.json`, `/pool/show.json?id=` |
| Auth | `login` + `password_hash` (SHA1 of salted password); not needed for reads |
| Rate limits | none documented; 421 "User Throttled" / 503 on overload |
| Total count | XML `<posts count="…" offset="…">` [probe]; JSON array has no count |
| Fields | `md5`, `file_url`, `sample_url`, `jpeg_url`, `preview_url`, `rating` (s/q/e), `score`, `source`, `parent_id`, `has_children`, `file_size`, `created_at` (unix) [probe] |
| Tag categories | `tag.json` `type`: 0 general, 1 artist, 3 copyright, 4 character, (5 circle and 6 faults on yande.re: **unverified**) [doc lists 0/1/3/4] |
| Autocomplete | no dedicated endpoint; use `tag.json?name_pattern=…&order=count` (unverified that `name_pattern` is honoured on every instance) |
| Notes | konachan.net is the SFW mirror of konachan.com (214K vs 337K posts [probe]). File URLs embed tags in the filename |

### 2.4 Philomena (Derpibooru family)

**One adapter → Derpibooru, Furbooru, Ponybooru, Manebooru, (Twibooru with small changes).**
This is the most different engine: query language is its own (comma = AND, `||` OR,
field searches like `score.gt:100`), ratings are ordinary tags, and visibility is driven by
**filters**.

| Aspect | Facts |
|---|---|
| Endpoints | `/api/v1/json/search/images?q=&page=&per_page=&sf=&sd=&filter_id=&key=`, `/api/v1/json/images/:id`, `/api/v1/json/search/tags`, `/api/v1/json/search/galleries` [probe; 3rd for params] |
| Docs | [derpibooru.org/pages/api](https://derpibooru.org/pages/api) is behind an Anubis bot wall [probe]; furbooru docs returned 501 to our fetcher. Parameter list from search snippet of the docs: `key, filter_id, page, per_page, q, sd, sf` |
| Auth | optional `key` (from account page); `filter_id` overrides the filter for unauthenticated use [doc snippet] |
| Page size | `per_page` default 25, max 50 [doc snippet] |
| Rate limits | **unverified** (docs unreachable) |
| Total count | yes, `total` in every search response [probe] |
| Ratings | tags: `safe`, `suggestive`, `questionable`, `explicit`, plus `semi-grimdark`, `grimdark`, `grotesque` (from site knowledge, **unverified** list) |
| Tag categories | tag search returns `category` strings (e.g. `character`), plus `namespace`, `aliases`, `implied_by_tags` [probe]. Image JSON gives `tags` (names) and `tag_ids` only, no per-tag category |
| Autocomplete | `/autocomplete/compiled` returns a binary prefix index (seen [probe]); a JSON `/autocomplete/tags?term=` returned an error page [probe]. Use `search/tags?q=name:prefix*` instead |
| Hash / files | `sha512_hash`, `orig_sha512_hash` (no md5), `representations` map (`full`, `large`, `medium`, `small`, `thumb`, …), `view_url`, `format`, `mime_type` [probe] |
| Score / source | `score`, `upvotes`, `downvotes`, `faves`, `wilson_score`, `source_urls` (array) [probe] |
| Relations | `duplicate_of`; no parent/child; galleries instead of pools |
| Filters | default filter hides some content for anonymous users. Derpibooru filter 56027 ("Everything", id from memory, **unverified** but the probe returned 3.52M vs 2.51M for `safe`) |
| Twibooru | forked API at `/api/v3/search/posts` returning `{posts,total}` [probe] |

### 2.5 Shimmie2

**One adapter → rule34.paheal.net and other Shimmie2 sites** (many small fan boorus). Shimmie2 is
modular PHP; which APIs exist depends on enabled extensions ([github.com/shish/shimmie2](https://github.com/shish/shimmie2)).

| Aspect | Facts |
|---|---|
| Danbooru-1-compatible API | `/api/danbooru/find_posts?tags=&limit=&page=` returns XML `<posts count="…">` with `id, md5, file_url, preview_url, rating, tags, source, score, author, date` [probe on paheal] |
| Autocomplete | `/api/internal/autocomplete?s=fox` returns `{tag:{count}}` JSON [probe] |
| Ratings | `s/q/e`, `?` = unrated (paheal posts mostly `?`) [probe] |
| Tag categories | optional extension; paheal tags are case-sensitive mixed-case names with no category in the API [probe] |
| Parent/child, pools | extensions (relationships, pools) exist; not exposed in the danbooru-compat API (**unverified** per site) |
| Docs | paheal's `wiki/api` page is empty [fetch]; there is little official API documentation |

### 2.6 Szurubooru (self-hosted)

**One adapter → any user's own szurubooru server.** Not a public site; interesting for users who
self-host. [doc: API.md](https://github.com/rr-/szurubooru/blob/master/doc/API.md)

- `GET /api/posts/?offset=&limit=&query=&fields=` → `{query, offset, limit, total, results}`.
- Auth: HTTP Basic `user:password` or `Authorization: Token base64(user:token)`; anonymous rights
  depend on the server's rank config.
- Post: `safety` = `safe/sketchy/unsafe`, `checksum` (SHA1), `checksumMD5`, `contentUrl`,
  `thumbnailUrl`, `tags` (with `category`), `relations`, `pools`, `score`, `favoriteCount`, `source`.
- Tag categories are **user-defined** (name, colour, order), so an adapter must map them dynamically.
- No autocomplete endpoint; use `/api/tags/?query=prefix*`.

### 2.7 Proprietary engines (one adapter per site)

| Site | API facts | Restrictions |
|---|---|---|
| **Sankaku** (chan.sankakucomplex.com) | `https://sankakuapi.com/v2/posts/keyset?limit=&tags=` answered anonymously with `{meta:{next,prev}, data:[…]}` (cursor paging, no total) [probe]. Post ids are opaque strings; fields include `md5`, `rating` (s/q/e), `file_url`, `sample_url`, `preview_url`, `parent_id`, `has_children`, `total_score`, `fav_count`, `source`, `tags` with `type` [probe]. `/tags?name=` returns tag objects with numeric `type` (3 copyright, 4 character seen) and `post_count` [probe]. The older `capi-v2.sankakucomplex.com` host now 403s [probe]. Login via access token or password [3rd: zerex290/sankaku](https://zerex290.github.io/sankaku/authorization) | File URLs are **signed and expire** (`?e=…&expires=…&token=…`) [probe], so the backend must fetch them promptly and never cache URLs. Undocumented, has changed hosts several times; premium-gated features. High maintenance risk |
| **Zerochan** | `/{tag}?json`, `/{tag1},{tag2}?json`, `/{id}?json`, `/?p=&l=&s=id|fav&json`; `l` 1–250 [doc: zerochan.net/api](https://www.zerochan.net/api) | User-Agent must contain project name **and a Zerochan username**; 60 req/min, chronic excess → ban [doc]. Probe: JSON body starts with `{\n{` and has HTML appended, i.e. **not valid JSON** without cleanup [probe]. Fields seen: `id`, `width`, `height`, `md5`, `thumbnail`, `source`, `tag` (primary), `tags` (names, no categories) [probe]. No ratings (SFW site). Tags use Title Case with spaces |
| **Anime-Pictures** | JSON API under `api.anime-pictures.net/api/v3/…` (**unverified**; docs page 403) | Cloudflare challenge to curl [probe]; effectively needs a browser session. Not recommended |

### 2.8 Adjacent: Hydrus Network

Hydrus is a local, desktop media manager with tag repositories, not a website. It exposes a local
**Client API** (HTTP on localhost, access-key header) that can search files by tags and stream
files. It would be an "import from / browse my Hydrus" feature, not an upstream source, and its
model (namespaced tags such as `character:`, no ratings by default, SHA256 hashes) differs from all
boorus above. Hydrus also ships downloaders for most sites in this list, which is a useful
cross-check of their APIs. (API details from general knowledge, **unverified** here.)

---

## 3. Content focus and restrictions at a glance

| Site | Focus | Ratings scheme | Notable restrictions |
|---|---|---|---|
| Gelbooru | anime, everything | general/sensitive/questionable/explicit | API key mandatory now [probe] |
| rule34.xxx | all fandoms, porn | s/q/e (unverified exact strings) | API key mandatory; one key per person; largest traffic by far |
| safebooru.org | anime, intended SFW | same field as Gelbooru, inconsistent between XML/JSON | count only in XML |
| tbib.org | "The Big ImageBoard", mirror of other boorus | Gelbooru | duplicates content of others |
| xbooru, hypnohub | NSFW niches | s/q/e | none seen |
| realbooru | real people, porn | — | API disabled by operator [probe] |
| Danbooru | anime, everything; strict upload quality | g/s/q/e | 2-tag anonymous limit, 1,000-page cap, Cloudflare |
| Safebooru (donmai) | Danbooru rating:g | g | Cloudflare challenge to non-browsers [probe] |
| e621 | furry, everything | s/q/e | User-Agent rule, 2 req/s, explicit file URLs hidden from anonymous [probe] |
| e926 | furry SFW | s | Cloudflare challenge [probe] |
| yande.re | anime high-res scans | s/q/e | none seen |
| Konachan | anime wallpapers | s/q/e | .net is SFW |
| Derpibooru, Ponybooru, Twibooru, Manebooru | My Little Pony | rating tags | filter system; docs behind bot wall |
| Furbooru | furry | rating tags | as above |
| rule34.paheal | all fandoms, porn | mostly unrated | case-sensitive tags, no categories |
| Sankaku | anime + porn + AI | s/q/e | signed expiring URLs, undocumented, premium features |
| Zerochan | anime art, SFW | none | username in UA, 60/min, broken JSON |
| Anime-Pictures | anime art | erotic flag (unverified) | Cloudflare challenge |

ToS note: rule34.xxx and Gelbooru tie API access to a personal key and reserve the right to
revoke it; e621 and Zerochan require identifying User-Agents. Panbooru's existing approach
(user-supplied key in `SecretStore`, never logged) fits all of them; the User-Agent should be
configurable per source and may need the user's site username (e621, Zerochan), which is a
non-secret but still personal value.

---

## 4. Recommendation

Ranked by value per adapter for a Gelbooru-first app:

1. **Generalise the Gelbooru adapter to "Gelbooru 0.2 dapi" with a per-site profile** (base URL,
   auth required?, JSON-has-count?, rating vocabulary, autocomplete endpoint). Unlocks
   **rule34.xxx** (by far the highest-traffic booru, ~112M visits/month est.), safebooru.org,
   tbib, xbooru, hypnohub with almost no new code. Highest value, lowest cost.
2. **Danbooru 2 adapter**: Danbooru (12.6M curated posts, best tag data, real autocomplete with
   aliases, pools, counts endpoint) plus Safebooru-donmai and AIBooru. Must handle the 2-tag
   anonymous limit (surface it in the UI, or let the user add an account key) and the separate
   count request.
3. **e621 as a Danbooru sub-variant**: largest furry booru (17.6M visits est.). Different post
   shape, strict UA and rate rules, and anonymous users do not get explicit file URLs, so
   credentials matter more here than anywhere else.
4. **Moebooru adapter**: yande.re + Konachan. Small code, clean API, high image quality; modest
   traffic.
5. **Philomena adapter** (optional, audience-dependent): Derpibooru, Ponybooru, Twibooru,
   Furbooru. Different query language and sha512 hashes; worth it only if pony/furry users ask.

Defer: Sankaku (fragile, expiring URLs), Zerochan (UA/username rules, malformed JSON, no ratings),
Anime-Pictures (Cloudflare), Shimmie2/paheal (weak metadata), Realbooru (API off). Szurubooru is a
nice self-hosting extra once the seam exists.

### What the adapter seam must abstract

| Concern | Variation across engines | Suggested seam |
|---|---|---|
| Query language | space-separated tags + metatags (Gelbooru/Danbooru/Moebooru/e621), comma-separated with boolean ops (Philomena), named-token syntax (szurubooru), comma list in URL path (Zerochan) | adapter translates a small neutral query (include/exclude tags, rating set, sort, id range) and offers a raw passthrough |
| Paging | `pid` page (Gelbooru), `page` + `b<id>/a<id>` (Danbooru/e621), `page` (Moebooru, Philomena), `offset` (szurubooru), opaque cursor (Sankaku). Page caps: Danbooru 1,000 pages anonymous | cursor object owned by the adapter; prefer id-based cursors for deep paging |
| Page size | 100/1000 Gelbooru-family, 200 Danbooru, 320 e621, 100 Moebooru, 50 Philomena, 250 Zerochan | per-adapter max |
| Total count | in-response (Gelbooru XML/JSON `@attributes`, Moebooru XML, Philomena, szurubooru), separate call (Danbooru `/counts/posts.json`), none (e621, Sankaku, Zerochan) | `std::optional` count plus "has more" flag |
| Ratings | Gelbooru 4 words; Danbooru g/s/q/e; e621/Moebooru/Sankaku s/q/e; Philomena rating *tags* (7 incl. grimdark/grotesque); szurubooru safe/sketchy/unsafe; Shimmie `?` unrated; Zerochan none | map to Panbooru's existing `general/sensitive/questionable/explicit` plus `unknown`; keep the raw value. Note s/q/e "s" means *safe* (≈ general+sensitive), which has no exact 4-level mapping |
| Tag categories | numeric ids that differ (Gelbooru 5 = metadata; e621 5 = species, 7 = meta, 8 = lore), strings (Philomena), user-defined (szurubooru), none (paheal, Zerochan); per-post grouped (Danbooru `tag_string_*`) vs flat + separate lookup (Gelbooru, Moebooru, e621 as probed) | adapter returns `{name, category}` with a neutral enum (general, artist, copyright, character, species, meta, lore, other) and a raw category label; batch tag lookup when posts are flat |
| Tag naming | lowercase_underscore (most), "lower case with spaces" (Philomena), Title Case (Zerochan), case-sensitive (paheal) | adapter-provided display/normalise functions |
| Autocomplete | tag search with pattern (Gelbooru), `autocomplete.php` (rule34/safebooru), `/autocomplete.json` with aliases (Danbooru), `/tags/autocomplete.json` (e621), tag search (Moebooru, Philomena, szurubooru), dict JSON (Shimmie) | one `suggest(prefix)` returning name, category, count, optional alias-from |
| Media | md5 (most), sha512 (Philomena), sha1+md5 (szurubooru); variant sets differ (preview/sample/original, Danbooru variants list, Philomena representations); URLs may be null (e621 anonymous, Danbooru hidden posts) or expire (Sankaku) | variant list `{kind, url, w, h}` resolved by the backend at fetch time; hash with algorithm tag; treat null as "not visible to this account" |
| Score / votes | single `score` (Gelbooru, Moebooru, Shimmie), up/down/total (Danbooru, e621, Philomena), favs separately | `score` plus optional up/down/favs |
| Sources | single string (Gelbooru, Danbooru, Moebooru), array (e621 `sources`, Philomena `source_urls`) | list of URLs |
| Relations | `parent_id`/`has_children` (Gelbooru, Danbooru, Moebooru, Sankaku), `relationships` (e621), `duplicate_of` (Philomena), `relations` (szurubooru) | optional parent id + child ids |
| Pools / galleries | Danbooru/e621/Moebooru pools, Philomena galleries, szurubooru pools, none in Gelbooru dapi | optional capability flag |
| Auth | api_key+user_id params (Gelbooru), login+api_key / Basic (Danbooru, e621), login+salted password_hash (Moebooru), `key` param (Philomena), Basic/Token (szurubooru), token (Sankaku) | per-adapter credential schema stored in `SecretStore`; capability "anonymous allowed?" |
| Politeness | Danbooru 10/s (1/s sustained), e621 2/s (1/s sustained), Zerochan 60/min, Gelbooru/rule34 unspecified throttling; required UA formats | per-host token bucket in `SafeFetcher` and per-adapter UA template |
| Bot walls | Cloudflare challenges (safebooru.donmai.us, e926, anime-pictures), Anubis (derpibooru docs) | detect HTML-challenge responses and report "blocked" instead of a parse error |

Sources (in addition to the inline links): Similarweb site pages for
[gelbooru.com](https://www.similarweb.com/website/gelbooru.com/),
[rule34.xxx](https://www.similarweb.com/website/rule34.xxx/),
[donmai.us](https://www.similarweb.com/website/donmai.us/),
[e621.net](https://www.similarweb.com/website/e621.net/),
[sankakucomplex.com](https://www.similarweb.com/website/sankakucomplex.com/),
[derpibooru.org](https://www.similarweb.com/website/derpibooru.org/),
[yande.re](https://www.similarweb.com/website/yande.re/),
[zerochan.net](https://www.similarweb.com/website/zerochan.net/),
[konachan.com](https://www.similarweb.com/website/konachan.com/),
[paheal.net](https://www.similarweb.com/website/paheal.net/),
[anime-pictures.net](https://www.similarweb.com/website/anime-pictures.net/),
[safebooru.org](https://www.similarweb.com/website/safebooru.org/),
[rule34.us](https://www.similarweb.com/website/rule34.us/);
e621 rate-limit/UA wording via [rs621](https://docs.rs/crate/rs621/latest) and
[ZestyAPI](https://github.com/re621/ZestyAPI) (official e621 help page returned HTTP 402 to our
fetcher); [Wikipedia: Imageboard](https://en.wikipedia.org/wiki/Imageboard) for background.
