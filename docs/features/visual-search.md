# Visual search

Status: design proposal, 1 December 2026. No code. Mockups: `docs/features/mockups/visual-search/`.

Panbooru computes an image embedding for every saved image, on this computer, and keeps the vectors
in the library database. One index serves three features: **More like this** (viewer and tiles), an
**album suggestion** when adding or favoriting, and **find by image** (drop a file on the window). Near-duplicate detection
uses the same pipeline. Nothing is uploaded; the model is downloaded once on opt-in.

## What the owner asked for

> Compute an embedding for each saved image on device (CLIP via CoreML or ONNX Runtime) in the
> image-decode pool, store vectors in SQLite. Gives: "More like this" in the viewer; plain-language
> library search for images whose tags don't describe them; when favoriting, a suggestion of which
> album the post belongs in. Everything stays on the machine.
>
> "Draft a UI so I can see what this feature could look like. With UI I mean a full mockup."

The owner later dropped plain-language search by description from this feature.

## Design

The feature adds no new chrome to the gallery and no new button to the viewer's icon bar (its order is
fixed by UI Decisions section 17). It appears in three existing places: the viewer's right panel, the
album picker, and Settings. It adds one new kind of view (Similar).

### 1. More like this in the viewer

![Library viewer with the right panel open: a "Similar" card with six close images sits between Details and Tags](img/visual-search-viewer-similar.png)

- A **Similar** card joins the right panel between Details and Tags (same `ViewerGlass` card, radius 14,
  heading in the tag-group style). It holds the six closest library images as 3×2 squircles; the
  favorite outline shows as everywhere else.
- **Click** a thumbnail: the viewer jumps to that post inside a new Similar view (below), so Back
  returns to the Similar gallery, not to the original list. **All 48 ›** opens the same view at the top.
- **M** opens More like this from anywhere in the viewer, panel open or not (tooltip "More like this  M"
  on the link). Tiles get **More like this** in their context menu (UI Decisions section 12).
- The card loads after the image (it is cheap: one vector lookup plus a scan), never delays navigation,
  and keeps its height while loading (skeleton squircles), so the tag list does not jump.
- The count is the number of results above the strong-match threshold (see Ranking), not the library
  size.

### 2. The Similar view

![Similar view: seed thumbnail in the heading, scope selector, tag filter field, closest matches first, a quiet "Weaker matches" divider](img/visual-search-similar-view.png)

- It is a **view in the sidebar**, like an exploration view, so it can be kept, switched to, closed and
  restored with the workspace. Its sidebar row shows the seed image as a small cover and a label built
  from the seed's first artist or character tag (`Similar · night rain`), or `Similar · dropped image`.
- It uses the library page layout (CollectionView): heading **Similar** with the seed thumbnail, a
  scope selector **In: Whole library / Favorites / ⟨album⟩** on the right (default: whole library,
  meaning every favorite and album member), and the library search row with its rating, sort and media
  filters. The field is for **tags that narrow the set**; its placeholder says so ("Narrow with tags…").
- Results are ordered by closeness. There is **no score badge** on tiles. Where matches fall below the
  strong threshold, a faint centered divider reads **Weaker matches**; the next 40 or so continue below
  it, then the list ends. The explanation line under the field states count, order and active filters
  ("48 close matches in your library, closest first. General only.").
- Selection, album and favorite bulk actions work as in Favorites. Removing is not offered: the view is
  not a membership.

### 3. More like this on a remote post (Explore)

![Explore viewer on an unsaved post: "Similar in your library" card plus a near-identical copy notice](img/visual-search-explore-similar.png)

A remote post has no stored vector. The viewer already decodes its sample for display, so the backend
embeds **that decoded image on the fly** (one encoder pass, ~10–80 ms) and searches the **library**; it
never searches Gelbooru, and the vector is not stored unless the post is saved (then indexing reuses
it). The card reads **Similar in your library**. If a saved post is a near-duplicate (both perceptual
hashes close, section Behavior), one extra line says **Near-identical copy in Favorites · Show**. This is
the most useful near-duplicate signal: it catches re-uploads before you save them twice.

### 4. Album suggestion

![Album picker from a tile: Wallpapers first, marked "Suggested" in faint text](img/visual-search-album-suggest.png)

![Viewer right after favoriting: a one-line glass hint "Add to Wallpapers?" under the icon bar](img/visual-search-favorite-hint.png)

- **Picker:** the best album moves to the top with a faint **Suggested** label before its target
  button. At most one suggestion, only above a confidence bar (Behavior). Nothing is checked or added
  automatically; the rest of the list keeps its order.
- **After favoriting in the viewer** (heart or W), when no target album is armed and the post is in no
  album yet, a one-line glass hint appears under the icon bar: album cover, **Add to Wallpapers?**,
  **Add**, ×. It fades after 6 s, on navigation, or on Esc, never steals focus, and never appears twice
  for the same post. Add is a normal membership change (sound, undo). The tile heart in galleries shows
  no hint: too noisy during bulk curation.
- An armed target album (quick add) always wins; no suggestion is shown while one is armed.

### 5. First run, model download and indexing

![More like this chosen while visual search is off: the Similar view explains, with Turn on](img/visual-search-first-run.png)

- Visual search is **off by default** (it downloads a model). Every entry point shows an inline,
  non-modal invitation instead of a disabled control: the Similar view above (opened by M or More like
  this), the Similar card ("Turn on visual search in Settings…"), the drop target. **Turn on** starts the download immediately.
- The model download and the indexing run as **tasks in the existing task strip** (UI Decisions section
  13): "Visual search model" with MB progress and a SHA-256 check, then "Indexing images · 8,412 of
  12,960" with Pause and Stop. Search works on what is indexed so far and says so.

![Settings › Visual search while the first index runs, with the task popover open](img/visual-search-settings.png)

**Settings › Visual search** (new section after Gallery, autosaved like the rest):

| Row | Control | Notes |
|---|---|---|
| Visual search | switch | Off removes nothing; it stops indexing and hides entry points. |
| Model | combo | **SigLIP base · 300 MB** (default: general look-alikes) or **WD tagger · 380 MB** (anime look-alikes). Changing re-indexes. |
| Index | progress + Pause | "8,412 of 12,960 images · about 6 minutes left"; when done "12,960 images, up to date". |
| Album suggestions | switch | Picker label and viewer hint. |
| Disk used | Re-index, Remove | "Model 300 MB · index 20 MB". Remove deletes model and vectors (confirm dialog). |

### 6. Find by image

![An image file dragged over the window: the content area becomes one drop target](img/visual-search-drop-image.png)

- Dragging an image **file** from Finder over any library or Explore page turns the content area into
  one dashed drop target: **Drop to find similar images** / "Searches your whole library. The file is not
  added." Internal tile drags keep their existing meaning (sidebar targets) and never show this.
- Dropping opens a Similar view seeded by the file (`Similar · dropped image`). **Cmd/Ctrl+V** with an
  image on the clipboard does the same in a gallery with no focused text field.
- The file is decoded with the same limits as derivatives (section 5 of the plan) and embedded; it is
  not copied into the data directory. The seed thumbnail is held in memory for the view only, so a
  restored workspace shows the view with a generic image icon and offers "Drop the image again".

### 7. Every other state

![States of the Similar card and of the explanation line](img/visual-search-states.png)

Loading (skeleton), still indexing (results plus a note), this image not indexed yet (it jumps to the
front of the queue), nothing close, feature off, partial index in the Similar view, no strong match
(show the nearest 40 under the divider only), model failed to load (red, "Download again"), unsupported
dropped file. Errors are inline text, never a modal.

## Behavior and rules

**What is indexed.** Every library item whose original or display derivative is on disk: images, and the
first frame / poster of animations and videos (labelled as such internally, ranked like images).
Vectors are keyed by `media_objects.id` (content hash), so a deduplicated object is embedded once no
matter how many albums hold it. Queued downloads are indexed when their original arrives. Removal
deletes the vector with the media object, after the 60 s undo window.

**Ranking.** Vectors are L2-normalized; score = cosine similarity.
- Query: the seed's vector (a library item, a remote post embedded on the fly, or a dropped file).
- **Strong threshold** is relative, not absolute, because cosine ranges differ per model and per seed: a
  result is strong when its score is within a model-specific margin of the best score *and* above a
  per-model floor. Starting values to tune: floor 0.80 (SigLIP) with margin 0.12. Weaker matches: the
  next 40, then stop. Thresholds live in one
  config struct with a vector test, not in QML.
- Ties and near-ties: break by date added (newest first) so results are stable between runs.
- The seed itself and its near-duplicates (pHash/dHash, below) are excluded from "Similar" results;
  near-duplicates are reported separately.

**Combining with filters.** Order: scope (favorites, album, whole library) → safe mode → rating → media
→ tags and `-tags` → then score and rank. Filtering first keeps the result honest ("General only" means
none of the 48 is anything else) and makes the scan smaller. Safe workspaces apply as everywhere.

**Album suggestion.** For each album with at least 5 indexed members, keep a centroid (mean of member
vectors, renormalized), updated incrementally on membership changes. Suggest the album with the
highest `0.5·cos(post, centroid) + 0.5·mean(top-3 cos to members)` when it beats the runner-up by a
margin and clears a floor. The top-3 term helps broad albums whose centroid is mushy. Never suggest an
album the post is already in.

**Near-duplicates.** Store a 64-bit pHash and dHash per media object, computed from the thumbnail during
indexing (in-house, ~80 lines, research section E). Near-identical: both ≤ 8–10 bits apart and aspect
ratio within 2%. Used for the Explore notice, to hide duplicates from Similar results, and later for a
"Find duplicates" view (out of scope here).

**Performance (10k–100k vectors).** 768-d fp16 is 1.5 KB per image: 15 MB at 10k, 150 MB at 100k. A
brute-force dot product over 100k normalized vectors is about 2–15 ms single-threaded and memory-bound;
10k is under 1 ms (research D3, estimates). That is fast enough to recompute on every Search press, so
no ANN index is needed below ~1M vectors. Indexing costs
one image-encoder pass per image (~5–15 ms with CoreML, ~30–80 ms CPU, estimates): a 13k library
backfills in minutes. Indexing runs at low priority and pauses while the viewer or a gallery is busy
decoding, so it never competes with scrolling (budget: NATIVE-PLAN section 14).

## Architecture fit

- **`src/backend/vision/`** (new, no QtQuick): `EmbeddingService` (a `Service` like
  `DerivativeService`), `ModelStore` (download, verify, delete), `VectorIndex` (in-memory matrix and
  search), `PerceptualHash`.
- **Runtime:** ONNX Runtime C++ ≥ 1.20 on both OSes; CoreML execution provider on macOS (MLProgram,
  static batch, cache dir keyed by model hash), CPU by default until benchmarked (research C4). One
  `Ort::Env` per process, sessions created lazily on first use and released after idle minutes.
- **Threads:** encoding runs on its **own low-priority pool** (1–2 threads, capped intra-op threads),
  not inside the derivative decode pool: an encoder pass is 10–100× a thumbnail decode and would starve
  the gallery. Its input is the display derivative already produced by `DerivativeService` (no second
  decode of the original). Search runs on the same worker, never on the GUI thread.
- **Storage:** schema version 6 adds `media_embeddings (media_id, model_id, dim, vec BLOB fp16,
  created_at, primary key (media_id, model_id))` and `media_hashes (media_id, phash, dhash)`, written
  only through `DbThread`. On first query the worker loads all vectors of the active model through the
  read connection into one contiguous normalized array, then patches it from `Backend::delta` events.
  Vectors are an index: never imported or exported, rebuilt by Re-index.
- **Model download** goes through `SafeFetcher` like every fetch: pinned Hugging Face revision URL,
  SHA-256 check, temp file then atomic move into `<AppData>/Panbooru/models/<model-id>/`. The destination
  policy needs `huggingface.co` and its CDN host on the allow-list for this one purpose.
- **Jobs:** indexing is a `JobQueue` job kind with persisted progress (resume after quit), surfaced in
  `JobsModel` so the task strip and its popover need no new UI code beyond titles.
- **App layer:** `VisualSearchController` (status, enable, model, reindex) and a `SimilarModel` feeding
  the Gallery (same post shape as collections). Only the image encoder is loaded. QML never sees
  vectors, file paths or model URLs.
- **Workspaces:** a Similar view serializes `{kind: "similar", seed: itemId | remoteRef | "dropped",
  scope, query, filters}` in the checkpoint.
- **Privacy:** everything on device; no vectors, hashes or dropped files leave the machine. The
  redacting logger logs model ids and counts only.

## Alternatives considered

- **Search by description** (quoted text in the library search field, ranked by the text encoder).
  Dropped by the owner: out of scope for this feature. The index would support it later without schema
  changes if SigLIP stays the model.
- **A "Similar" button in the viewer icon bar.** Rejected: the bar's order is a recorded decision and
  space there is for actions on the post. The panel card plus M and the context menu are enough.
- **Showing similar Gelbooru posts** (remote search by image). Not possible on device: Gelbooru has no
  image search. Reverse search via SauceNAO is a separate feature (research B).
- **ANN index (usearch, sqlite-vec, vec1).** Not needed below ~1M vectors; brute force is exact and has
  no rebuild cost. Revisit only if libraries reach that size.
- **MobileCLIP** (fastest) and **jina-clip-v2**: weights are research-only / non-commercial. Not shipped.

## Risks and open questions

1. **Model quality on anime and explicit art.** General SigLIP/CLIP data filtered explicit content and
   knows few anime specifics (research D2). Image→image similarity among explicit posts may be poor.
   Without descriptions SigLIP's text encoder buys nothing, so WD-tagger embeddings may be the better
   default. Decide after a blind test on the real library.
2. **Download size** (300–380 MB, not bundled) and the need to allow `huggingface.co` in the destination
   policy. Alternative: host the pinned files ourselves.
3. **Thresholds** are guesses until measured on the library; the relative-margin rule needs a small
   labelled set (20 queries) to tune.
4. **CoreML vs CPU** speed and correctness on M-series is unbenchmarked; default CPU until measured.
5. **Similar as a sidebar view** vs opening inside the current page. A view keeps Back and workspace
   restore simple but adds rows; closing it is one click. Owner's call.
6. **Video:** poster-only embedding may surprise ("why is this video similar?"). Acceptable for v1.
7. **Dependency weight:** ONNX Runtime adds ~30–60 MB to the app bundle per platform (estimate).

## Phases and effort

Sizes, owner time and risk flags as defined in [Effort](README.md#effort). Qn is open question n above.

| Phase | Scope | Agent | Owner | Risk |
|---|---|---|---|---|
| 1. Index | `vision/` service, ONNX Runtime integration, model download task, indexing job, schema migration, Settings section, perceptual hashes; bench in `tests/bench_vision.cpp` (encode time, 100k scan) | L | Q2, Q4, Q7 | `dependency`, `network`, `migration`, `platform` |
| 2. More like this | Similar card, M, context menu, Similar view (sidebar kind, scope, tag filters, divider), remote-post on-the-fly embed, near-identical notice | M | Q1, Q5, Q6; light feel | None |
| 3. Album suggestion | Centroids, picker label, viewer hint, setting | S | Q3; light feel | None |
| 4. Find by image | Drop target, clipboard paste, dropped-seed views | S | Light feel | None |

Phases 2–4 depend on 1 and are otherwise independent.
