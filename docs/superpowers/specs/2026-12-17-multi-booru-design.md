# Multi-Booru: more boorus, one search

Status: approved by the owner, 17 December 2026. Built, 19 December 2026. Desktop app only.

## Why

Gelbooru has the best tags and is enough for most searches, but it is thin in some areas;
rule34.xxx has far more 3D, for example. The owner wants to:

- stay Gelbooru-first by default, with nothing about today's use getting slower or busier;
- point a search at one other booru on purpose;
- for some searches, get as many images as possible from every booru at once, with one switch and
  one search bar.

## Goals

- Any booru on the Gelbooru engine can be added by pasting its address.
- A **Multi-Booru** toggle searches every enabled booru and shows one feed without duplicates.
- One search text works everywhere. Differences in syntax and tag names are handled for the user.
- A slow or broken booru never holds up the others.

## Non-goals for this version

- Other engines (Danbooru, e621, Moebooru, Philomena) and scraped sites (Realbooru). The booru
  interface must allow them later, including one that needs a request per post.
- Adding or downloading a whole Multi-Booru search in one action.
- AI for tag matching. Finding near-duplicates (resized or re-encoded copies).
- Local folders, auto-tagging and the Compose app.

## Anti-goals

- Status text, hints, footnotes or per-booru chips in the search bar.
- Posts moving once they are on screen.
- Quietly returning broader results than asked for, such as dropping a tag a booru doesn't know.
- Per-site syntax that the user has to type.

## Name

The UI says **Booru**. "Source" is avoided because posts already have a source (the link to the
original artwork). Code and database columns keep `source`.

## Search bar

Mockup decisions, as the owner made them:

- A **layers icon** joins the filter icons at the right of the search field. Click toggles
  Multi-Booru for this view. Right-click (press and hold on touch) opens the booru menu. A tooltip
  mentions the right-click.
- **Default booru, Multi-Booru off:** the bar looks as it does today plus the muted icon.
- **Another single booru:** its icon and name sit at the left of the field. Clicking them opens the
  same menu.
- **Multi-Booru on and fine:** only the layers icon is active. No booru icons.
- **A booru failed:** its icon appears to the **left** of the layers icon, so the layers icon never
  moves. The booru icon is grey with one red diagonal slash and a clear gap around the slash, like a
  muted microphone. Several failed boorus line up to the left.
- **Failed** means the booru didn't answer, refused the request, can't express the search, or
  doesn't have one of its required tags. A booru that ran the search and found zero posts is not
  marked. One the user left out is not marked either.
- **Menu:** the Multi-Booru switch, a separator, then one row per usable booru with its icon and
  name. Boorus that are switched off or lack a required key are not listed. No footnote.
  - Multi-Booru off: the rows are a single choice, and picking one searches only that booru.
  - Multi-Booru on: the rows are check marks, and unticking one leaves it out of this search. The
    last ticked booru can't be unticked. The row shows that booru's result count, or the slashed
    icon and a retry button.
- **Hovering a tag** in a Multi-Booru search shows a small card: one row per booru with its icon and
  the tag it used. Same as typed is grey, translated is highlighted, missing is a dash. Clicking a
  row edits that booru's tag, and the correction is remembered for later searches.
- Everything appears and changes instantly, without animation.
- The layers icon is hidden while only one booru is usable, unless the view has Multi-Booru on: the
  menu and its switch stay in reach there.

## Which boorus a search uses

- Settings has one **default booru** (Gelbooru at first). A new search uses it, with Multi-Booru off.
- A view remembers its booru, its Multi-Booru state and the boorus left out. So do saved searches.
  Opening a tag from a post keeps the view's choice.
- A booru enabled later joins Multi-Booru views on their next search, not in a running one.

## Settings: Boorus

The "Gelbooru connection" section becomes **Boorus**: a list with icon, name, on/off switch and
credentials, a default choice, and **Add booru**.

- **Add:** paste an address. A table of known sites fills in name and quirks (rule34.xxx,
  safebooru.org, tbib.org, xbooru.com, hypnohub.net). For an unknown site Panbooru asks its API for
  one post. It can be saved only after such a test succeeds, with the key when the site needs one.
  The same step finds the unknown site's profile with a few more requests: the response format,
  whether `( a ~ b )` or `{a ~ b}` returns posts for two tags that both have some, and whether
  `rating:general` returns any. What isn't proven counts as unsupported. The user is asked nothing.
- Credentials are per booru in `SecretStore`. The existing Gelbooru keys stay valid.
- The booru's icon is its favicon, fetched once by the backend and stored locally. Without one, a
  letter tile.
- Removing a booru keeps every saved post. Gelbooru can be switched off but not removed. The default
  booru can't be switched off or removed until another is chosen.
- A view or saved search whose booru is off, removed or not usable in a safe workspace keeps its
  booru and shows the normal empty state with the reason and a way to pick another. It never falls
  back on its own.
- A Multi-Booru view whose boorus are all off, removed, without their key or left out shows "No booru
  left to search" with the same "Choose a booru" button.
- **A safe workspace searches Gelbooru only** (owner's decision, 18 December, for now): no other
  booru is asked there, whatever ratings it has. Its new searches use Gelbooru, a view on another
  booru says "Safe workspaces search Gelbooru only" with a "Search Gelbooru" button, and Settings'
  Boorus section says so at the top. The layers icon is hidden there, and a Multi-Booru view runs
  with Gelbooru alone, whatever boorus it leaves out.

## The feed

**Approach picked: short wait, then go.**

- Every participating booru is asked at the same time.
- The first screen waits until all have answered or a short deadline has passed after the first
  useful answer: 300 ms (`MultiFeed::kFirstScreenWaitMs`, see "Measured" below). If no booru has
  posts by then, it waits for the next answer.
- **Newest** and **Oldest** merge by upload date. A post is placed only when every booru still on
  time has a later candidate or is exhausted, so normal paging is exactly ordered.
- A late booru joins from the next unplaced position. Posts already handed to the gallery never
  move, and nothing is inserted above or between them.
- Each booru has its own position and a buffer of at least one page loaded ahead.
- **Highest score** and **Random:** the boorus take turns, each in its own order, because scores
  aren't comparable between sites.
- **A sort typed in the query** orders the feed like the matching Order choice: `sort:id:asc` as
  Oldest, `sort:id` as Newest, any other in turns. Two different orders at once (typed and Order, or
  both typed) also take turns, since it isn't known which one a booru follows.
- **Duplicates** (same md5) show once. The default booru's version wins, then the order in Settings.
  A tile keeps the key it was first shown with for as long as the feed lives, so selection, progress
  and an open viewer are unaffected. It also carries its list of copies. If a preferred copy arrives
  later, the tile stays where it is, and its tags, details, post link, notes and saving use that
  copy from then on. The post details list the other boorus as links.
- **Booru icon:** in a Multi-Booru view each tile shows, top-left on the image, the icon (corners rounded) of
  the booru whose copy it acts on, without a badge behind it. When other boorus have the post too,
  "+N" follows it. Resting the pointer there names them all.
- **Filtering comes before merging** (builder's call): every copy is checked on its own for safe
  mode, ratings and blacklist. If any copy known before the tile is shown fails, the post is left
  out. A failing copy that arrives later is ignored: it never takes over and never shows its tags.
- **Total:** no exact number exists because of the overlap. The sum of the counts is an upper bound
  and must not be shown as exact. Progress features that need a total treat it as unknown.
- A booru that fails mid-feed is marked, and the feed goes on without it. Its retry button resumes
  from its own position, under the same late-joining rule.
- The feed fails as a whole only when every booru failed. It ends when all are exhausted or failed.

**Measured** on 19 December 2026 with rating General, on safebooru.org, tbib.org and xbooru.com. Times
are from the start of the search to the booru's posts, the second JSON request included:

| Search | First booru with posts | Last booru | First screen |
|---|---|---|---|
| `scenery`, first search of a fresh app | 403 ms | 441 ms | 441 ms |
| `scenery` again | 184 ms | 201 ms | 201 ms |
| `flower`, new connections, tag not looked up yet | 382 ms | 407 ms | 407 ms |
| `water`, tag not looked up yet | 189 ms | 206 ms | 206 ms |

Every booru was in the first screen, at most 38 ms after the first with posts, so the wait stays at
300 ms. Gelbooru's own time is not known: the check had no login, and Gelbooru refused it (HTTP 401
after about 570 ms on a new connection). No site answered the bursts with 404.

## One search text, many boorus

The search text stays in Gelbooru's syntax and is translated per booru. Checked live on 17 December
2026, rule34.xxx with the owner's key:

| | safebooru.org | xbooru.com | tbib.org | hypnohub.net | rule34.xxx |
|---|---|---|---|---|---|
| OR as `{a ~ b}` | 0 results | 0 results | 0 results | 0 results | 0 results |
| OR as `( a ~ b )` | works | works | **0 results** | works | works |
| `-tag`, `id:<n`, `sort:id:asc`, `sort:random` | works | works | works | not checked | works |
| `rating:general` / `rating:safe` | both in use | both in use (found 18 December) | both in use | only safe (not rechecked) | neither, only questionable and explicit |
| Rating of a General post in XML | `q` | `q` | `q` | not checked | has none |
| `created_at`, `md5`, total, in XML | yes | yes | yes | yes | yes |
| `created_at` in JSON | no | no | no | no | no |

These older sites also answer an unknown tag with a plain empty result, not an error.

Found on 18 December 2026: the XML reply writes a General post's rating as `q`, the same letter as
Questionable; only the JSON reply names it (`general`). A booru measured to do this
(`BooruProfile::jsonRatings`) has each page that holds a `q` post asked a second time as JSON, and
the `q` ratings are taken from there. If that second answer fails, the page fails. Xbooru also
answers more than about 17 requests at once, or 5 a second after that, with HTTP 404. API requests
to boorus other than Gelbooru are therefore spaced (8 at once, then one every 250 ms), and such a
404 is asked again twice, a second apart.

So each booru has a small **profile**: API host, media hosts, response format (XML for these, JSON
for Gelbooru), OR style or none, ratings, and whether a key is required.

- **Unsupported syntax** marks the booru as failed for that search. An OR group is never flattened.
- **Ratings:** sites without Gelbooru's four ratings have `safe`, which can contain what Gelbooru
  calls Sensitive. `safe` therefore counts as **Sensitive**, and only `general` as General (owner's
  decision). A safe workspace would thus show only posts marked `general`; for now it searches
  Gelbooru only (see above). `hasGeneral` and `jsonRatings` are still measured.
- **Blacklist:** its terms are translated like other tags. A blacklisted tag that a booru doesn't
  have needs no term there. The rating and blacklist are also checked against the returned posts,
  under both the typed and the translated name.
- **Date filter:** works per booru through the existing id sampling, which is already stored per
  source.

### Tag names

For each plain tag and booru, the first match wins:

1. a correction the user made, per booru, for all later searches;
2. the same name, if the booru has posts for it;
3. the same name ignoring case, spaces, underscores and hyphens. Other characters count: `re:zero`
   keeps its colon and doesn't match `re_zero`. Of several such spellings the one with the most
   posts wins;
4. the name with a qualifier added or removed (`name` and `name_(series)`, ignoring case), never
   swapped, when exactly one candidate has the same category. Several candidates mean no match, never a guess. A
   cut candidate list never decides: when the booru lists as many names as it can, there may be
   more, so the tag counts as missing;
5. a match learned from duplicates: posts with the same md5 on two boorus show which tags go
   together. It needs at least 20 shared files with the typed tag and 20 without it. The booru's tag
   must be on 90 percent of the files with the typed tag, and the typed tag on 90 percent of the
   files with the booru's tag. Exactly one tag may qualify. A tag that already stands for another
   name, or has a different known category, is refused.

Otherwise the tag is missing. A missing required tag marks the booru as failed. A missing excluded
tag is left out, since it excludes nothing there. In an OR group, missing alternatives are left out
and the group fails only when none remain. Wildcards are sent as typed.

"The same name" wins even when that tag is rare: tbib.org has a tag `blue-sky`, so typing `blue-sky`
finds nothing with rating General there, while safebooru.org, which has no such tag, is searched for
`blue_sky`. A correction in the hover card fixes it.

**One result, one query.** The matches a booru's first page was searched with are kept for all its
pages and retries. A correction or a newer match counts from the next search on.

**Blacklist.** A search for a blacklisted tag shows its posts only when the user typed that tag. A
blacklist entry that meets the query only through a match stays active: with `saber_(fate)`
blacklisted, `saber` finds nothing on a booru where it stands for `saber_(fate)`.

**Lookups:** exact names, categories and counts come from the tag API (`s=tag&name=`, one tag per
request, because these sites ignore the batched `names=`), and candidates for steps 3 and 4 from
`autocomplete.php`. Both were checked live and work on all four keyless sites. `autocomplete.php`
matches by prefix and lists at most 10 names on each of them (19 December 2026), and the prefix
`name_(` lists the qualified names (not seen on hypnohub.net, which had none for the tag tried).
Because it goes by prefix, step 3 also asks for the name with only underscores, only hyphens and
neither, and for a name with capitals also for these in lower case. Gelbooru's tag API is asked for
20 names; its answer to the prefix `name_(` is not checked live. The destination policy therefore
allows `/autocomplete.php` as a second API path, only for boorus whose profile uses it. Gelbooru
keeps using its tag API for both.

**Speed:** results of this lookup are stored, including misses, and go stale after a while. A known
tag adds no request. For an unknown tag in the search text, the search goes out as typed while the
tag is looked up at the same time, and that booru's posts are held until the lookup is done. If it
finds a different name, that booru is searched again and the first answer is dropped. Meanwhile the
booru simply counts as late. Unknown blacklist terms don't hold anything: they are sent as typed,
checked against the returned posts, and looked up in the background for next time, with at most one
request a second per booru, so that they leave its request turns to the searches. A blacklist term
whose stored match went stale keeps that match until this lookup replaces it. When the lookup of a
stale match fails, searches keep using that match too, and it is tried again after the usual pause. Learning from
duplicates never sends a request of its own.

**Suggestions** while typing come from the view's booru, or from the default booru when Multi-Booru
is on.

## Post identity

Today most of the app identifies a post by its bare id: results, viewer, selection, progress,
ratings and notes. Ids from different boorus collide, so this has to change first.

- A post's key is booru plus id. Gelbooru posts keep their bare id as the key, so stored workspaces
  stay valid. Others use `<booru>:<id>`. Outside the booru layer the key is opaque.
- Saved posts already store `source` and `remote_id`. The same file from two boorus already shares
  one stored file.
- A post counts as saved when the same file is saved from any booru, also in a search on a single
  booru. Saving it then uses the existing item and creates no second one. This needs the md5 stored
  and indexed per saved item, filled in for existing items by a migration from what is already known
  locally (file names, search results, or hashing the original in the background).
- If the library already holds two items for one file, actions apply to the item from the shown
  copy's booru, else to the older one. Existing items are not merged.
- Links to the post page, notes, sidecars and manifests use the post's own booru.

## Networking and safety

- Everything still goes through `SafeFetcher`: HTTPS only, no redirects, checked and pinned DNS
  answers, no private addresses.
- The allow-list becomes per booru. A user-added booru may use the host the user typed for its API,
  and that host and its subdomains for media. No booru can use another booru's hosts.
- Credentials are only ever sent to the booru they belong to.
- Rate limiting and backoff are per booru, so one busy site doesn't pause the rest. The fixed
  Gelbooru Referer is sent only to Gelbooru.
- URLs and keys still never reach QML. New key names get redaction tests.

## Whole-search actions

Adding or downloading a whole search works for any single booru. In a Multi-Booru search these
actions are not offered in this version (owner's decision); selecting loaded posts and acting on them
works as usual. A later version can cover every booru in one action, with duplicates skipped and
limits counted in total.

## Approaches considered for the feed

| | Trade-off |
|---|---|
| Wait for every booru | Perfect order, but as slow as the slowest booru. |
| **Short wait, then go (picked by the owner)** | Fast, and nothing jumps. A late booru's newest posts can sit lower than they should. |
| Default booru first, the rest after it | Fast, but pushes the other boorus' posts down, against the purpose of the search. |
| Round robin for every sort | Rejected: newest-first would not be newest first. Used only for score and random. |

## Build order

Each step works on its own, and Gelbooru-only use stays unchanged throughout:

1. Post keys, and a booru interface with Gelbooru behind it. No visible change.
2. Booru profiles, per-booru networking, Settings, searching a single other booru.
3. The Multi-Booru feed with duplicates, the toggle, the menu and failed boorus.
4. Tag matching steps 1 to 4 with the hover card, then learning from duplicates.

## Testing

- Merging, duplicate handling, query translation and tag matching are pure functions in `src/core`
  with unit tests, including late, failing, exhausted and empty boorus in every order.
- Recorded responses from each known site. No test uses the network.
- Policy tests for per-booru hosts and for credentials going only to their own booru.
- The migration is tried on a copy of the library first. Old workspaces and saved searches load as
  Gelbooru with Multi-Booru off.

## Left to the builder

Class and table names, cache lifetimes, buffer sizes, and how the interface is split.
