# Find on Gelbooru

Status: draft for approval, 22 December 2026. No code.

## Why

"Where is this from?" You have an image without its post: a re-upload, a screenshot, a crop,
something a friend sent. Panbooru should find its Gelbooru post, so you get the artist, the tags and
usually a better file, without leaving the app.

Decided by the owner: the search covers all of Gelbooru, it finds *this* image (not similar ones),
and SauceNAO does the matching. Everything marked **(call)** below is a proposal to confirm.

## Goals, non-goals, anti-goals

- Goal: from an image to its Gelbooru post in one drop or paste.
- Goal: the exact file is found without sending the image anywhere.
- Non-goal: similar images, by character or style. That needs an index of our own; the library-only
  design stays in [visual-search.md](../../features/visual-search.md).
- Non-goal: looking up many images at once, folder import and auto-tagging. They can reuse this
  client later ([local sources](../../features/local-sources-and-autotagging.md), phase 2).
- Non-goal: results from other sites. SauceNAO is asked about its Gelbooru index only.
- Anti-goal: an image leaving the computer without a lookup the user started.

## What you see

### Starting a lookup

- **Drop** an image or video file on the page area. It shows one dashed zone: **Find on Gelbooru**.
  Dragging tiles inside the app never shows it.
- **Paste** with Cmd/Ctrl+V outside a text field: a copied file, or a copied image such as a
  browser's "Copy image". Anything else on the clipboard does nothing.
- **Find on Gelbooru** in the tile menu, for posts from other boorus only. **(call)** A Gelbooru post
  already is the answer.

![An image dragged over the page area](../../features/img/find-on-gelbooru-drop.png)

![The tile menu of a post from another booru](../../features/img/find-on-gelbooru-menu.png)

Only image data and files count. A dragged web address is not fetched, so an image dragged from a
browser works only when the browser passes the image itself; "Copy image" is the way around that.
Links to Gelbooru posts stay reserved for the drop-a-link feature.

### The lookup window

A small window opens over the page at once **(call)**, instead of a new view in the sidebar, because
most lookups end by opening a post:

![Possible matches as pictures beside your image](../../features/img/find-on-gelbooru-matches-tiles.png)

**Pictures (call, recommended):** the matches are large enough to compare with your image, which is
what decides here. The alternative is rows, narrower but with small pictures:

![The same matches as rows](../../features/img/find-on-gelbooru-matches-list.png)

![Every other state of the window](../../features/img/find-on-gelbooru-states.png)

While it works, the right side says what is happening: **Checking Gelbooru for this file**, then
**Asking SauceNAO**. No animation beyond the usual spinner. Escape or Close cancels.

| Outcome | What happens |
|---|---|
| Exact file on Gelbooru | The window closes and the post opens in the viewer, in a new view. |
| One strong match | The same. |
| Several strong matches, or only weaker ones | The matches above, at most four, best first. A click opens the post. |
| Nothing | "No match found." |
| No SauceNAO key and no exact file | "This exact file isn't on Gelbooru. To search by image, add a SauceNAO key." with **Open Settings**. |
| Limit reached | "SauceNAO's search limit is used up. Try again in 20 s." or "... tomorrow." |
| Key refused | "SauceNAO refused the key." with **Open Settings**. |
| Network or service error | "SauceNAO can't be reached." (or Gelbooru) with **Retry**. |
| Unreadable image | "This file can't be read as an image." |
| A video without an exact match | "No match found. Videos are only found when the exact file is on Gelbooru." |

A second drop or paste replaces the running lookup. Nothing is added to the library until you save
the opened post as usual.

### Settings

A new section, **Image lookup** **(call)**: a masked field for the SauceNAO key with Save and Remove,
a link to SauceNAO's site to get one, and the searches left, once a lookup has told us. Below it:
"SauceNAO is a separate service. It receives a small copy of an image when you look it up and
Gelbooru doesn't have the exact file. Without a key, no image is sent."

![Settings, with a key saved](../../features/img/find-on-gelbooru-settings.png)

The key is not tested on Save, because a test could use up a search. A bad key shows on the first
lookup.

## Rules

1. **Exact file first.** Compute the file's MD5 and ask Gelbooru for `md5:<hash>`. Skipped for a
   pasted image without a file. A post from another booru uses the MD5 that booru gave. The hash goes
   to Gelbooru; the image does not. If this check fails (offline, rate limit), stop with the error
   instead of sending the image on.
2. **Then SauceNAO**, only with a key, one request per lookup and no automatic retry. It receives a
   JPEG of at most 1000 px on the longest side **(call)**, re-encoded, so without the file name or
   metadata. Animations send their first frame.
3. **Strong match:** 85 % or more **(call, tune on real images)**. Matches below the minimum similarity
   SauceNAO reports are dropped.
4. **Every match is loaded from Gelbooru** by post id before it is shown, for its thumbnail, size and
   rating. SauceNAO's thumbnails and links are never used. Deleted posts are left out, and strong
   or weak is decided on what remains.
5. **Safe workspaces** show only posts Gelbooru rates General. When that hides the match, the window
   says "No match found.", as for any other miss. The Settings section and the lookup work the same.
6. **The blacklist does not hide a match (call).** You asked about this one image. The opened post
   follows the viewer's usual blur.
7. **Nothing is stored:** no history, no copy of the image, no table. The searches left are kept
   in memory. Restarting forgets an open lookup.

## Approaches

| | Trade-off |
|---|---|
| **SauceNAO inside the app (picked by the owner)** | Small, and covers Gelbooru today. Needs a key, has a daily limit, and a third party sees the looked-up image. |
| Our own index of Gelbooru | Private and unlimited, and could find similar images. Millions of images to process, an index to keep current and distribute. |
| IQDB's Gelbooru search | No key. It has no API and blocks automated requests. |
| Open SauceNAO in the browser | Almost no work. Leaves the app, and needs a manual upload each time. |

## How it fits the code

- **`src/backend/lookup/`** (new, no QtQuick): `SauceNaoClient` (request, reply, limits) and
  `ImageLookupService` (the steps above, cancellable). Hashing, decoding and encoding run off the
  GUI thread, with the decode limits of `derivativerender`.
- **Network:** `SafeFetcher` only does GET today. It gains one POST for this, with its own
  `FetchKind`. That kind allows exactly `https://saucenao.com/search.php`, is a constant in the
  destination policy, and accepts nothing from `BooruRegistry`, so the per-booru allow-list stays
  as it is. The DNS checks, pinning, no redirects, size cap (1 MB reply) and backoff all apply.
- **Key:** `saucenao.api_key` in `SecretStore`, sent only to SauceNAO, in the form body rather than
  the address. It never returns to QML and is never logged; neither are file names, hashes or replies.
- **Request:** `output_type=2`, `dbmask=33554432` (Gelbooru), `numres=4`, `hide=0`. The limits are read
  from each reply, never hard-coded.
- **Gelbooru side:** `SourceService::searchOn` for the MD5 without a blacklist, `postById` for
  matches (it already applies safe mode), `WorkspaceController::newPostView` to open one. Its
  `id:` search must open the post even when the view's blacklist would leave it out.
- **App:** a controller that takes its `Backend` explicitly, a drop zone and paste handler in the
  shell, `LookupDialog.qml`, the Settings section and the tile menu entry. QML hands over a dropped
  file or a post key; the clipboard is read in C++. QML gets states, posts and percentages only.
- **AGENTS.md:** the invariant on the allow-list gains the SauceNAO exception.

No migration and no new library.

## To check against the real service first

The official API page could not be read; the details come from client libraries. These need the
owner's key and a handful of searches:

1. The upload works as a form POST with the key in the body. If the key is accepted only in the
   address, it goes there, and `api_key` is already redacted from logs.
2. The reply's field names (`gelbooru_id`, `similarity`, `minimum_similarity`, the remaining
   searches) and how it reports a bad key and a used-up limit.
3. The real limits of a free account (believed to be about 100 a day).
4. That a non-browser client gets through: SauceNAO's web pages sit behind a bot check. If the API
   does too, this design does not work, so this comes before everything else.
5. Which similarity separates right from wrong on about 20 images: re-uploads, crops, screenshots.

## Testing

Offline, with a fake fetcher and recorded replies without personal data: each row of the outcome
table; no upload without a key, after an exact match or after a failed MD5 check; safe mode hiding a
match with the ordinary "No match found."; deleted posts; cancelling and replacing a lookup. Policy
tests: the new kind reaches only that one address, and no other kind reaches SauceNAO. The uploaded
JPEG carries no metadata. The look and the drop from Finder and browsers are for the owner to check.

## Size

M on the scale in the [feature overview](../../features/README.md#effort), flags `network`, `live` and
`invariant`. Left to the builder: class and signal names, exact spacing, and the wording of rare errors.
