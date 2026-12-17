# Local folders, auto-tagging and more sources

Status: design proposal, 1 December 2026. No code. Mockups: `docs/features/mockups/local-sources-and-autotagging/`.

Panbooru can take in a folder of images that already sits on disk. It copies them into the library
(or reads them in place), files them into albums by subfolder, and keeps watching for new files. Each
new file is tagged automatically, cheapest and most exact method first:

1. a gallery-dl sidecar next to the file,
2. the same file already on Gelbooru (`md5:` search),
3. SauceNAO finds the source post, and Panbooru links the item to that Gelbooru post,
4. the tagger on this Mac suggests tags when nothing else matches.

The item always shows where its tags came from. Other boorus come in through a source-adapter seam.
Their order follows [research/boorus.md](research/boorus.md).

## What the owner asked for

- A local folder as the second source: point Panbooru at an existing pile of images, and it takes
  them in and watches the folder.
- Local files have no tags, so they need auto-tagging. Use **SauceNAO first**: it finds the real
  source post, and Panbooru then pulls that post's tags and metadata from Gelbooru. Fall back to a
  **local tagger model** when SauceNAO finds nothing or the similarity is below a threshold.
  SauceNAO needs an API key, and it uploads an image to a third party. The UI copy and Settings must
  say so plainly.
- Research which boorus have an API, which engines they run, and how popular they are. That research
  is done: [research/boorus.md](research/boorus.md). Section 6 below summarizes it.

## 1. Design

### 1.1 Adding a folder

![Add a folder: the scan result, storage, watching, album mapping, sidecars and auto-tagging, with the SauceNAO disclosure](img/local-sources-and-autotagging-import.png)

**Entry points.**

- **Settings › Sources › Add folder…**
- Dropping a folder from Finder onto the window.

Both open the system folder picker (when needed) and then this dialog. The dialog uses `PbDialog`:
title, body, Cancel and a primary button.

**Scan card.** It appears as soon as the folder is chosen.

- **Path**, with **Change…**.
- **Counts:** "1,321 images and videos in 6 folders · 3.4 GB".
- **Already in the library:** "212 are already in your library and are skipped". This uses a sha256
  match against `media_objects`, or an md5 match against a saved Gelbooru snapshot.
- **While scanning:** the counts tick up next to a `Spinner`, and the primary button reads
  "Scanning…" (disabled).
- **Errors:** an unreadable folder shows an inline red line ("Panbooru can't read this folder."). An
  empty folder reads "No images or videos in this folder" with the button disabled.

The scan only reads metadata and hashes. It never writes into the folder.

**Options.** Each one auto-sizes, and none of them is a modal warning.

| Control | Default | Meaning |
|---|---|---|
| Copy into the library | **on** | The file is copied into `originals/` by content hash. On the same APFS/Btrfs volume the copy is a clone (`clonefile` / `FICLONE`) and takes no extra space. On another volume the hint shows the space needed ("Needs 3.4 GB"). **Off** ("linked"): the item points at the file in the folder. |
| Watch for new files | on | New files are added as they appear. Deleting or moving a file in the folder **never** removes an item (F15: retention belongs to membership). |
| Albums | One per subfolder | Each folder that directly holds media becomes an album named after it. The hint previews the albums and their counts. Other choices: "One for the folder", "None". With "None", items still need a membership: they go to an album named after the folder, because Panbooru has no "All library" area (spec 7.1). |
| Read gallery-dl metadata | on, shown only when sidecars exist | `file.ext.json` next to a file ([research/interop.md §4](research/interop.md)). With `category: gelbooru` and an `id`, the item is linked to that post at once. Other categories give tags with the provenance "From gallery-dl metadata". These files skip auto-tagging. |
| Auto-tag | on when a Gelbooru key is saved | Runs the pipeline in section 2. A shield line underneath states exactly what leaves the machine: "SauceNAO receives a 512 px copy of each file Gelbooru does not know. Nothing else leaves this Mac." Without a SauceNAO key the line reads "SauceNAO is off: no key. Set up" and the pipeline skips that step. |

The primary button names the work: "Add 1,109 files".

**Decision: copy by default, link as an option.** Copying keeps the library's existing guarantees.

- Originals are addressed by content and are covered by backup.
- They survive the folder being reorganised (F15).
- Clones make copying free in the common case.

Linked mode exists for large archives on external disks. Its weak points are stated in its hint and
shown in Settings: a disconnected disk shows "Disk not connected" in Settings, and the viewer shows
"File not available". Backup does not include linked files, and the Backup section says so.

### 1.2 How new items appear

- Items appear in their albums as soon as they are hashed and thumbnailed, before any tagging.
- An album that came from a folder shows a quiet cue next to its heading: "~/Pictures/art ·
  watching" (see the tasks mockup).
- Gallery tiles get **no badge**: the UI stays quiet, and the state lives in the viewer.
- Until an item has a rating it counts as **unrated**:
  - safe-mode workspaces hide it, as they hide anything that is not General;
  - the rating filter treats it as matching no rating except "all".

  Tagger ratings and linked posts fill the rating in.
- Local search gains three metatags:
  - `source:local`
  - `tagged:none|mac|gelbooru`
  - `review:pending`

  An operator Panbooru does not support is still explained, never ignored (spec 5.4).

### 1.3 Progress in the task bar

![Task popover while a folder is added and tagged, with SauceNAO waiting on its daily limit](img/local-sources-and-autotagging-tasks.png)

These are ordinary `TaskCard`s in the existing sidebar popover (UI Decisions §13). Nothing new is
added to the chrome.

- **Adding ‹folder›.** Shows files done of total, with "Cloning" or "Copying" plus a rate on the
  right. Offers Pause and Cancel. Cancel keeps the files already added.
- **Auto-tagging ‹album›.** One-line counts: "268 on Gelbooru · 187 on this Mac", with "455 of 1,109"
  on the right. Offers Pause and Cancel.
- **SauceNAO lookups.** A separate card, because it runs on its own clock.
  - Shows checked and matched counts.
  - When a limit is hit, the tone is `paused`, the state reads "Waiting", and the right side reads
    "Resumes 01:00", taken from the response's window.
  - A static note explains that suggestions from this Mac stand in meanwhile.
  - **Review N matches** opens the review page (section 1.4).
- **Failures** turn the bar red, as they do today. Examples: "SauceNAO rejected the key", "The tagger
  model is damaged. Download it again", "Gelbooru is rate-limiting". Each has Retry and Dismiss.
- **Watched folders.** A new file in a watched folder does not create a card. It joins the running
  auto-tag card, or starts one that completes quietly.

### 1.4 Review uncertain matches

![Review: the local file beside the Gelbooru candidate, with both tag sets](img/local-sources-and-autotagging-review.png)

A page (route `review`), not a modal. It opens from the task card or from a "Possible match" line in
the viewer. It shows one match at a time:

- **Left (THIS FILE):** the file, its folder path, its size, and the tags from this Mac drawn faint.
- **Right:** the candidate post (`GELBOORU #id`), its similarity in yellow ("72% similar"), its size,
  rating and score, and its Gelbooru tags in category colors. The candidate image is the post's
  preview, fetched through the backend.

**Actions.**

| Action | Key | Effect |
|---|---|---|
| Use this post | Enter | Links the item to the post (section 2.3). |
| Not a match | Backspace | Keeps the tags from this Mac and records the rejection, so the same post is never proposed again. |
| Skip | none | Leaves the match for later. |

- The counter "2 of 6" sits next to the title.
- When the queue is empty the page shows an `EmptyState`: "No matches to review", with a Back
  button.
- Matches at or above the link threshold never come here. Matches below the floor are dropped.

### 1.5 Provenance and machine tags in the viewer

![Viewer: a file tagged on this Mac; suggested tags faint with confidence, keep/remove on hover](img/local-sources-and-autotagging-viewer.png)

![The provenance line in its four states: same file, SauceNAO match, tagged on this Mac, possible match](img/local-sources-and-autotagging-provenance.png)

**Details card.** The existing `DetailsPanel` gains a first line: an icon, the state, and a muted
second line.

| State | Line 1 | Line 2 | Action |
|---|---|---|---|
| md5 hit | ✓ green "Matched on Gelbooru" | "Same file · #id" | none |
| SauceNAO linked | ✓ green "Matched on Gelbooru · 94%" | "Found by SauceNAO · #id" | Unlink |
| Tagger only | "Tagged on this Mac" | "SauceNAO lookup queued", or "No match on Gelbooru or SauceNAO" | Look up again |
| Between thresholds | ⚠ yellow "Possible match · 72%" | "Tagged on this Mac until reviewed" | Review |
| Untagged | "Not tagged yet" | "Queued" or "Auto-tag off" | Auto-tag |

The rest of the card:

- Local items show **File** (the file name; clicking it reveals the file in Finder), not
  "Original post".
- Linked items show both "Original post · Gelbooru" and **File**.
- The viewer's "open Gelbooru page" icon is disabled for items that have no source post.

**Tag card.** Machine suggestions are drawn in their **category color at about 60% opacity**. The
confidence ("88%") replaces the post count.

- **Hover** reveals ✓ (keep) and × (remove).
- A header row, "Suggested tags", offers **Keep all** and **Clear**.
- A kept tag becomes an ordinary tag: full color, no percentage.
- Removed tags are remembered, so a later run does not suggest them again.
- Tag gestures (search, append, branch) work on suggestions too. Searching a suggested tag looks it
  up on Gelbooru, where the WD/Danbooru vocabulary mostly matches.
- WD v3 has no artist or copyright head, so a tagger-only item usually shows only Character and
  General groups. That is honest, not a bug.

### 1.6 Settings

![Settings: "Gelbooru connection" becomes Sources (boorus, local folders); new Auto-tagging section](img/local-sources-and-autotagging-settings.png)

**Sources.** This replaces "Gelbooru connection"; the Gelbooru credential flow and favorites import
move into it unchanged.

- **One row per enabled booru:** a status line plus a key action.
  - Gelbooru keeps Validate-before-save and the "stored key is never shown" rule (UI Decisions §14).
  - Other boorus get an on/off switch and an **Add key…** that opens the same Validate flow in a small
    dialog.
- **Local folders:** one row per folder with path, item count and state ("watching", "copied into the
  library", or "files stay in the folder"). A disconnected disk shows yellow "Disk not connected".
  - **Rescan** re-reads the folder.
  - **Remove** stops watching; items stay, because they belong to albums.
  - **Add folder…** is at the bottom.

**Auto-tagging.**

- **SauceNAO API key:** a masked field plus **Validate**. The status reads "Key saved · 61 of 100
  lookups left today", taken from the last response header.
- **A shield note in plain words:** "SauceNAO is a third-party service. Panbooru sends it a 512 px copy
  of a file only when Gelbooru does not know the file's hash, and only for folders you add with
  Auto-tag on."
- **Link matches from:** 90% by default. Lower matches go to Review. The 60% floor is fixed and shown
  in the hint.
- **Tagger on this Mac:** model name, size and license, with **Download** / progress plus Cancel /
  **Remove**. A "Quality" choice offers the larger models (section 2.4).
- **Suggest tags from:** 35% for general tags. The hint states that characters need 85%.
- **Tag while waiting for SauceNAO:** on. See section 2.2.

## 2. Auto-tagging pipeline

### 2.1 Stages per file

```text
hash (sha256 + md5) ─► already in library? ─► merge memberships, done
        │
        ├─ gallery-dl sidecar? ─► gelbooru id: fetch post, verify md5 ─► LINK
        │                      └► other site: tags as "from metadata"
        ├─ Gelbooru  tags=md5:<hex>  (1 request, no image sent) ─► hit ─► LINK
        ├─ tagger on this Mac (if installed and "tag while waiting")  ─► suggestions
        └─ SauceNAO (512 px JPEG, dbmask Gelbooru|Danbooru, numres 5)
              ≥ link threshold & gelbooru_id ─► fetch post ─► LINK (replaces suggestions)
              floor..threshold                ─► review queue
              < floor / no result             ─► keep suggestions ("Tagged on this Mac")
```

- The md5 step is free and exact, and sends nothing but a hash. The research recommends it as the
  first step ([research/gelbooru-and-models.md §B1](research/gelbooru-and-models.md)). Gelbooru's API
  now needs a key [verified there]; without one this step is skipped.
- A SauceNAO result can carry only a Danbooru id. Phase 3 can then read the Danbooru post's `md5`
  anonymously and retry Gelbooru with `md5:`. That needs `danbooru.donmai.us` in the policy.

### 2.2 Precedence and timing (the owner's decision, made workable)

SauceNAO wins over the tagger, exactly as decided. The free tier allows about **100 lookups per day**
[secondary; read the real numbers from each response]. At that rate a 1,000-file folder takes about
ten days of SauceNAO, so the tagger runs **immediately** and its results are labelled as suggestions.
SauceNAO keeps working through the queue in the background, and a match **replaces** the suggestions
(the owner's kept or removed choices are preserved separately). With "Tag while waiting" off, items
stay untagged until SauceNAO has answered, which is strict SauceNAO-first.

The research advises running SauceNAO only on explicit user action, never across the library. This
design keeps to that: SauceNAO runs only for folders the owner added with Auto-tag on, and for single
items via "Look up again". It never runs over existing library items.

### 2.3 Linking an item to a Gelbooru post

The item's `source`/`remote_id` change from `local`/sha256 to `gelbooru`/post id. A fresh
`post_snapshots` row stores the post as fetched. The file stays the item's original; no download is
queued. The details card can offer "Larger on Gelbooru" when the post's file is bigger (phase 3).

- **The post is already a saved item** (the same `metadata_hash`): memberships are merged into that
  item, and the larger original by pixel count is kept. The other file's sha256 is recorded so
  rescans skip it. This is the one case that drops a local copy, and it needs owner sign-off (section
  7).
- **Unlink** restores the local identity and puts the tagger suggestions back.

### 2.4 The tagger

- **Default model: `wd-vit-tagger-v3`.** ONNX, 379 MB, Apache-2.0, 448², 10,861 Danbooru tags with a
  rating head.
- **Quality option:** `wd-eva02-large-tagger-v3` (1.26 GB), or `pixai-tagger-v0.9` (1.27 GB; adds
  copyright and is much stronger on characters).
- **Camie is excluded** (GPL-3.0). All figures are from [research §C](research/gelbooru-and-models.md).
- **Thresholds:** general 0.35, character 0.85.
- **Rating:** the rating head sets the item's rating. Suggested tags never carry a rating tag.
- **Vocabulary:** Danbooru names largely equal Gelbooru's. A dev tool checks the WD list against
  Gelbooru's tag API once, and the app ships a small alias table for the misses.
- **Speed (estimate):** a ViT on Apple-silicon CPU takes about 0.15 to 0.4 s per image. It runs on a
  low-priority job worker with 1 to 2 threads. The CoreML EP stays off until benchmarked.

## 3. Behavior and rules

- **The folder is read-only.** Panbooru never writes, renames or deletes there, and writes no
  sidecars. A file is skipped until its size has been stable for 2 s (downloads in progress). It is
  then hashed, and only after that copied or linked.
- **Dedupe across every path (F20):**
  - a sha256 match means same item, add memberships;
  - an md5 equal to a saved snapshot's md5 means same post;
  - re-adding a folder only merges.
- **Watching:**
  - `QFileSystemWatcher` on directories (FSEvents on macOS), debounced by 2 s;
  - a full rescan at start-up and on **Rescan**;
  - new subfolders create albums under the "One per subfolder" rule;
  - deletions are ignored.
- **Album names:**
  - nested folders join with " › " ("fanart › touhou");
  - an existing album with the same name gets a suffix ("sketches (art)"), never a silent merge.
- **The SauceNAO queue is durable.**
  - Limits are read from `short_remaining`/`long_remaining` in every response, never hard-coded.
  - HTTP 429 or `status < 0` stops the queue until the window resets.
  - A key failure stops the queue and shows a red task.
  - Retries are bounded and never loop (plan §6).
- **Privacy, stated in the UI where it happens:**
  - only a 512 px JPEG (q85, metadata stripped) is uploaded, never the original, the file name or
    the path;
  - the md5 lookup sends a hash;
  - the tagger sends nothing;
  - SauceNAO `hide=0` is sent so explicit results are not withheld (NSFW libraries are common).
- **Machine tags never overwrite kept or owner choices.** A re-run only adds suggestions the owner
  has not removed.
- **Undo:** Unlink, Keep all and Clear are one undoable action each. They use the existing removal
  undo shape and the 60 s window.

## 4. Architecture fit

**Local folders are intake, not a search source.** The library and local search already cover local
items, so a folder does not implement the search adapter. It is a `FolderService` that feeds
`ItemService` through the normal save path. Auto-tagging is a separate durable job, like original
downloads.

| Area | Change |
|---|---|
| Source seam (`src/backend/source/`) | `SourceAdapter` interface. Members: `id`, capabilities (pools, counts, anonymous allowed), `search`, `post`, `postByMd5`, `tags`, `suggest`, credential schema, `DestinationOptions` profile, rating and category normalisation. `GelbooruClient` becomes the first adapter (the "dapi" profile). The seam table is in [research/boorus.md §4](research/boorus.md). |
| Network (`src/backend/net/`) | Each new host gets an entry in `DestinationOptions`. No wildcards. |
| Secrets | `SecretStore` keys `saucenao.api_key`, `danbooru.login`/`danbooru.api_key`, `e621.login`/`e621.api_key`. Read at call time and added by one function, as Gelbooru's are. The SauceNAO key goes in the multipart form when the API accepts it there; otherwise it goes in the query, where `api_key` is already a redacted name. Each new name gets a `tst_redact` case. Keys never reach QML, logs, snapshots or backups. |
| Database | New migration, `DbThread` only: `local_folders` (path, mode copy/link, watch, album rule), `local_files` (folder, relative path, sha256, md5, size, mtime, item id, state), `autotag_queue` (item, stage, attempts, next_at, result JSON), `machine_tags` (item, tag, category, confidence, model, state suggested/kept/removed), `match_rejections` (item, source, remote id). `media_objects.state` gains `external` for linked files. `saved_items.source` gains `local`. |
| Threads | Hashing, cloning, thumbnailing and JPEG encoding run on the existing worker pools. ONNX inference runs on one low-priority worker. The GUI thread only receives signals and models (`AutotagModel`, `ReviewModel`, `FoldersModel`); it never blocks. |
| Jobs | `AutotagService` uses the queue semantics of `JobService` (lease, crash recovery, Pause all). Task cards come through the existing `TaskLogic`. |
| Media | Linked files are served by the image provider from their external path after a check that the path is still inside the registered folder (no symlink escape, spec 11.5). |
| QML | `pages/ReviewPage.qml`; SettingsPage sections Sources and Auto-tagging; DetailsPanel provenance line; TagPanel machine rows; an "Add a folder" dialog; a source label in SearchRow. |
| Dependency | ONNX Runtime C++ (≥ 1.20), prebuilt per platform (open decision 2). |

**Hosts for `DestinationOptions`:**

| Host | Kind | Used for |
|---|---|---|
| `gelbooru.com` | Api | Already allowed. The md5 lookup and post fetch use it. |
| `saucenao.com` | new kind `Upload` | POST, path `/search.php`, multipart, response capped at 1 MB. `SafeFetcher` gains `post()`; today it is GET-only. |
| `huggingface.co` and its file CDN | Media-like | Model download through `download()` from a pinned revision, SHA-256 checked. HF answers file requests with a redirect to its CDN, and the policy refuses redirects. Either allow one revalidated hop for this host pair (spec 11.4 permits that) or mirror the models. **Unverified:** the exact CDN host names. |
| `danbooru.donmai.us`, `e621.net`, … | Api / Media | Per adapter (phase 4+), with per-host token buckets: Danbooru about 1 request per second sustained, e621 at most 2 per second with a required User-Agent. |

**Files touched (expected):**

- `src/backend/source/*`
- `src/backend/net/{destinationpolicy,safefetcher,gelboorufetcher}.*`
- new `src/backend/local/{folderservice,folderwatch,sidecar}.*`
- new `src/backend/autotag/{autotagservice,saucenaoclient,tagger,tagmap}.*`
- `src/backend/library/{itemservice,itemstore,search,query}.*`
- `src/store/migrations.cpp`
- `src/backend/media/*` (external paths)
- `src/backend/jobs/backup.*` (note on linked files)
- `src/app/` controllers and the QML listed above
- tests: `tst_folderservice`, `tst_autotag`, `tst_saucenao` (recorded fixtures), `tst_tagmap`, and
  policy and redaction cases

## 5. Several sources in the UI

![Source picker inside the search field; sidebar views from other sources show the source name](img/local-sources-and-autotagging-sources.png)

The source picker appears only once a second source is enabled. Until then nothing changes.

- **In the search field:** a muted source name and a hairline divider. Clicking the name opens a
  popover:
  - the sources, with a check on the current one;
  - short limits on the right ("2 tags without a key", "Needs a key");
  - a footnote: "A view keeps its source. Tags open in the same source."

  New search uses the source of the current view.
- **Sidebar:** a view from a source other than the default shows the source's name in faint text on
  the right. Gelbooru views show nothing.
- **Tags:** the same five category colors across sources. The adapter maps categories to the
  neutral set. e621's *species* and *lore* get their own headings in the tag panel but use the
  general color (blue), so the palette does not grow. A deprecated or unknown category is gray.
- **Library:** favorites and albums mix sources freely (`saved_items.source` exists already). The
  details card names the source ("Original post · Danbooru"), and the viewer's external-link icon
  follows it. Saved searches and collection imports store their source.

## 6. Other boorus: summary

Full facts, probes and sources are in [research/boorus.md](research/boorus.md). The figures below
are Similarweb estimates for October 2026 (visits per month).

| Engine | Sites | Size and traffic | Notes |
|---|---|---|---|
| Gelbooru 0.2 "dapi" | gelbooru.com, **rule34.xxx**, safebooru.org, tbib, xbooru, hypnohub | rule34.xxx 112M visits (largest booru); Gelbooru 7.9M; safebooru.org 7.1M posts | Same API. Gelbooru and rule34.xxx need a key. |
| Danbooru 2 | danbooru.donmai.us, safebooru (donmai), aibooru | Danbooru 12.6M posts, 14.1M visits | Best tag data. 2-tag limit without an account. Counts come from a separate request. |
| e621ng | e621.net, e926.net | about 6.9M posts, 17.6M visits | Strict User-Agent and 2 req/s. Explicit file URLs are null without a login. |
| Moebooru | yande.re, konachan.com / .net | yande.re 1.1M posts | Small, clean API, high-res scans. |
| Philomena | derpibooru, ponybooru, twibooru, furbooru | derpibooru 3.5M posts | Different query language, sha512 hashes. |
| Shimmie2, Sankaku, Zerochan, Anime-Pictures | paheal, chan.sankakucomplex.com, zerochan.net, anime-pictures.net | various | Deferred: weak metadata, expiring URLs, broken JSON, or bot walls. |

**Recommended adapter order:**

1. Generalise Gelbooru into a "dapi" profile, which unlocks rule34.xxx, safebooru.org and others
   almost for free.
2. Danbooru 2.
3. e621 as a Danbooru variant.
4. Moebooru.
5. Philomena, only on demand.

## 7. Alternatives considered

- **Link only (never copy).** Rejected as the default. Backup would not cover the files, a folder
  reorganisation would break items, and F15 would no longer hold. Copying with clones costs no extra
  space on the same disk.
- **The folder as a search source adapter.** Rejected. Local search already covers library items, and
  a second search path would duplicate it.
- **Tagger first, SauceNAO only for misses.** This is more private and much faster, but it goes against
  the owner's decision. It is still possible: switch off SauceNAO in Settings.
- **SauceNAO only on manual "Look up" per item** (the research's advice). Too slow for a folder of
  hundreds. Instead, the opt-in is per folder and stated in the dialog.
- **IQDB or ascii2d.** No API and behind bot walls. Rejected.
- **Converting the model to Core ML directly.** It would make better use of the Neural Engine, but it
  means two code paths (Linux needs ORT anyway). Only if the ORT benchmarks are poor.
- **Showing machine tags as pills, or in a separate panel.** Rejected. The faint text in the normal tag
  groups matches "text over pills" and keeps one tag panel.

## 8. Risks and open questions

1. **SauceNAO throughput.** About 100 lookups a day on the free tier is unverified. Is a paid key
   expected, or is days of background trickle acceptable?
2. **Merge when the matched post is already saved with a different file.** Is "keep the larger
   original, drop the other" right, or must every local file survive?
3. **Model download and the no-redirect policy.** Allow one revalidated hop for Hugging Face, or host
   the model files ourselves? Who pins and updates the revisions?
4. **ONNX Runtime as a dependency.** It adds tens of MB to the app (unverified) plus packaging work.
   Should the tagger be an optional download that includes the runtime?
5. **An unrated item is hidden in safe mode** until it is tagged. Is that the desired strictness?
6. **Vocabulary drift.** The WD tag list dates from early 2024. Suggested tags that Gelbooru renamed
   need the alias table, and they can still miss.
7. **Linked mode under a future macOS sandbox** would need security-scoped bookmarks. Not needed while
   the app is unsandboxed.
8. **The Gelbooru md5 lookup** takes one request per file. Without a Gelbooru key the whole cheap path
   is gone. Should Auto-tag require a Gelbooru key?

## 9. Phases and effort

Sizes, owner time and risk flags as defined in [Effort](README.md#effort). Qn is open question n above.

| Phase | Scope | Agent | Owner | Risk |
|---|---|---|---|---|
| 1. Local folders | Folder dialog, scan, hash, clone or copy, linked mode, dedupe, subfolder albums, watcher, gallery-dl sidecars, Gelbooru `md5:` linking, provenance line, Sources settings | L | Q5, Q7, Q8; the local-post decision (interop Q1) | `migration`, `platform`, `live` (Q8) |
| 2. SauceNAO | `SafeFetcher::post`, the `saucenao.com` profile, key in `SecretStore`, durable queue that reads its limits from responses, linking, review page, task cards | M | Q1, Q2 | `network`, `live`, `invariant` (key in `SecretStore`) |
| 3. Tagger | ONNX Runtime, model download with SHA-256, inference worker, machine tags (keep, remove, Keep all), rating head, alias table, Danbooru-id to md5 bridge, "Larger on Gelbooru" | L | Q3, Q4, Q6 | `dependency`, `network`, `migration` |
| 4. Source seam | `SourceAdapter` extracted from `GelbooruClient`, dapi profiles (rule34.xxx, safebooru.org), source picker, sidebar cue, source in saved searches and imports | L | None | `network`, `live`, `invariant` (safe mode per source) |
| 5. More adapters | Danbooru 2 (+ AIBooru), e621 variant, Moebooru | M each | None | `network`, `live` |
